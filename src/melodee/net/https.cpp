// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/net/https.h"
#include "melodee/shell/update.h"
#include <arpa/inet.h>
#include <dlfcn.h>
#include <sys/stat.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <mutex>
#include <string>
#include <type_traits>
#include <vector>

namespace melodee::net {
namespace {

// libcurl's own declarations, as its curl.h writes them: its ABI has been stable since 7.16 (the soname
// libcurl.so.4), so no header of it is needed to build, and no library of it to link.
using Curl = void;
using CurlCode = int;
using CurlOff = long long; // curl_off_t: 64 bits on every Linux build
constexpr long global_default = 3; // CURL_GLOBAL_DEFAULT
enum : int {
    opt_writedata = 10001, opt_url = 10002, opt_errorbuffer = 10010, opt_writefunction = 20011, opt_timeout = 13,
    opt_useragent = 10018, opt_noprogress = 43, opt_failonerror = 45, opt_followlocation = 52, opt_xferinfodata = 10057,
    opt_ssl_verifypeer = 64, opt_cainfo = 10065, opt_maxredirs = 68, opt_connecttimeout = 78, opt_httpget = 80,
    opt_ssl_verifyhost = 81, opt_capath = 10097, opt_nosignal = 99, opt_protocols = 181, opt_redir_protocols = 182,
    opt_maxfilesize_large = 30117, opt_xferinfofunction = 20219, opt_protocols_str = 10318, opt_redir_protocols_str = 10319,
    opt_dns_servers = 10211,
};
enum : int { info_response_code = 0x200002, info_content_length_download_t = 0x60000f };
constexpr long proto_http = 1 << 0, proto_https = 1 << 1;
constexpr size_t error_size = 256; // CURL_ERROR_SIZE
// The CURLcode values a fetch is told apart by.
bool network_code(CurlCode c) {
    // could not resolve the proxy or the host, could not connect, a reply no server gives, a file cut short, HTTP/2's
    // framing, timed out, the TLS handshake or its close cut (35, 80: what a network that drops does to it; a refused
    // certificate has codes of its own), nothing came, could not send or receive, an HTTP/2 stream, a QUIC connection
    return c == 5 || c == 6 || c == 7 || c == 8 || c == 16 || c == 18 || c == 28 || c == 35 || c == 52 || c == 55 || c == 56
        || c == 80 || c == 92 || c == 95 || c == 96;
}
bool certificate_code(CurlCode c) {
    // the peer's certificate (51 before 7.62, 60 since), the CA bundle or the CRL unreadable, an issuer, a pinned key, a
    // certificate status: a certificate refused, nothing else (a cipher or an engine libcurl lacks is another fault)
    return c == 51 || c == 60 || c == 77 || c == 82 || c == 83 || c == 90 || c == 91;
}
constexpr CurlCode aborted_by_callback = 42, filesize_exceeded = 63, unknown_option = 48, http_returned_error = 22;

// Where Linux systems keep their CA bundle (Go's crypto/x509 looks in the same places, in this order), and the folders
// of single certificates where there is no bundle.
constexpr const char* bundles[] = {"/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt", "/etc/ssl/ca-bundle.pem",
                                   "/etc/pki/tls/cacert.pem", "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem", "/etc/ssl/cert.pem"};
constexpr const char* certificate_folders[] = {"/etc/ssl/certs", "/etc/pki/tls/certs"};

// Before this (2026-01-01) the MPC's clock has not been set: every certificate looks not yet valid.
constexpr std::time_t clock_floor = 1767225600;

struct Library {
    void* handle = nullptr;
    CurlCode (*global_init)(long) = nullptr;
    Curl* (*easy_init)() = nullptr;
    CurlCode (*easy_setopt)(Curl*, int, ...) = nullptr;
    CurlCode (*easy_perform)(Curl*) = nullptr;
    CurlCode (*easy_getinfo)(Curl*, int, ...) = nullptr;
    void (*easy_cleanup)(Curl*) = nullptr;
    const char* (*easy_strerror)(CurlCode) = nullptr;
    std::string why;              // why there is none
    std::string ca_file, ca_folder; // empty: libcurl's own
    std::string agent;
};

bool regular_file(const char* path) {
    struct stat about {};
    return ::stat(path, &about) == 0 && S_ISREG(about.st_mode) && about.st_size > 0;
}
bool folder(const char* path) {
    struct stat about {};
    return ::stat(path, &about) == 0 && S_ISDIR(about.st_mode);
}

// Opened the first time it is wanted, and kept (never closed: libcurl is not made to be unloaded).
const Library& library() {
    static Library lib;
    static std::once_flag once;
    std::call_once(once, [] {
        const char* named = std::getenv("MELODEE_CURL");
        const std::vector<std::string> names = named && *named ? std::vector<std::string> {named}
                                                               : std::vector<std::string> {"libcurl.so.4", "libcurl-gnutls.so.4"};
        for (const auto& name : names)
            if ((lib.handle = ::dlopen(name.c_str(), RTLD_NOW | RTLD_LOCAL))) break;
        if (!lib.handle) {
            lib.why = "this MPC has no libcurl (" + names.front() + ") to reach the internet with";
            return;
        }
        bool whole = true;
        const auto take = [&](auto& function, const char* name) {
            function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(::dlsym(lib.handle, name));
            whole = whole && function;
        };
        take(lib.global_init, "curl_global_init");
        take(lib.easy_init, "curl_easy_init");
        take(lib.easy_setopt, "curl_easy_setopt");
        take(lib.easy_perform, "curl_easy_perform");
        take(lib.easy_getinfo, "curl_easy_getinfo");
        take(lib.easy_cleanup, "curl_easy_cleanup");
        take(lib.easy_strerror, "curl_easy_strerror");
        // Once, before any handle, on this one thread (libcurl's global set-up is not safe to run on two at once).
        if (!whole || lib.global_init(global_default) != 0) {
            lib.handle = nullptr;
            lib.why = "this MPC's libcurl cannot be used";
            return;
        }
        if (const char* own = std::getenv("MELODEE_NET_CA"); own && *own) lib.ca_file = own;
        for (const char* bundle : bundles)
            if (lib.ca_file.empty() && regular_file(bundle)) lib.ca_file = bundle;
        for (const char* certificates : certificate_folders)
            if (lib.ca_file.empty() && lib.ca_folder.empty() && folder(certificates)) lib.ca_folder = certificates;
        lib.agent = std::string("Melodee/") + melodee_version();
    });
    return lib;
}

// One fetch's own, for libcurl's callbacks.
struct Transfer {
    using Clock = std::chrono::steady_clock;
    Transfer(const Library& l, Curl* c, uint64_t m, const std::function<bool(const char*, size_t)>& t, const std::atomic<bool>& s,
             const std::function<void(uint64_t)>& z, unsigned i)
        : lib(l), curl(c), most(m), take(t), stop(s), size(z), idle(std::chrono::seconds(i)), last(Clock::now()) {}
    const Library& lib;
    Curl* curl;
    uint64_t most;
    const std::function<bool(const char*, size_t)>& take;
    const std::atomic<bool>& stop;
    const std::function<void(uint64_t)>& size;
    Clock::duration idle;  // 0: no limit
    Clock::time_point last; // when something last came (the start, before anything did)
    uint64_t got = 0;
    long status = 0;
    bool answered = false, not_ok = false, too_large = false, refused = false, idled = false;
    std::string why; // what the caller's own functions threw
};

// The body as it comes: none but a 200's, `most` bytes at the most. 0 (not the bytes given) ends the fetch. Nothing
// thrown may cross libcurl's C frames.
size_t on_bytes(char* data, size_t size, size_t count, void* user) {
    auto& t = *static_cast<Transfer*>(user);
    const size_t n = size * count;
    try {
        if (t.stop.load(std::memory_order_relaxed)) return 0;
        if (!t.answered) {
            t.answered = true;
            t.lib.easy_getinfo(t.curl, info_response_code, &t.status);
            if (t.status != 200) {
                t.not_ok = true;
                return 0;
            }
            CurlOff length = -1;
            if (t.lib.easy_getinfo(t.curl, info_content_length_download_t, &length) == 0 && length >= 0) {
                if (uint64_t(length) > t.most) {
                    t.too_large = true;
                    return 0;
                }
                if (t.size) t.size(uint64_t(length));
            }
        }
        if (n > t.most - t.got) {
            t.too_large = true;
            return 0;
        }
        t.got += n;
        if (n) t.last = Transfer::Clock::now();
        if (n && !t.take(data, n)) {
            t.refused = true;
            return 0;
        }
        return n;
    } catch (const std::exception& error) {
        t.refused = true;
        t.why = error.what();
    } catch (...) {
        t.refused = true;
        t.why = "an error";
    }
    return 0;
}

// Called about once a second at the least, even while nothing comes (connecting too): non-zero ends the fetch. Nothing
// for `idle` ends it here, by when the last byte came (libcurl's own low-speed limit averages over five seconds).
int on_progress(void* user, CurlOff, CurlOff, CurlOff, CurlOff) {
    auto& t = *static_cast<Transfer*>(user);
    if (t.stop.load(std::memory_order_relaxed)) return 1;
    if (t.idle.count() && Transfer::Clock::now() - t.last >= t.idle) {
        t.idled = true;
        return 1;
    }
    return 0;
}

std::string lower(std::string text) {
    for (auto& c : text) c = char(std::tolower(static_cast<unsigned char>(c)));
    return text;
}
// scheme://host[:port] of `url`, in lower case.
std::string origin_of(const std::string& url) {
    const auto scheme = url.find("://");
    return lower(url.substr(0, scheme == std::string::npos ? 0 : url.find_first_of("/?#", scheme + 3)));
}
std::string shown(const std::string& text) { return text.size() <= 200 ? text : text.substr(0, 200) + "..."; }

std::string megabytes(uint64_t bytes) { return std::to_string((bytes + (1u << 20) - 1) >> 20) + " MB"; }

// The name servers libcurl is given (use_name_servers()), as checked.
std::mutex servers_lock;
std::string servers_given;

// One name server as use_name_servers() takes it: a.b.c.d, digits and dots alone (inet_pton refuses leading zeros and
// anything after it), neither this network (0/8), loopback (127/8), multicast nor reserved (224/3 and up).
bool name_server(const std::string& text) {
    if (text.empty() || text.size() > 15 || text.find_first_not_of("0123456789.") != std::string::npos) return false;
    in_addr address {};
    if (inet_pton(AF_INET, text.c_str(), &address) != 1) return false;
    const uint32_t first = ntohl(address.s_addr) >> 24;
    return first != 0 && first != 127 && first < 224;
}

} // namespace

bool use_name_servers(const std::string& servers) {
    bool good = true;
    size_t count = 0;
    for (size_t at = 0; good && !servers.empty();) {
        const size_t end = std::min(servers.find(',', at), servers.size());
        good = name_server(servers.substr(at, end - at)) && ++count <= 3;
        if (end == servers.size()) break;
        at = end + 1;
    }
    std::lock_guard<std::mutex> held(servers_lock);
    servers_given = good ? servers : std::string();
    return good;
}

std::string name_servers() {
    std::lock_guard<std::mutex> held(servers_lock);
    return servers_given;
}

// What a certificate's refusal says when the clock is the likely cause.
std::string clock_note(std::time_t now) {
    if (now >= clock_floor) return {};
    char date[32] {};
    std::tm parts {};
    gmtime_r(&now, &parts);
    std::strftime(date, sizeof date, "%Y-%m-%d", &parts);
    return std::string("the MPC's clock says ") + date + ", so no certificate can be checked; it is set once the internet is reached";
}

bool allowed(const std::string& url) {
    static const std::vector<std::string> plain = [] { // the origins, as origin_of() writes them
        std::vector<std::string> out;
        const char* given = std::getenv("MELODEE_NET_PLAIN");
        const std::string list = given ? given : "";
        for (size_t at = 0; at < list.size();) {
            const size_t end = std::min(list.find(',', at), list.size());
            const std::string one = origin_of(list.substr(at, end - at));
            if (one.rfind("http://", 0) == 0 && one.size() > 7) out.push_back(one);
            at = end + 1;
        }
        return out;
    }();
    if (url.rfind("https://", 0) == 0) return true;
    if (url.rfind("http://", 0) != 0) return false;
    const std::string from = origin_of(url);
    for (const auto& one : plain)
        if (one == from) return true;
    return false;
}

FetchResult fetch(const std::string& url, unsigned timeout_s, uint64_t most, const std::function<bool(const char*, size_t)>& take,
                  const std::atomic<bool>& stop, const std::function<void(uint64_t)>& size, unsigned idle_s) {
    FetchResult out;
    const auto& lib = library();
    if (!lib.handle) {
        out.error = FetchError::NoLibrary;
        out.why = lib.why;
        return out;
    }
    const bool plain = url.rfind("http://", 0) == 0;
    if (!allowed(url)) { // checked here, whatever the caller did: plain http only from where the environment says
        out.error = FetchError::Other;
        out.why = "not an https address: " + shown(url);
        return out;
    }
    if (stop.load()) {
        out.error = FetchError::Stopped;
        out.why = "stopped";
        return out;
    }
    Curl* curl = lib.easy_init();
    if (!curl) {
        out.error = FetchError::Other;
        out.why = "libcurl would not start";
        return out;
    }
    Transfer t(lib, curl, most, take, stop, size, idle_s);
    char error[error_size] {};
    const auto set = lib.easy_setopt;
    set(curl, opt_errorbuffer, error);
    set(curl, opt_url, url.c_str());
    set(curl, opt_httpget, 1L);
    set(curl, opt_nosignal, 1L); // timeouts without SIGALRM: other threads run
    set(curl, opt_useragent, lib.agent.c_str());
    // https alone, but where the address allowed is plain; a redirect only to https (both by name since 7.85, older
    // libraries by their bits). A library that takes neither fetches nothing: unlimited, a redirect could go anywhere.
    const auto limit = [&](int by_name, const char* names, int by_bits, long bits) {
        const CurlCode said = set(curl, by_name, names);
        return said == 0 || (said == unknown_option && set(curl, by_bits, bits) == 0);
    };
    if (!limit(opt_protocols_str, plain ? "http,https" : "https", opt_protocols, plain ? proto_http | proto_https : proto_https)
        || !limit(opt_redir_protocols_str, "https", opt_redir_protocols, proto_https)) {
        lib.easy_cleanup(curl);
        out.error = FetchError::Other;
        out.why = "this MPC's libcurl cannot be limited to https (its protocol options were refused)";
        return out;
    }
    set(curl, opt_followlocation, 1L);
    set(curl, opt_maxredirs, 10L);
    set(curl, opt_ssl_verifypeer, 1L);
    set(curl, opt_ssl_verifyhost, 2L);
    if (!lib.ca_file.empty()) set(curl, opt_cainfo, lib.ca_file.c_str());
    if (!lib.ca_folder.empty()) set(curl, opt_capath, lib.ca_folder.c_str());
    set(curl, opt_timeout, long(timeout_s));
    if (idle_s) set(curl, opt_connecttimeout, long(idle_s));
    set(curl, opt_failonerror, 1L); // an error's own page is never taken
    // The lease's name servers, where there are (they live until the fetch ends). A libcurl without c-ares answers "not
    // built in" (an old one "unknown option"): it keeps its own lookup.
    const std::string names = name_servers();
    if (!names.empty()) set(curl, opt_dns_servers, names.c_str());
    set(curl, opt_maxfilesize_large, CurlOff(most > uint64_t(INT64_MAX) ? INT64_MAX : int64_t(most)));
    set(curl, opt_writefunction, &on_bytes);
    set(curl, opt_writedata, &t);
    set(curl, opt_noprogress, 0L);
    set(curl, opt_xferinfofunction, &on_progress);
    set(curl, opt_xferinfodata, &t);
    const CurlCode code = lib.easy_perform(curl);
    long status = 0;
    if (lib.easy_getinfo(curl, info_response_code, &status) == 0) out.status = int(status);
    lib.easy_cleanup(curl);
    if (code == 0 && out.status == 200) return out; // whole, every byte taken
    const std::string said = error[0] ? std::string(error) : std::string(lib.easy_strerror(code));
    if (stop.load()) {
        out.error = FetchError::Stopped;
        out.why = "stopped";
    } else if (t.idled) {
        out.error = FetchError::NoNetwork;
        out.why = "nothing came for " + std::to_string(idle_s) + " s";
    } else if (code == aborted_by_callback) {
        out.error = FetchError::Stopped;
        out.why = "stopped";
    } else if (t.too_large || code == filesize_exceeded) {
        out.error = FetchError::TooLarge;
        out.why = "larger than " + megabytes(most);
    } else if (t.refused) {
        out.error = FetchError::Write;
        out.why = t.why.empty() ? "what came could not be kept" : t.why;
    } else if (t.not_ok || code == http_returned_error || code == 0) {
        out.error = FetchError::Http;
        out.why = "the server answered " + std::to_string(out.status);
    } else if (network_code(code)) {
        out.error = FetchError::NoNetwork;
        out.why = said;
    } else if (certificate_code(code)) {
        out.error = FetchError::Certificate;
        const auto clock = clock_note(std::time(nullptr));
        out.why = clock.empty() ? "the certificate was refused: " + said : clock;
    } else {
        out.error = FetchError::Other;
        out.why = said;
    }
    return out;
}

const char* error_name(FetchError error) {
    switch (error) {
    case FetchError::None: return "";
    case FetchError::NoLibrary: return "no library";
    case FetchError::NoNetwork: return "no internet";
    case FetchError::Certificate: return "certificate";
    case FetchError::Http: return "server";
    case FetchError::TooLarge: return "too large";
    case FetchError::Stopped: return "stopped";
    case FetchError::Write: return "not kept";
    case FetchError::Other: return "other";
    }
    return "other";
}

} // namespace melodee::net
