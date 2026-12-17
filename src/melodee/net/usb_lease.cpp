// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/net/usb_lease.h"
#include "melodee/net/https.h"
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/ethernet.h>
#include <net/if.h>
#include <net/if_arp.h>
#include <netinet/in.h>
#include <netpacket/packet.h>
#include <poll.h>
#include <sched.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <memory>
#include <sstream>

namespace melodee::net {
namespace {

constexpr const char *script_name = "udhcpc.sh", *event_name = "event", *held_name = "held", *pid_name = "udhcpc.pid",
                      *log_name = "udhcpc.log", *down_name = "down";
// The guard's name ($0 of its shell, so `ps` shows whose it is): it turns the link on, and gives networkd its own setting
// back, should Melodee end while the link is off.
constexpr const char* guard_name = "melodee-relink";
// The drop-in that tells systemd-networkd to leave the link alone for the pause (UsbLease::relink()): Melodee's by its
// name alone, so one of another's in the same folder is never touched.
constexpr const char* drop_in_name = "melodee-relink.conf";
constexpr const char* drop_in_text = "[Link]\nActivationPolicy=manual\n";
// The route's marks, by which the kernel deletes it and nothing else: a protocol no routing daemon uses
// (linux/rtnetlink.h names 0-18, 42, 99 and 186-192) and a metric below any default route a system would add.
constexpr const char* route_protocol = "77";
constexpr const char* route_metric = "2048";
constexpr unsigned route_metric_value = 2048;
// The least time between two looks at the router that refusals asked for (may_ask()): no one keeps the thread busy.
constexpr auto doubt_gap = std::chrono::milliseconds(2000);
// The least time between two tries to turn on a link that would not come up, or to reload networkd (restore()).
constexpr auto raise_gap = std::chrono::milliseconds(2000);

// ---------------------------------------------------------------- addresses

uint32_t host(uint32_t address) { return ntohl(address); }
// The prefix length of a mask (network order), -1 where its ones are not all first.
int prefix_of(uint32_t mask) {
    const uint32_t m = host(mask), rest = ~m;
    if (rest & (rest + 1)) return -1;
    return __builtin_popcount(m);
}
bool in_range(uint32_t address, const Range& range) { return ((address ^ range.address) & range.mask) == 0; }
bool overlap(const Range& a, const Range& b) { return ((a.address ^ b.address) & a.mask & b.mask) == 0; }
// An address a host may have or be asked at: not this network (0/8), loopback (127/8), link-local (169.254/16),
// multicast or reserved (224 and up).
bool ordinary(uint32_t address) {
    const uint32_t a = host(address);
    return (a >> 24) != 0 && (a >> 24) != 127 && (a >> 16) != 0xa9fe && (a >> 24) < 224;
}
bool kept_address(uint32_t address, const std::vector<Range>& kept) {
    for (const auto& range : kept)
        if (in_range(address, range)) return true;
    return false;
}
std::vector<std::string> words_of(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    for (std::string word; std::getline(in, word, ' ');)
        if (!word.empty()) out.push_back(word);
    return out;
}
std::string range_name(const Range& range) { return ipv4_name(range.address & range.mask) + "/" + std::to_string(prefix_of(range.mask)); }

// ---------------------------------------------------------------- files (run/ alone)

bool write_file(const std::string& path, const std::string& text, mode_t mode = 0600) {
    const std::string fresh = path + ".new";
    const int fd = ::open(fresh.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, mode);
    if (fd < 0) return false;
    bool done = ::write(fd, text.data(), text.size()) == ssize_t(text.size());
    done = ::fchmod(fd, mode) == 0 && done;
    done = ::close(fd) == 0 && done;
    if (!done || ::rename(fresh.c_str(), path.c_str()) != 0) {
        ::unlink(fresh.c_str());
        return false;
    }
    return true;
}
std::string read_file(const std::string& path, size_t most = 4096) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return {};
    std::string out(most, '\0');
    size_t got = 0;
    for (ssize_t n; got < most && (n = ::read(fd, &out[got], most - got)) > 0;) got += size_t(n);
    ::close(fd);
    out.resize(got);
    return out;
}

// ---------------------------------------------------------------- children

// What a child is started with, every byte made before it is: until it runs its program it shares Melodee's memory
// (CLONE_VM | CLONE_VFORK, as posix_spawn does, so no page of the audio thread's is copied) and may only make system
// calls.
struct Launch {
    std::vector<std::string> words;
    std::vector<char*> argv, envp;
    int in = -1, out = -1, err = -1;
    pid_t melodee = 0;
    int last_fd = 0;
    bool outlives = false; // the guard (UsbLease::relink()): no PR_SET_PDEATHSIG, a session of its own
    volatile int failed = 0;
};

int launched(void* given) {
    auto& l = *static_cast<Launch*>(given);
    // No handler of Melodee's may run here, and the program starts with none of them; signals were blocked by the
    // parent before the clone, and stay so until the exec.
    struct sigaction plain {};
    plain.sa_handler = SIG_DFL;
    for (int n = 1; n < NSIG; ++n) ::sigaction(n, &plain, nullptr);
    // It ends with Melodee, a kill too (the parent is the lease's thread, which outlives it); one started as Melodee
    // went is ended here. The guard alone outlives it, in a session of its own, so nothing sent to Melodee's process
    // group reaches it.
    if (l.outlives) {
        if (::setsid() < 0) {
            l.failed = errno;
            ::_exit(127);
        }
    } else if (::prctl(PR_SET_PDEATHSIG, SIGTERM) != 0 || ::getppid() != l.melodee) {
        l.failed = ESRCH;
        ::_exit(127);
    }
    sched_param normal {};
    ::sched_setscheduler(0, SCHED_OTHER, &normal);
    if (::dup2(l.in, 0) < 0 || ::dup2(l.out, 1) < 0 || ::dup2(l.err, 2) < 0) {
        l.failed = errno;
        ::_exit(127);
    }
    // None of Melodee's files stays open in it (a card's file would keep the card from being lent).
    if (::syscall(SYS_close_range, 3u, ~0u, 0u) != 0)
        for (int fd = 3; fd < l.last_fd; ++fd) ::close(fd);
    sigset_t none;
    sigemptyset(&none);
    ::sigprocmask(SIG_SETMASK, &none, nullptr);
    ::execve(l.argv[0], l.argv.data(), l.envp.data());
    l.failed = errno ? errno : ENOEXEC;
    ::_exit(127);
}

// `words` (the program's path first) started with nothing of Melodee's but its output, `out` (/dev/null where -1), its
// errors there too unless `quiet` (/dev/null then); -1 with errno where it did not start. `outlives`: it is not ended
// with Melodee (the guard alone).
pid_t launch(const std::vector<std::string>& words, int out, bool outlives = false, bool quiet = false) {
    Launch l;
    l.words = words;
    l.outlives = outlives;
    for (auto& word : l.words) l.argv.push_back(word.data());
    l.argv.push_back(nullptr);
    static char path[] = "PATH=/usr/sbin:/usr/bin:/sbin:/bin"; // the scripts' mv, sleep, rm and rmdir
    l.envp = {path, nullptr};
    l.in = ::open("/dev/null", O_RDONLY | O_CLOEXEC);
    const int nothing = out < 0 || quiet ? ::open("/dev/null", O_WRONLY | O_CLOEXEC) : -1;
    l.out = out < 0 ? nothing : out;
    l.err = quiet ? nothing : l.out;
    rlimit files {};
    ::getrlimit(RLIMIT_NOFILE, &files);
    l.last_fd = int(std::min<rlim_t>(files.rlim_cur, 65536));
    l.melodee = ::getpid();
    pid_t pid = -1;
    if (l.in >= 0 && l.out >= 0 && l.err >= 0) {
        std::unique_ptr<char[]> stack(new char[64 << 10]);
        sigset_t all, before;
        sigfillset(&all);
        ::pthread_sigmask(SIG_SETMASK, &all, &before);
        pid = ::clone(launched, stack.get() + (64 << 10), CLONE_VM | CLONE_VFORK | SIGCHLD, &l);
        const int error = errno;
        ::pthread_sigmask(SIG_SETMASK, &before, nullptr);
        errno = error;
        if (pid > 0 && l.failed) {
            ::waitpid(pid, nullptr, 0);
            errno = l.failed;
            pid = -1;
        }
    }
    if (l.in >= 0) ::close(l.in);
    if (nothing >= 0) ::close(nothing);
    return pid;
}

// The exit status of `pid` once it has ended, waited for `ms` at the most (then killed): -1 where it was.
int finish(pid_t pid, unsigned ms) {
    int status = 0;
    for (unsigned waited = 0;; waited += 10) {
        const pid_t got = ::waitpid(pid, &status, WNOHANG);
        if (got == pid) return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        if (got < 0) return -1;
        if (waited >= ms) break;
        ::usleep(10000);
    }
    ::kill(pid, SIGKILL);
    ::waitpid(pid, &status, 0);
    return -1;
}

// `words` run as launch() runs them, waited for `ms` at the most: its exit status, -1 where it did not start or finish.
int run_for(const std::vector<std::string>& words, unsigned ms) {
    const pid_t pid = launch(words, -1);
    return pid < 0 ? -1 : finish(pid, ms);
}

// `words` run as launch() runs them, its output kept in `out` (`most` bytes; the rest read and let go), its errors to
// /dev/null: its exit status once it ended, -1 where it did not start or was killed after `ms`.
int output_of(const std::vector<std::string>& words, unsigned ms, std::string& out, size_t most = 64 << 10) {
    out.clear();
    int ends[2];
    if (::pipe2(ends, O_CLOEXEC) != 0) return -1;
    const pid_t pid = launch(words, ends[1], false, true);
    ::close(ends[1]);
    if (pid < 0) {
        ::close(ends[0]);
        return -1;
    }
    using Clock = std::chrono::steady_clock;
    const auto until = Clock::now() + std::chrono::milliseconds(ms);
    const auto left = [&] { return std::max<long long>(0, std::chrono::duration_cast<std::chrono::milliseconds>(until - Clock::now()).count()); };
    char chunk[4096];
    for (;;) {
        pollfd ready {ends[0], POLLIN, 0};
        const int n = ::poll(&ready, 1, int(left()));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break; // its time is over
        const ssize_t got = ::read(ends[0], chunk, sizeof chunk);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) break; // its output closed: it is ending
        out.append(chunk, std::min(size_t(got), most - std::min(most, out.size())));
    }
    ::close(ends[0]);
    return finish(pid, unsigned(left()));
}

// Whether process `pid` is there and not a zombie (one not ours is waited for by its own parent).
bool alive(pid_t pid) {
    const std::string stat = read_file("/proc/" + std::to_string(pid) + "/stat", 512);
    const size_t close = stat.rfind(") ");
    return close != std::string::npos && close + 2 < stat.size() && stat[close + 2] != 'Z';
}

// ---------------------------------------------------------------- the kernel's view

// The neighbours the kernel lists on `interface` in `ranges`, `own` aside: /proc/net/arp keeps entries that failed and
// stale ones, so each is only a computer that may be there.
std::vector<uint32_t> neighbours(const std::string& interface, const std::vector<Range>& ranges, const std::vector<uint32_t>& own) {
    std::vector<uint32_t> out;
    std::istringstream table(read_file("/proc/net/arp", 64 << 10));
    std::string line;
    std::getline(table, line); // the heading
    while (std::getline(table, line)) {
        std::istringstream fields(line);
        std::string ip, kind, flags, hardware, mask, device;
        uint32_t address = 0;
        if (!(fields >> ip >> kind >> flags >> hardware >> mask >> device) || device != interface || !ipv4_text(ip, address)) continue;
        if (!kept_address(address, ranges) || std::find(own.begin(), own.end(), address) != own.end()) continue;
        out.push_back(address);
    }
    return out;
}

// The hardware address the kernel has for `address` on `interface`: an entry it resolved (ATF_COM: reachable, stale,
// delayed or probed again), not one that is still asked or failed.
bool kernel_hardware(const std::string& interface, uint32_t address, std::array<uint8_t, 6>& out) {
    std::istringstream table(read_file("/proc/net/arp", 64 << 10));
    std::string line;
    std::getline(table, line); // the heading
    while (std::getline(table, line)) {
        std::istringstream fields(line);
        std::string ip, kind, flags, hardware, mask, device;
        uint32_t at = 0;
        if (!(fields >> ip >> kind >> flags >> hardware >> mask >> device) || device != interface || !ipv4_text(ip, at) || at != address)
            continue;
        unsigned b[6];
        char end = 0;
        if (!(std::strtoul(flags.c_str(), nullptr, 16) & ATF_COM)
            || std::sscanf(hardware.c_str(), "%2x:%2x:%2x:%2x:%2x:%2x%c", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &end) != 6)
            return false;
        for (int n = 0; n < 6; ++n) out[size_t(n)] = uint8_t(b[n]);
        return true;
    }
    return false;
}

std::string places_of(const std::vector<std::string>& places) {
    std::string out;
    for (size_t n = 0; n < places.size(); ++n) out += (n ? n + 1 == places.size() ? " or " : ", " : "") + places[n];
    return out.empty() ? "(nowhere)" : out;
}

bool good_name(const std::string& interface) {
    // Short enough for its label (<name>:melodee, IFNAMSIZ), and nothing a command line could take as more.
    if (interface.empty() || interface.size() > 7) return false;
    for (char c : interface)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.')) return false;
    return true;
}
bool good_path(const std::string& path) {
    return path.size() > 1 && path[0] == '/' && path.find_first_of("'\n\\") == std::string::npos;
}

// systemd-networkd's folder of drop-ins under `drop_ins` for `network_file` (its .network, as networkd names it):
// "<drop_ins>/<its name>.d". Empty where its name is not one written beside here: printable, no quote or backslash, not
// hidden, ".network" last.
std::string drop_in_folder(const std::string& drop_ins, const std::string& network_file) {
    const size_t slash = network_file.rfind('/');
    if (network_file.empty() || network_file[0] != '/' || slash == std::string::npos) return {};
    const std::string name = network_file.substr(slash + 1);
    const std::string kind = ".network";
    if (name.size() <= kind.size() || name.size() > 200 || name[0] == '.' || name.compare(name.size() - kind.size(), kind.size(), kind) != 0)
        return {};
    for (char c : name)
        if (static_cast<unsigned char>(c) < 0x21 || static_cast<unsigned char>(c) > 0x7e || c == '\'' || c == '\\') return {};
    const std::string folder = drop_ins + "/" + name + ".d";
    return good_path(drop_ins) && good_path(folder) ? folder : std::string();
}

// ---------------------------------------------------------------- networkd's answer (JSON)

void json_space(const std::string& text, size_t& at) {
    while (at < text.size() && (text[at] == ' ' || text[at] == '\t' || text[at] == '\n' || text[at] == '\r')) ++at;
}

// A JSON string at `at` (its opening quote) into `out`, `at` then past it; false where it is not one. An escape that
// stands for a control character (\n, \u...) is kept as one, so no name or path read here can hold it.
bool json_string(const std::string& text, size_t& at, std::string& out) {
    if (at >= text.size() || text[at] != '"') return false;
    out.clear();
    for (++at; at < text.size();) {
        const char c = text[at++];
        if (c == '"') return true;
        if (static_cast<unsigned char>(c) < 0x20) return false;
        if (c != '\\') {
            out += c;
            continue;
        }
        if (at >= text.size()) return false;
        const char escaped = text[at++];
        if (escaped == '"' || escaped == '\\' || escaped == '/') {
            out += escaped;
        } else if (escaped == 'u') {
            for (int n = 0; n < 4; ++n)
                if (at >= text.size() || !std::isxdigit(static_cast<unsigned char>(text[at++]))) return false;
            out += '\x01';
        } else if (escaped && std::strchr("bfnrt", escaped)) {
            out += '\x01';
        } else {
            return false;
        }
    }
    return false;
}

// Any JSON value at `at` passed over; false where it is not one (or is nested deeper than 32).
bool json_skip(const std::string& text, size_t& at, int depth = 0) {
    if (depth > 32 || at >= text.size()) return false;
    std::string ignored;
    const char first = text[at];
    if (first == '"') return json_string(text, at, ignored);
    if (first == '{' || first == '[') {
        const char last = first == '{' ? '}' : ']';
        ++at;
        json_space(text, at);
        if (at < text.size() && text[at] == last) return ++at, true;
        for (;;) {
            if (first == '{') {
                if (!json_string(text, at, ignored)) return false;
                json_space(text, at);
                if (at >= text.size() || text[at++] != ':') return false;
                json_space(text, at);
            }
            if (!json_skip(text, at, depth + 1)) return false;
            json_space(text, at);
            if (at >= text.size()) return false;
            if (text[at] == last) return ++at, true;
            if (text[at++] != ',') return false;
            json_space(text, at);
        }
    }
    // A number, true, false or null.
    const size_t from = at;
    while (at < text.size() && (std::isalnum(static_cast<unsigned char>(text[at])) || (text[at] && std::strchr("+-.", text[at])))) ++at;
    return at > from;
}

} // namespace

// ---------------------------------------------------------------- checks

bool ipv4_text(const std::string& text, uint32_t& address) {
    if (text.empty() || text.size() > 15) return false;
    uint32_t value = 0;
    int parts = 0;
    for (size_t at = 0;;) {
        const size_t from = at;
        unsigned part = 0;
        while (at < text.size() && at - from < 4 && text[at] >= '0' && text[at] <= '9') part = part * 10 + unsigned(text[at++] - '0');
        const size_t digits = at - from;
        if (digits == 0 || digits > 3 || part > 255 || (digits > 1 && text[from] == '0')) return false;
        value = value << 8 | part;
        if (++parts == 4) {
            if (at != text.size()) return false;
            break;
        }
        if (at >= text.size() || text[at] != '.') return false;
        ++at;
    }
    address = htonl(value);
    return true;
}

std::string ipv4_name(uint32_t address) {
    char text[INET_ADDRSTRLEN] {};
    in_addr a {};
    a.s_addr = address;
    inet_ntop(AF_INET, &a, text, sizeof text);
    return text;
}

bool check_offer(const std::string& ip, const std::string& subnet, const std::string& routers, const std::string& dns,
                 const std::vector<Range>& kept, Offer& offer, std::string& why) {
    Offer out;
    if (!ipv4_text(ip, out.address)) return why = "its address is not one", false;
    if (!ipv4_text(subnet, out.mask)) return why = "its mask is not one", false;
    const int prefix = prefix_of(out.mask);
    if (prefix < 0) return why = "its mask has a hole", false;
    if (prefix < 8) return why = "its range is wider than /8", false;
    if (prefix > 30) return why = "its range (/" + std::to_string(prefix) + ") holds no router beside the address", false;
    const Range leased {out.address, out.mask};
    const uint32_t rest = ~host(out.mask), part = host(out.address) & rest;
    if (!ordinary(out.address)) return why = ipv4_name(out.address) + " is no ordinary address", false;
    if (part == 0 || part == rest) return why = ipv4_name(out.address) + " is its range's first or last", false;
    for (const auto& range : kept)
        if (overlap(leased, range)) return why = range_name(leased) + " is in the MPC's own range " + range_name(range), false;
    for (const auto& word : words_of(routers)) {
        uint32_t router = 0;
        if (!ipv4_text(word, router) || !in_range(router, leased) || router == out.address) continue;
        const uint32_t at = host(router) & rest;
        if (at == 0 || at == rest) continue;
        out.router = router;
        break;
    }
    if (!out.router) return why = "it names no router in " + range_name(leased), false;
    for (const auto& word : words_of(dns)) {
        uint32_t server = 0;
        if (out.dns.size() < 3 && ipv4_text(word, server) && ordinary(server) && !kept_address(server, kept)
            && std::find(out.dns.begin(), out.dns.end(), server) == out.dns.end())
            out.dns.push_back(server);
    }
    offer = out;
    return true;
}

bool networkd_link(const std::string& json, const std::string& interface, std::string& network_file, std::string& policy) {
    // The first object alone, its members as they come: only the top level's are taken, whatever is nested or
    // escaped in the others.
    size_t at = 0;
    json_space(json, at);
    if (at >= json.size() || json[at++] != '{') return false;
    std::string key, name, file, active;
    bool named = false, filed = false, policied = false;
    json_space(json, at);
    if (at < json.size() && json[at] == '}') return false;
    for (;;) {
        if (!json_string(json, at, key)) return false;
        json_space(json, at);
        if (at >= json.size() || json[at++] != ':') return false;
        json_space(json, at);
        std::string* into = key == "Name" ? &name : key == "NetworkFile" ? &file : key == "ActivationPolicy" ? &active : nullptr;
        if (into && at < json.size() && json[at] == '"') {
            if (!json_string(json, at, *into)) return false;
            (into == &name ? named : into == &file ? filed : policied) = true;
        } else if (!json_skip(json, at)) {
            return false;
        }
        json_space(json, at);
        if (at >= json.size()) return false;
        if (json[at] == '}') break;
        if (json[at++] != ',') return false;
        json_space(json, at);
    }
    if (!named || name != interface || !filed || file.empty()) return false;
    network_file = file;
    policy = policied ? active : std::string();
    return true;
}

const char* lease_state_name(LeaseState state) {
    switch (state) {
    case LeaseState::Off: return "off";
    case LeaseState::NoCable: return "no_cable";
    case LeaseState::Asking: return "asking";
    case LeaseState::Held: return "held";
    case LeaseState::None: return "none";
    }
    return "off";
}

// ---------------------------------------------------------------- the lease

UsbLease::UsbLease(std::string name, LeaseSetup given) : interface(std::move(name)), label(interface + ":melodee"), setup(std::move(given)) {}

UsbLease::~UsbLease() { stop(); }

void UsbLease::start() {
    std::lock_guard<std::mutex> held(lock);
    if (started) return;
    if (!good_name(interface) || !good_path(setup.run)) {
        std::fprintf(stderr, "melodee: no lease asked on \"%s\": not an interface or folder it can name\n", interface.c_str());
        return;
    }
    stopping = wanted = false;
    now = LeaseState::Off; // until the thread's first look; need() waits for it
    try {
        thread = std::thread([this] { run(); });
        started = true;
    } catch (const std::exception& error) {
        now = LeaseState::Off;
        std::fprintf(stderr, "melodee: %s: the lease's thread would not start: %s\n", interface.c_str(), error.what());
    }
}

void UsbLease::stop() {
    {
        std::lock_guard<std::mutex> held(lock);
        if (!started) return;
        stopping = true;
    }
    changed.notify_all();
    if (thread.joinable()) thread.join();
    std::lock_guard<std::mutex> held(lock);
    started = stopping = wanted = false;
    now = LeaseState::Off;
    address_text.clear();
    dns_text.clear();
    router_now = 0;
    changed.notify_all();
}

bool UsbLease::need(unsigned wait_ms, const std::atomic<bool>& halt) {
    std::unique_lock<std::mutex> held(lock);
    if (!started || stopping || halt.load() || now == LeaseState::NoCable) return false;
    // Done by the thread: the router of a lease held asked at once, or an ask started as soon as none runs.
    const uint64_t mark = answered;
    wanted = true;
    changed.notify_all();
    const auto until = Clock::now() + std::chrono::milliseconds(wait_ms);
    // In slices: `halt` is not one to wake on.
    while (answered == mark && now != LeaseState::NoCable && !stopping && !halt.load() && Clock::now() < until)
        changed.wait_for(held, std::chrono::milliseconds(100));
    return answered != mark && answered_yes && now == LeaseState::Held;
}

void UsbLease::answer_need(bool yes) {
    std::lock_guard<std::mutex> held(lock);
    answered_yes = yes;
    ++answered;
    changed.notify_all();
}

LeaseState UsbLease::state() const {
    std::lock_guard<std::mutex> held(lock);
    return now;
}

std::string UsbLease::address() const {
    std::lock_guard<std::mutex> held(lock);
    return address_text;
}

Peer UsbLease::may_ask(uint32_t peer) const {
    if ((ntohl(peer) >> 24) == 127) return Peer::Yes; // the MPC itself
    // The computer as it is on its own shared network: set before the lease's address is added, cleared before it is
    // taken away, so it holds whatever the lease does meanwhile; its hardware address with it.
    uint32_t router = 0;
    Hardware router_at {};
    bool heard = false;
    {
        std::lock_guard<std::mutex> held(lock);
        router = router_now;
        router_at = router_hardware;
        heard = router_heard;
    }
    if (peer && peer == router) return Peer::Yes;
    if (!kept_address(peer, setup.kept)) return Peer::No;
    if (!router) return Peer::Yes; // no lease: anyone in the range, whatever bridged it there
    // A lease held: others the computer bridges to may have taken an address in the range from the MPC's own server.
    // Only the computer passes, by the hardware address the kernel resolved for the peer (its request was answered).
    Hardware peer_at {};
    if (heard && kernel_hardware(interface, peer, peer_at) && peer_at == router_at) return Peer::Yes;
    // Or it is the computer, sharing turned off, on another hardware address than its bridge's: the lease's thread looks
    // at the router (look()), and ends the lease where it has gone. Nothing here waits for that.
    doubted.store(true);
    return Peer::Checking;
}

std::string program_at(const std::vector<std::string>& places) {
    // stat() follows a link (BusyBox's applets are links to it); access() asks whether this process may run it.
    for (const auto& place : places) {
        struct stat about {};
        if (!place.empty() && place[0] == '/' && ::stat(place.c_str(), &about) == 0 && S_ISREG(about.st_mode)
            && ::access(place.c_str(), X_OK) == 0)
            return place;
    }
    return {};
}

std::string UsbLease::dns() const {
    std::lock_guard<std::mutex> held(lock);
    return dns_text;
}

void UsbLease::publish(LeaseState state, const Offer* held) {
    std::string address, servers;
    if (held) {
        address = ipv4_name(held->address);
        for (auto server : held->dns) servers += (servers.empty() ? "" : ",") + ipv4_name(server);
    }
    std::lock_guard<std::mutex> guard(lock);
    if (now == state && address_text == address && dns_text == servers) return;
    now = state;
    address_text = address;
    dns_text = servers;
    changed.notify_all();
}

void UsbLease::set_router(uint32_t router, const Hardware* heard) {
    std::lock_guard<std::mutex> guard(lock);
    if (router != router_now) router_heard = false;
    router_now = router;
    if (heard && router) {
        router_hardware = *heard;
        router_heard = true;
    }
}

void UsbLease::say(std::string& said, const std::string& text) {
    if (text == said) return;
    said = text;
    std::fprintf(stderr, "melodee: %s: %s\n", interface.c_str(), text.c_str());
}

bool UsbLease::pause(unsigned ms) {
    std::unique_lock<std::mutex> held(lock);
    changed.wait_for(held, std::chrono::milliseconds(ms), [&] { return stopping; });
    return !stopping;
}

void UsbLease::run() {
    // Whatever the thread that started it runs at, this one takes what the screen and the controls leave (as the
    // manager's, schwung/manager.cpp); started on the service thread, it begins on the cores that one is kept to.
    sched_param normal {};
    sched_setscheduler(0, SCHED_OTHER, &normal);
    setpriority(PRIO_PROCESS, id_t(syscall(SYS_gettid)), 5);
    child = {};
    have = cable = cable_known = false;
    relink_due = lowered = folder_made = reload_due = false;
    drop_in.clear();
    misses = 0;
    event_seen.clear();
    refusal_said.clear();
    start_said.clear();
    raise_said.clear();
    networkd_said.clear();
    udhcpc_at = program_at(setup.udhcpc);
    ip_at = program_at(setup.ip);
    networkctl_at = program_at(setup.networkctl);
    std::string why;
    const bool folder = write_script(why); // the folder made, or checked as Melodee's own, first
    if (folder && !ip_at.empty()) clean_up_earlier();
    usable = folder && !udhcpc_at.empty() && !ip_at.empty();
    if (folder && !usable)
        why = udhcpc_at.empty() ? "no udhcpc at " + places_of(setup.udhcpc) : "no ip at " + places_of(setup.ip);
    if (!usable) std::fprintf(stderr, "melodee: %s: no lease asked: %s\n", interface.c_str(), why.c_str());
    next_look = Clock::now();
    for (;;) {
        {
            std::lock_guard<std::mutex> held(lock);
            if (stopping) break;
        }
        try {
            look();
        } catch (const std::exception& error) { // never out of the thread, which would end Melodee
            std::fprintf(stderr, "melodee: %s: the lease failed a step and goes on: %s\n", interface.c_str(), error.what());
        } catch (...) {
            std::fprintf(stderr, "melodee: %s: the lease failed a step and goes on\n", interface.c_str());
        }
        pause(250);
    }
    // A link that would not come up, or networkd that would not reload: tried once more, else the next start does it
    // (run/down).
    if (undoing()) restore();
    end_guard();
    end_child();
    drop();
    if (folder)
        for (const char* name : {script_name, event_name, pid_name}) ::unlink((setup.run + "/" + name).c_str());
    publish(LeaseState::Off);
}

void UsbLease::look() {
    const auto at = Clock::now();
    const auto every = std::chrono::milliseconds(setup.every_ms);
    // The guard, where it ended by itself (the link would not come up, and it tried too): waited for.
    if (guard > 0 && ::waitpid(guard, nullptr, WNOHANG) == guard) guard = -1;
    // The link it turned off, where it would not come up again, or networkd's own setting, where it would not reload
    // (or an earlier run's): tried again.
    if (undoing() && at >= next_raise) {
        next_raise = at + raise_gap;
        restore();
    }
    // The cable: the interface up with a carrier. Gone, it takes the lease with it (and need() is answered by it).
    const std::string carrier = read_file("/sys/class/net/" + interface + "/carrier", 16);
    if (carrier.empty() || carrier[0] != '1') {
        end_child();
        drop();
        cable = false;
        cable_known = true;
        relink_due = false; // put back in, the computer asks again by itself
        {
            std::lock_guard<std::mutex> held(lock);
            wanted = false;
        }
        publish(LeaseState::NoCable);
        return;
    }
    const bool came = cable_known && !cable, first = !cable_known;
    cable = cable_known = true;
    if (came || first) next_look = at; // looked at once
    if (!usable) { // nothing is asked, and need() is told at once
        bool asked = false;
        {
            std::lock_guard<std::mutex> held(lock);
            asked = wanted;
            wanted = false;
        }
        if (asked) answer_need(false);
        return publish(LeaseState::None);
    }
    // udhcpc: what it said, and its end (with -n, where it found no lease).
    if (child.pid >= 0) {
        take_event(read_file(setup.run + "/" + event_name)); // may end it (an offer refused)
        int status = 0;
        if (child.pid >= 0 && ::waitpid(child.pid, &status, WNOHANG) == child.pid) {
            take_event(read_file(setup.run + "/" + event_name));
            child.pid = -1;
            ::unlink((setup.run + "/" + pid_name).c_str());
            if (child.for_need) answer_need(false);
            drop(); // no one renews it now
        }
    }
    if (have) {
        // Its address and route: where something took them away, put back.
        if (at >= next_verify) {
            next_verify = at + std::chrono::milliseconds(setup.verify_ms);
            if (!in_place(offer)) {
                std::string why;
                const Offer again = offer;
                if (apply(again, why)) std::fprintf(stderr, "melodee: %s: the lease's address or route was taken away; put back\n", interface.c_str());
                else {
                    std::fprintf(stderr, "melodee: %s: the lease's address or route was taken away and will not go back: %s\n",
                                 interface.c_str(), why.c_str());
                    end_child();
                    drop();
                }
            }
        }
        // Its router, the computer itself: asked every router_ms, at once for need(), and at once (every two seconds
        // at the most) for a refusal in the MPC's range, which may be the computer that stopped sharing. Three looks
        // unanswered in a row (one for need(), whose fetch failed already, or for a refusal) end the lease; one that
        // cannot tell keeps it, and tells need() no.
        bool for_need = false, doubt = false;
        {
            std::lock_guard<std::mutex> held(lock);
            for_need = have && wanted;
            if (for_need) wanted = false;
        }
        if (at >= next_doubt && doubted.exchange(false)) {
            doubt = true;
            next_doubt = at + doubt_gap;
        }
        if (have && (for_need || doubt || at >= next_router)) {
            next_router = at + std::chrono::milliseconds(setup.router_ms);
            Hardware heard {};
            const int answer = arp_answers({{offer.router, offer.address}}, 3, &heard);
            if (answer > 0) {
                misses = 0;
                set_router(offer.router, &heard); // as it answers now (may_ask())
            } else if (answer == 0 && (++misses >= 3 || for_need || doubt)) {
                std::fprintf(stderr, "melodee: %s: the computer at %s no longer answers: the lease ends\n", interface.c_str(),
                             ipv4_name(offer.router).c_str());
                end_child();
                drop();
                misses = 0;
                next_look = Clock::now(); // looked at again at once
                relink_due = true;        // that look decides whether the link goes down and up (usb_lease.h)
                if (for_need) { // need()'s ask follows, below
                    std::lock_guard<std::mutex> held(lock);
                    wanted = true;
                    for_need = false;
                }
            } else if (answer == 0) { // looked at again sooner: three in a row end it
                next_router = at + std::chrono::milliseconds(std::min(setup.router_ms, setup.again_ms));
            }
            if (for_need) answer_need(answer > 0); // it answered: need() has its yes; it cannot tell: no
        }
        if (have) return publish(LeaseState::Held, &offer);
    }
    doubted.store(false); // no lease: no one in the range is refused
    if (child.pid >= 0) return publish(LeaseState::Asking);
    publish(LeaseState::None);
    // An ask: for need() at once; at a look (at once when the cable came), where no one answers in the MPC's range.
    bool asked = false;
    {
        std::lock_guard<std::mutex> held(lock);
        asked = wanted;
    }
    if (asked) {
        if (!relink_due) next_look = at + every; // else the look that decides comes as soon as this ask is over
        return ask(true);
    }
    if (at < next_look) return;
    next_look = at + every;
    const int heard = someone_answers();
    // The first look since a lease ended for its router: where no one answers in the MPC's range either, the computer
    // may be one left with no address (a Mac that stopped sharing), which asks for one again as the link goes down and
    // up. Once: whatever this look finds, the next ones leave the link alone.
    const bool relink_now = relink_due && heard == 0;
    relink_due = false;
    if (relink_now) return relink();
    if (heard > 0) return;
    ask(first || came);
}

int UsbLease::arp_answers(const std::vector<ArpAsk>& asked, int rounds, Hardware* heard) {
    if (asked.empty()) return 0;
    // A packet socket of ARP alone on the interface (few packets, all of them small), as arping's.
    const unsigned index = if_nametoindex(interface.c_str());
    const int fd = index ? ::socket(AF_PACKET, SOCK_DGRAM | SOCK_CLOEXEC, htons(ETHERTYPE_ARP)) : -1;
    sockaddr_ll here {};
    here.sll_family = AF_PACKET;
    here.sll_protocol = htons(ETHERTYPE_ARP);
    here.sll_ifindex = int(index);
    ifreq hardware {};
    std::strncpy(hardware.ifr_name, interface.c_str(), IFNAMSIZ - 1);
    if (fd < 0 || ::bind(fd, reinterpret_cast<sockaddr*>(&here), sizeof here) != 0 || ::ioctl(fd, SIOCGIFHWADDR, &hardware) != 0
        || hardware.ifr_hwaddr.sa_family != ARPHRD_ETHER) {
        say(arp_said, std::string("no ARP request of its own (") + std::strerror(errno ? errno : EINVAL)
                          + "): whether a computer answers is not known; asked by DHCP at each look, and need() is told no"
                            " while a lease is held");
        if (fd >= 0) ::close(fd);
        return -1;
    }
    arp_said.clear();
    sockaddr_ll to = here;
    to.sll_halen = 6;
    std::memset(to.sll_addr, 0xff, 6);
    for (int round = 0; round < rounds; ++round) {
        // Ethernet, IPv4, a request: from the MPC's hardware and its address, for each address asked.
        for (const auto& one : asked) {
            uint8_t packet[28] = {0, 1, 8, 0, 6, 4, 0, 1};
            std::memcpy(packet + 8, hardware.ifr_hwaddr.sa_data, 6);
            std::memcpy(packet + 14, &one.from, 4);
            std::memcpy(packet + 24, &one.target, 4);
            ::sendto(fd, packet, sizeof packet, 0, reinterpret_cast<sockaddr*>(&to), sizeof to);
        }
        // Any ARP packet from an address asked (an answer, or its own request) says it is there, and its hardware.
        const auto until = Clock::now() + std::chrono::milliseconds(setup.arp_ms);
        for (;;) {
            {
                std::lock_guard<std::mutex> held(lock);
                if (stopping) break;
            }
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - Clock::now()).count();
            if (left <= 0) break;
            pollfd wait {fd, POLLIN, 0};
            if (::poll(&wait, 1, int(std::min<long long>(left, 250))) <= 0) continue;
            uint8_t reply[64];
            sockaddr_ll from {};
            socklen_t size = sizeof from;
            const ssize_t got = ::recvfrom(fd, reply, sizeof reply, MSG_DONTWAIT, reinterpret_cast<sockaddr*>(&from), &size);
            if (got < 28 || from.sll_pkttype == PACKET_OUTGOING || reply[0] != 0 || reply[1] != 1 || reply[2] != 8 || reply[3] != 0
                || reply[4] != 6 || reply[5] != 4)
                continue;
            uint32_t sender = 0;
            std::memcpy(&sender, reply + 14, 4);
            for (const auto& one : asked)
                if (sender == one.target) {
                    if (heard) std::memcpy(heard->data(), reply + 8, 6);
                    ::close(fd);
                    return 1;
                }
        }
        std::lock_guard<std::mutex> held(lock);
        if (stopping) break;
    }
    ::close(fd);
    return 0;
}

int UsbLease::someone_answers() {
    // Every other address of each range the MPC has in its own (192.168.155.0/28: thirteen), asked from its own address
    // there; a wider range (none on the MPC) only where the kernel lists a computer.
    const auto mine = own_on_interface();
    std::vector<uint32_t> own;
    for (const auto& range : mine) own.push_back(range.address);
    std::vector<ArpAsk> asked;
    const auto add = [&](uint32_t one, uint32_t from) {
        if (std::find(own.begin(), own.end(), one) == own.end()
            && std::none_of(asked.begin(), asked.end(), [&](const ArpAsk& a) { return a.target == one; }))
            asked.push_back({one, from});
    };
    for (const auto& range : mine) {
        const int prefix = prefix_of(range.mask);
        if (!kept_address(range.address, setup.kept) || prefix < 24 || prefix > 30) continue;
        const uint32_t first = host(range.address) & host(range.mask), last = first | ~host(range.mask);
        for (uint32_t one = first + 1; one < last; ++one) add(htonl(one), range.address);
    }
    for (uint32_t one : neighbours(interface, kept_now(), own))
        for (const auto& range : mine)
            if (in_range(one, range)) {
                add(one, range.address);
                break;
            }
    return arp_answers(asked, 1);
}

void UsbLease::ask(bool patient) {
    bool for_need = false;
    {
        std::lock_guard<std::mutex> held(lock);
        for_need = wanted;
        wanted = false;
    }
    patient = patient || for_need;
    ::unlink((setup.run + "/" + event_name).c_str());
    event_seen.clear();
    // In the foreground, until it has no lease (-n) or Melodee ends it; the lease given back as it does (-R). Patient
    // (the cable came, need(), the start): three DISCOVERs two seconds apart; a look: one, three seconds.
    const std::vector<std::string> words = {udhcpc_at, "-f", "-n", "-R", "-i", interface, "-s", setup.run + "/" + script_name,
                                            "-t", patient ? "3" : "1", "-T", patient ? "2" : "3"};
    const int out = ::open((setup.run + "/" + log_name).c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    const pid_t pid = launch(words, out);
    const int error = errno;
    if (out >= 0) ::close(out);
    if (pid < 0) {
        say(start_said, udhcpc_at + " would not start: " + std::strerror(error));
        if (for_need) answer_need(false);
        return;
    }
    start_said.clear();
    child = {pid, for_need};
    write_file(setup.run + "/" + pid_name, std::to_string(pid) + "\n");
    publish(LeaseState::Asking);
}

void UsbLease::end_child() {
    if (child.pid < 0) return;
    ::kill(child.pid, SIGTERM);
    finish(child.pid, 3000);
    child.pid = -1;
    ::unlink((setup.run + "/" + pid_name).c_str());
    if (child.for_need) answer_need(false);
    child.for_need = false;
}

void UsbLease::take_event(const std::string& text) {
    if (text.empty() || text == event_seen) return;
    event_seen = text;
    // The script's five lines: the event, the address, the mask, the routers, the DNS servers.
    std::vector<std::string> lines;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) lines.push_back(line);
    if (lines.size() != 5 || text.back() != '\n') {
        std::fprintf(stderr, "melodee: %s: udhcpc's event not understood\n", interface.c_str());
        return;
    }
    if (lines[0] != "bound" && lines[0] != "renew") {
        if (lines[0] == "deconfig" || lines[0] == "nak" || lines[0] == "leasefail") drop();
        return;
    }
    Offer given;
    std::string why;
    if (!check_offer(lines[1], lines[2], lines[3], lines[4], kept_now(), given, why)) {
        say(refusal_said, "an offer refused: " + why); // the same one again, at the next look: said once
        end_child();
        drop();
        return publish(LeaseState::None);
    }
    if (have && given.address == offer.address && given.mask == offer.mask && given.router == offer.router) {
        offer.dns = given.dns; // a renewal: the same lease, its servers as now named
        std::string names;
        for (auto server : offer.dns) names += (names.empty() ? "" : ",") + ipv4_name(server);
        use_name_servers(names);
        return publish(LeaseState::Held, &offer);
    }
    drop();
    // Its router's hardware address, from the address it gave (it just answered, so one request), for may_ask(): known
    // before the address is there for anyone to reach.
    Hardware heard {};
    const bool router_heard_now = arp_answers({{given.router, given.address}}, 1, &heard) > 0;
    if (!apply(given, why, router_heard_now ? &heard : nullptr)) {
        std::fprintf(stderr, "melodee: %s: the lease could not be added: %s\n", interface.c_str(), why.c_str());
        end_child();
        drop();
        return publish(LeaseState::None);
    }
    std::string names;
    for (auto server : offer.dns) names += (names.empty() ? "" : " ") + ipv4_name(server);
    std::fprintf(stderr, "melodee: %s: the computer's internet: %s/%d through %s, names at %s\n", interface.c_str(),
                 ipv4_name(offer.address).c_str(), prefix_of(offer.mask), ipv4_name(offer.router).c_str(),
                 names.empty() ? "(none)" : names.c_str());
    refusal_said.clear();
    misses = 0;
    relink_due = false;
    // Its router looked at again a look from now, or at once where it did not answer just now.
    next_router = router_heard_now ? Clock::now() + std::chrono::milliseconds(setup.router_ms) : Clock::now();
    publish(LeaseState::Held, &offer);
    // need() has its answer, however the lease came (its own ask, or a look's while it waited); the child renews it
    // from now on and answers nothing more when it ends.
    bool answer = child.for_need;
    {
        std::lock_guard<std::mutex> held(lock);
        answer = answer || wanted;
        wanted = false;
    }
    child.for_need = false;
    if (answer) answer_need(true);
}

namespace {
// ip, as on the MPC (BusyBox's), with `words` as its own arguments: nothing goes through a shell.
int run_ip(const std::string& ip, const std::vector<std::string>& words) {
    if (ip.empty()) return -1;
    std::vector<std::string> all = {ip};
    all.insert(all.end(), words.begin(), words.end());
    return run_for(all, 5000);
}
} // namespace

bool UsbLease::apply(const Offer& given, std::string& why, const Hardware* router_at) {
    const std::string address = ipv4_name(given.address) + "/" + std::to_string(prefix_of(given.mask));
    const std::string router = ipv4_name(given.router);
    // Written down first, so what is added is named in run/held whatever happens next (Melodee killed in between).
    if (!write_file(setup.run + "/" + held_name, address + " " + router + "\n")) return why = "run/held could not be written", false;
    have = true;
    offer = given;
    set_router(given.router, router_at); // the computer may ask through it as soon as it is there
    run_ip(ip_at, {"addr", "add", address, "dev", interface, "label", label});
    run_ip(ip_at, {"route", "add", "default", "via", router, "dev", interface, "metric", route_metric, "proto", route_protocol,
                      "src", ipv4_name(given.address)});
    if (!in_place(given)) return why = "ip did not add them (" + ip_at + ")", false;
    std::string names;
    for (auto server : given.dns) names += (names.empty() ? "" : ",") + ipv4_name(server);
    use_name_servers(names);
    next_verify = Clock::now() + std::chrono::milliseconds(setup.verify_ms);
    return true;
}

void UsbLease::drop() {
    // What it added: the lease held, else what run/held says an earlier run added. Each taken away by what proves it
    // Melodee's, which the kernel compares: the route by its gateway, metric and protocol, the address by its label.
    set_router(0); // nobody asks through it from now on
    std::string address, router;
    if (have) {
        address = ipv4_name(offer.address) + "/" + std::to_string(prefix_of(offer.mask));
        router = ipv4_name(offer.router);
    } else {
        std::istringstream held(read_file(setup.run + "/" + held_name, 128));
        std::string a, r;
        uint32_t check = 0;
        const size_t slash = (held >> a >> r) ? a.find('/') : std::string::npos;
        if (slash != std::string::npos && ipv4_text(a.substr(0, slash), check) && ipv4_text(r, check)) {
            const std::string bits = a.substr(slash + 1);
            if (bits.size() <= 2 && bits.find_first_not_of("0123456789") == std::string::npos && std::atoi(bits.c_str()) >= 8
                && std::atoi(bits.c_str()) <= 30) {
                address = a;
                router = r;
            }
        }
    }
    if (!router.empty())
        run_ip(ip_at, {"route", "del", "default", "via", router, "dev", interface, "metric", route_metric, "proto", route_protocol});
    if (!address.empty()) run_ip(ip_at, {"addr", "del", address, "dev", interface, "label", label});
    ::unlink((setup.run + "/" + held_name).c_str());
    if (have) {
        std::fprintf(stderr, "melodee: %s: the lease on %s ended\n", interface.c_str(), address.c_str());
        use_name_servers("");
    }
    have = false;
}

bool UsbLease::in_place(const Offer& given) const {
    bool address = false, route = false;
    ifaddrs* all = nullptr;
    if (getifaddrs(&all) == 0) {
        for (ifaddrs* i = all; i; i = i->ifa_next)
            if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && i->ifa_name && label == i->ifa_name && i->ifa_netmask
                && reinterpret_cast<sockaddr_in*>(i->ifa_addr)->sin_addr.s_addr == given.address
                && reinterpret_cast<sockaddr_in*>(i->ifa_netmask)->sin_addr.s_addr == given.mask)
                address = true;
        freeifaddrs(all);
    }
    // The main table's IPv4 routes: Iface Destination Gateway Flags RefCnt Use Metric Mask..., addresses as the
    // kernel keeps them (network order) in hexadecimal.
    std::istringstream table(read_file("/proc/net/route", 64 << 10));
    std::string line;
    std::getline(table, line);
    while (!route && std::getline(table, line)) {
        std::istringstream fields(line);
        std::string device, destination, gateway, flags, references, use, metric, mask;
        if (!(fields >> device >> destination >> gateway >> flags >> references >> use >> metric >> mask)) continue;
        route = device == interface && std::strtoul(destination.c_str(), nullptr, 16) == 0 && std::strtoul(mask.c_str(), nullptr, 16) == 0
            && uint32_t(std::strtoul(gateway.c_str(), nullptr, 16)) == given.router && std::strtoul(metric.c_str(), nullptr, 10) == route_metric_value;
    }
    return address && route;
}

bool UsbLease::link_up() const {
    const std::string flags = read_file("/sys/class/net/" + interface + "/flags", 32);
    return !flags.empty() && (std::strtoul(flags.c_str(), nullptr, 16) & IFF_UP);
}

bool UsbLease::networkd_answer(unsigned ms, std::string& network_file, std::string& policy) {
    if (networkctl_at.empty()) return false;
    std::string text;
    return output_of({networkctl_at, "--no-pager", "--json=short", "status", interface}, ms, text) == 0
        && networkd_link(text, interface, network_file, policy);
}

bool UsbLease::tell_networkd(std::string& why) {
    // Readable by networkd's own user (systemd-network), whatever Melodee's umask.
    const std::string text = drop_in_text;
    const int fd = ::open(drop_in.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644);
    bool written = fd >= 0 && ::write(fd, text.data(), text.size()) == ssize_t(text.size());
    if (fd >= 0) {
        written = ::fchmod(fd, 0644) == 0 && written;
        written = ::close(fd) == 0 && written;
    }
    if (!written) return why = drop_in + " could not be written", false;
    // From here networkd may hold it in force: reloaded again once it is gone (restore()), unless networkctl says no.
    const auto until = Clock::now() + std::chrono::milliseconds(setup.policy_ms);
    reload_due = true;
    const int status = run_for({networkctl_at, "reload"}, setup.policy_ms);
    if (status > 0) reload_due = false;
    if (status != 0) return why = "networkctl reload " + (status < 0 ? std::string("did not finish") : "ended with " + std::to_string(status)), false;
    // networkd 255 takes a reload a moment after it answered (it asks the kernel about each link first): its answer
    // looked at until it says so. What it said last is what is said where it never does (a look the time cut short
    // says nothing).
    std::string network, policy, said;
    for (;;) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(until - Clock::now()).count();
        if (networkd_answer(unsigned(std::max<long long>(left, 0)), network, policy)) {
            if (policy == "manual") return true;
            said = policy.empty() ? "no ActivationPolicy" : "ActivationPolicy=" + policy;
        }
        if (Clock::now() >= until)
            return why = (said.empty() ? std::string("no answer from networkctl") : "its answer still " + said) + " "
                       + std::to_string((setup.policy_ms + 999) / 1000) + " s after the reload", false;
        if (!pause(100)) return why = "stopped", false;
    }
}

void UsbLease::relink() {
    {
        std::lock_guard<std::mutex> held(lock);
        if (stopping) return;
    }
    const std::string why = "the lease ended and no one answers in the MPC's range";
    const auto networkd_refused = [&](const std::string& what) {
        say(networkd_said, why + ", but systemd-networkd could not be told to leave the link down (" + what + "): the link is left as it is");
    };
    // systemd-networkd, where it manages the interface with a policy of its own for it (always-up, on the MPC, raises a
    // link taken down at once): told to leave it alone for the pause, by a drop-in of Melodee's beside its .network.
    std::string network, policy, folder;
    if (networkd_answer(setup.policy_ms, network, policy) && policy != "manual") {
        folder = drop_in_folder(setup.network_drop_ins, network);
        struct stat about {};
        if (folder.empty()) return networkd_refused("its network file " + network + " is not one it writes beside");
        // /run/systemd/network itself is made by whoever needs it first, so a computer just started may have none. It
        // stays once made: an empty folder there says nothing to networkd.
        if (::mkdir(setup.network_drop_ins.c_str(), 0755) == 0)
            ::chmod(setup.network_drop_ins.c_str(), 0755); // open to networkd's user, whatever Melodee's umask
        if (::lstat(folder.c_str(), &about) == 0) {
            if (!S_ISDIR(about.st_mode)) return networkd_refused(folder + " is not a folder");
            folder_made = false; // another's: it stays
        } else if (errno != ENOENT) {
            return networkd_refused(folder + ": " + std::strerror(errno));
        } else if (::mkdir(folder.c_str(), 0755) == 0) {
            folder_made = true;
            if (::chmod(folder.c_str(), 0755) != 0) { // open to networkd's user, whatever Melodee's umask
                const int error = errno;
                ::rmdir(folder.c_str());
                folder_made = false;
                return networkd_refused(folder + ": " + std::strerror(error));
            }
        } else if (errno == EEXIST) {
            folder_made = false;
        } else {
            return networkd_refused(folder + " could not be made: " + std::strerror(errno));
        }
        drop_in = folder + "/" + drop_in_name;
    }
    // Written first: whatever happens next, the link is turned on again and networkd's own setting given back (here, at
    // stop(), or at the next start).
    const std::string record = interface + "\n" + (drop_in.empty() ? "" : drop_in + (folder_made ? " made\n" : " kept\n"));
    if (!write_file(setup.run + "/" + down_name, record)) {
        if (folder_made) ::rmdir(folder.c_str());
        drop_in.clear();
        folder_made = false;
        std::fprintf(stderr, "melodee: %s: %s, but run/down could not be written: the link is left as it is\n", interface.c_str(), why.c_str());
        return;
    }
    // The guard, started before networkd is told and the link goes off: should Melodee end meanwhile (a crash, SIGKILL)
    // it turns the link on once the wait for networkd and the pause are over, takes the drop-in away (its folder too
    // where it was made for it and is empty) and reloads networkd; at SIGTERM (systemd stopping the unit sends it to
    // every process left) at once. /bin/sh, as udhcpc's script, with nothing of Melodee's open; ended here as soon as
    // all that is done.
    const unsigned waits = (drop_in.empty() ? 0 : setup.policy_ms) + setup.down_ms;
    std::vector<std::string> words = {"/bin/sh", "-c", "trap : TERM; sleep " + std::to_string((waits + 999) / 1000 + 1) + "; ", guard_name,
                                      ip_at, interface};
    if (drop_in.empty()) {
        words[2] += "exec \"$1\" link set \"$2\" up";
    } else {
        words[2] += "\"$1\" link set \"$2\" up; rm -f \"$4\"; [ \"$6\" != made ] || rmdir \"$5\"; exec \"$3\" reload";
        words.insert(words.end(), {networkctl_at, drop_in, folder, folder_made ? "made" : "kept"});
    }
    guard = launch(words, -1, true);
    if (guard < 0) {
        const int error = errno;
        restore(); // run/down, and the folder made for the drop-in, taken away
        std::fprintf(stderr, "melodee: %s: %s, but what would turn the link on should Melodee end meanwhile did not start (%s):"
                             " the link is left as it is\n", interface.c_str(), why.c_str(), std::strerror(error));
        return;
    }
    std::string failed;
    const bool told = drop_in.empty() || tell_networkd(failed);
    bool stopped = false;
    {
        std::lock_guard<std::mutex> held(lock);
        stopped = stopping;
    }
    if (!told || stopped) { // stop() may have come while networkd was told: the link is not touched then
        restore(); // the drop-in taken away, networkd reloaded where it may have read it, the guard ended
        if (!stopped) networkd_refused(failed);
        return;
    }
    const int status = run_ip(ip_at, {"link", "set", interface, "down"});
    if (link_up()) { // it did not stay down: no pause, and what happened said
        if (status == 0)
            std::fprintf(stderr, "melodee: %s: %s: the link went down, but something else turned the link on again at once: left as it is\n",
                         interface.c_str(), why.c_str());
        else
            std::fprintf(stderr, "melodee: %s: %s, but the link would not go down (%s %s): left as it is\n", interface.c_str(), why.c_str(),
                         ip_at.c_str(), status < 0 ? "did not finish" : ("ended with " + std::to_string(status)).c_str());
        restore();
        return;
    }
    lowered = true;
    std::fprintf(stderr, "melodee: %s: %s: the link goes down for %u s and up again, so the computer asks for an address\n",
                 interface.c_str(), why.c_str(), (setup.down_ms + 999) / 1000);
    pause(setup.down_ms); // cut short by stop(): the link comes up all the same
    if (link_up())
        std::fprintf(stderr, "melodee: %s: something else turned the link on again before the %u s were over\n", interface.c_str(),
                     (setup.down_ms + 999) / 1000);
    next_raise = Clock::now() + raise_gap;
    restore();
}

bool UsbLease::restore() {
    // The link on first, then networkd's own setting: the drop-in and the folder made for it taken away (the folder
    // only where nothing else is in it), and networkd reloaded where it may have read the drop-in.
    if (lowered && !link_up()) run_ip(ip_at, {"link", "set", interface, "up"});
    const bool up = !lowered || link_up();
    if (up) lowered = false;
    if (!drop_in.empty()) {
        ::unlink(drop_in.c_str());
        if (folder_made) ::rmdir(drop_in.substr(0, drop_in.rfind('/')).c_str());
        drop_in.clear();
        folder_made = false;
    }
    int status = 0;
    if (reload_due && !networkctl_at.empty()) status = run_for({networkctl_at, "reload"}, 5000);
    reload_due = status != 0;
    if (!up) {
        say(raise_said, "the link would not come up again (" + ip_at + "): tried again every two seconds");
        return false;
    }
    if (reload_due) {
        say(raise_said, "systemd-networkd would not take its own setting back (networkctl reload "
                            + (status < 0 ? std::string("did not finish") : "ended with " + std::to_string(status)) + "): tried again every two seconds");
        return false;
    }
    raise_said.clear();
    ::unlink((setup.run + "/" + down_name).c_str());
    end_guard();
    return true;
}

void UsbLease::end_guard() {
    if (guard <= 0) return;
    ::kill(-guard, SIGKILL); // its shell and what it started: its session's process group
    ::waitpid(guard, nullptr, 0);
    guard = -1;
}

std::vector<Range> UsbLease::own_on_interface() const {
    // Every address the interface has but the lease's (systemd-networkd's 192.168.155.1/28, which may not be there yet).
    std::vector<Range> out;
    ifaddrs* all = nullptr;
    if (getifaddrs(&all) != 0) return out;
    for (ifaddrs* i = all; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !i->ifa_name || !i->ifa_netmask || label == i->ifa_name) continue;
        const std::string name = i->ifa_name;
        if (name != interface && name.rfind(interface + ":", 0) != 0) continue;
        out.push_back({reinterpret_cast<sockaddr_in*>(i->ifa_addr)->sin_addr.s_addr, reinterpret_cast<sockaddr_in*>(i->ifa_netmask)->sin_addr.s_addr});
    }
    freeifaddrs(all);
    return out;
}

std::vector<Range> UsbLease::kept_now() const {
    // The MPC's own range, and every address the interface has but the lease's.
    std::vector<Range> out = setup.kept;
    for (const auto& range : own_on_interface()) out.push_back(range);
    return out;
}

void UsbLease::clean_up_earlier() {
    // What an earlier run did for the pause and was ended before it undid (run/down names it): the link on again, and
    // networkd's own setting given back where it was told (its drop-in named there, as relink() makes its name). Said
    // only where it was so: the guard of that run may have done it already.
    std::istringstream record(read_file(setup.run + "/" + down_name, 1024));
    std::string line, path, folder;
    std::getline(record, line);
    if (line == interface) {
        if (record >> path >> folder && (folder == "made" || folder == "kept") && our_drop_in(path)) {
            drop_in = path;
            folder_made = folder == "made";
            reload_due = true;
        }
        struct stat about {};
        const bool down = !link_up(), told = !drop_in.empty() && ::lstat(drop_in.c_str(), &about) == 0;
        lowered = down;
        if (restore()) {
            if (down) std::fprintf(stderr, "melodee: %s: an earlier run left the link down: up again\n", interface.c_str());
            if (told)
                std::fprintf(stderr, "melodee: %s: an earlier run left systemd-networkd told to leave the link down: its own setting is back\n",
                             interface.c_str());
        }
    } else {
        ::unlink((setup.run + "/" + down_name).c_str());
    }
    // A udhcpc an earlier run left (PR_SET_PDEATHSIG ends it with Melodee; this, where it did not): its pid file names
    // it, and its command line names our script.
    const std::string named = read_file(setup.run + "/" + pid_name, 32);
    const long old = std::strtol(named.c_str(), nullptr, 10);
    if (old > 1 && old < 1 << 22) {
        const std::string words = read_file("/proc/" + std::to_string(old) + "/cmdline", 4096);
        const std::string program = words.substr(0, words.find('\0'));
        const std::string script = '\0' + setup.run + "/" + script_name + '\0';
        if (program.size() >= 6 && program.compare(program.size() - 6, 6, "udhcpc") == 0 && words.find(script) != std::string::npos) {
            ::kill(pid_t(old), SIGTERM);
            for (int n = 0; n < 200 && alive(pid_t(old)); ++n) ::usleep(10000);
            if (alive(pid_t(old))) ::kill(pid_t(old), SIGKILL);
        }
    }
    ::unlink((setup.run + "/" + pid_name).c_str());
    ::unlink((setup.run + "/" + event_name).c_str());
    have = false;
    drop(); // what run/held names
}

bool UsbLease::our_drop_in(const std::string& path) const {
    // "<drop-ins>/<name>.network.d/melodee-relink.conf", as relink() makes it from networkd's answer.
    const std::string before = setup.network_drop_ins + "/", after = std::string(".d/") + drop_in_name;
    if (path.size() <= before.size() + after.size() || path.compare(0, before.size(), before) != 0
        || path.compare(path.size() - after.size(), after.size(), after) != 0)
        return false;
    const std::string name = path.substr(before.size(), path.size() - before.size() - after.size());
    return name.find('/') == std::string::npos && drop_in_folder(setup.network_drop_ins, "/" + name) + "/" + drop_in_name == path;
}

bool UsbLease::write_script(std::string& why) {
    // The folder: made, or one there already that is a folder of this user's that no one else may write in.
    if (::mkdir(setup.run.c_str(), 0700) != 0 && errno != EEXIST) return why = setup.run + ": " + std::strerror(errno), false;
    struct stat about {};
    if (::lstat(setup.run.c_str(), &about) != 0 || !S_ISDIR(about.st_mode) || about.st_uid != ::geteuid() || (about.st_mode & 022))
        return why = setup.run + " is not a folder of Melodee's own", false;
    // udhcpc runs the script itself: on a file system mounted noexec it never would, and no lease would come.
    struct statvfs mounted {};
    if (::statvfs(setup.run.c_str(), &mounted) == 0 && (mounted.f_flag & ST_NOEXEC))
        return why = setup.run + " is on a file system that runs nothing (noexec)", false;
    // udhcpc's environment holds what the server said ($ip, $subnet, $router, $dns): written down as it is, never run.
    const std::string script = "#!/bin/sh\n"
                               "# Melodee's, for udhcpc on " + interface + " (src/melodee/net/usb_lease.cpp): each event written down as\n"
                               "# udhcpc gives it, nothing of it run. Melodee checks every value before any reaches a command.\n"
                               "umask 077\n"
                               "cd '" + setup.run + "' || exit 1\n"
                               "printf '%s\\n' \"$1\" \"$ip\" \"$subnet\" \"$router\" \"$dns\" > event.new && mv -f event.new event\n";
    if (!write_file(setup.run + "/" + script_name, script, 0700)) return why = setup.run + "/" + script_name + " could not be written", false;
    return true;
}

} // namespace melodee::net
