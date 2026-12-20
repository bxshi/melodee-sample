// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// An iPhone's internet: the blocks it sends (src/melodee/net/phone_frames.h), what its state is taken from
// (net/phone_state.h), and the two programs started, watched and ended (net/iphone_tether.h), with scripts in their place.
#include "melodee/net/iphone_tether.h"
#include "melodee/net/phone_frames.h"
#include "melodee/shell/stems_find.h"
#include <cerrno>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <random>
#include <signal.h>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

namespace fs = std::filesystem;
using namespace melodee::net;
using Bytes = std::vector<uint8_t>;

// ---------------------------------------------------------------- blocks

static void put(Bytes& block, size_t at, size_t value) { block[at] = uint8_t(value); block[at + 1] = uint8_t(value >> 8); }

// A block as iOS builds it: its header, its table, the frames after it.
static Bytes ncm(const std::vector<Bytes>& frames) {
    Bytes block(phone_block_head, 0);
    std::copy_n("NCMH", 4, block.begin());
    std::copy_n("NCM0", 4, block.begin() + 12);
    put(block, 4, 12);
    put(block, 10, 12);
    for (size_t n = 0; n < frames.size(); ++n) {
        put(block, 20 + n * 4, block.size());
        put(block, 22 + n * 4, frames[n].size());
        block.insert(block.end(), frames[n].begin(), frames[n].end());
    }
    return block;
}

// Read from memory of exactly its size, so that a sanitizer sees a byte too many.
static PhoneBlock read(const Bytes& block, bool as_ncm, std::vector<Bytes>& out) {
    out.clear();
    std::unique_ptr<uint8_t[]> exact(new uint8_t[block.size()]);
    std::copy(block.begin(), block.end(), exact.get());
    return read_phone_block(exact.get(), block.size(), as_ncm, [&](const uint8_t* frame, size_t size) {
        CHECK(frame >= exact.get() && frame + size <= exact.get() + block.size() && size >= phone_frame_min && size <= phone_frame_max);
        out.emplace_back(frame, frame + size);
    });
}

static void blocks() {
    std::vector<Bytes> got;
    const Bytes small(60, 1), large(1514, 2), least(14, 3);
    CHECK(read(ncm({small}), true, got) == PhoneBlock::Frames && got == std::vector<Bytes>({small}));
    CHECK(read(ncm({small, large, least}), true, got) == PhoneBlock::Frames && got == std::vector<Bytes>({small, large, least}));
    CHECK(read(ncm(std::vector<Bytes>(22, small)), true, got) == PhoneBlock::Frames && got.size() == 22); // a full table, no end in it
    CHECK(read(ncm({}), true, got) == PhoneBlock::Empty && got.empty());
    CHECK(read({}, true, got) == PhoneBlock::Empty && read({}, false, got) == PhoneBlock::Empty);
    CHECK(read({0, 1, 9, 9}, true, got) == PhoneBlock::Control && read({0, 1, 9, 9}, false, got) == PhoneBlock::Control);

    // An older phone's: two bytes, then one frame.
    Bytes old(2, 0);
    old.insert(old.end(), small.begin(), small.end());
    CHECK(read(old, false, got) == PhoneBlock::Frames && got == std::vector<Bytes>({small}));
    CHECK(read({0}, false, got) == PhoneBlock::Bad && read(Bytes(15, 0), false, got) == PhoneBlock::Bad);
    CHECK(read(Bytes(2 + 1519, 0), false, got) == PhoneBlock::Bad && got.empty());

    const auto bad = [&](const std::function<void(Bytes&)>& change, size_t before = 0) {
        Bytes block = ncm({small, large});
        change(block);
        CHECK(read(block, true, got) == PhoneBlock::Bad && got.size() == before);
    };
    bad([](Bytes& b) { b[0] = 'X'; });
    bad([](Bytes& b) { b[12] = 'X'; });
    bad([](Bytes& b) { put(b, 10, 16); });                 // the table somewhere else
    bad([](Bytes& b) { b.resize(phone_block_head - 1); }); // cut in the table
    bad([](Bytes& b) { b.resize(phone_block_head); });     // nothing after it
    bad([](Bytes& b) { b.pop_back(); }, 1);                // the last frame's last byte missing
    bad([](Bytes& b) { put(b, 20, 0); });                  // a frame in the header
    bad([](Bytes& b) { put(b, 20, phone_block_head - 1); });
    bad([](Bytes& b) { put(b, 20, b.size()); });           // at the end, past it, as far as it goes
    bad([](Bytes& b) { put(b, 24, 0xffff); }, 1);
    bad([](Bytes& b) { put(b, 22, 0xffff); });
    bad([](Bytes& b) { put(b, 22, 0); });                  // no length, too short, too long for a frame
    bad([](Bytes& b) { put(b, 22, 13); });
    bad([](Bytes& b) { put(b, 22, 1519); });

    std::mt19937 random(7); // whatever comes, nothing outside is read (read() above)
    for (unsigned n = 0; n < 200000; ++n) {
        Bytes block = ncm({small, large});
        for (unsigned k = random() % 12; k > 0; --k) block[random() % phone_block_head] = uint8_t(random());
        block.resize(random() % (block.size() + 1));
        read(block, n % 4 != 0, got);
    }
}

// ---------------------------------------------------------------- the state

static void states() {
    PhoneSeen seen;
    CHECK(phone_state(seen) == PhoneState::Starting);
    seen.carrier = true; // it says so before Trust too
    CHECK(phone_state(seen) == PhoneState::Starting && !phone_cable(seen));
    seen.attached = true;
    CHECK(phone_state(seen) == PhoneState::Trust && !phone_cable(seen));
    seen.record = true;
    CHECK(phone_state(seen) == PhoneState::Connecting && !phone_cable(seen));
    seen.silent = phone_silence; // a record the phone has forgotten
    CHECK(phone_state(seen) == PhoneState::Trust && phone_cable(seen));
    seen.received = true;
    CHECK(phone_state(seen) == PhoneState::Connecting && phone_cable(seen));
    seen.address = true;
    CHECK(phone_state(seen) == PhoneState::Online);
    seen.carrier = false;
    CHECK(phone_state(seen) == PhoneState::HotspotOff && !phone_cable(seen));
    PhoneSeen off;
    off.attached = off.record = true;
    CHECK(phone_state(off) == PhoneState::HotspotOff);

    for (const PhoneState state : {PhoneState::None, PhoneState::Starting, PhoneState::Trust, PhoneState::HotspotOff, PhoneState::Connecting, PhoneState::Online}) {
        PhoneState back = PhoneState::None;
        CHECK(read_phone_line(phone_line(state), back) && back == state);
    }
    PhoneState kept = PhoneState::Trust;
    CHECK(!read_phone_line("Trust", kept) && !read_phone_line("", kept) && !read_phone_line("trust ", kept) && kept == PhoneState::Trust);
}

// ---------------------------------------------------------------- the programs

static fs::path top;
static std::string text(const fs::path& path) {
    std::ifstream in(path);
    std::stringstream all;
    all << in.rdbuf();
    return all.str();
}
static size_t lines(const std::string& name) {
    const std::string all = text(top / name);
    return size_t(std::count(all.begin(), all.end(), '\n'));
}
static bool until(const std::function<bool()>& done, double seconds = 10) {
    for (const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds); std::chrono::steady_clock::now() < end;) {
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return done();
}
static void rest(unsigned ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static void plug(const std::string& name, const char* vendor, const char* product) {
    fs::create_directories(top / "usb" / name);
    std::ofstream(top / "usb" / name / "idVendor") << vendor << "\n";
    std::ofstream(top / "usb" / name / "idProduct") << product << "\n";
}
static void script(const fs::path& path, const std::string& body) {
    fs::create_directories(path.parent_path());
    std::ofstream(path) << "#!/bin/sh\nT='" << top.string() << "'\n" << body;
}
static mode_t mode(const fs::path& path) {
    struct stat is {};
    return ::stat(path.c_str(), &is) == 0 ? is.st_mode & 07777 : 0;
}
static bool runs(const std::string& name) { // the last one started
    std::istringstream all(text(top / name));
    long pid = 0;
    for (std::string line; std::getline(all, line);) pid = std::atol(line.c_str());
    return pid > 0 && ::kill(pid_t(pid), 0) == 0;
}

// Their own pids and words written down; the second says what the file `say` holds, each time it changes, and leaves
// with the number in `leave`.
static const std::string mux_script = "echo \"$$ $*\" >> $T/mux.log\necho UDID-00008030\necho UDID-00008030 >&2\nexec sleep 300\n";
static const std::string link_script = "echo \"$$ $* $USBMUXD_SOCKET_ADDRESS\" >> $T/link.log\nwas=\nwhile :; do\n"
    "  if [ -f $T/leave ]; then c=$(cat $T/leave); rm -f $T/leave; exit $c; fi\n"
    "  now=$(cat $T/say 2>/dev/null); if [ \"$now\" != \"$was\" ]; then was=$now; echo \"$now\"; fi\n  sleep 0.02\ndone\n";

static TetherSetup setup() {
    TetherSetup made;
    made.devices = (top / "usb").string();
    made.run = (top / "run").string();
    made.programs = [](const std::string& card) { return melodee::find_iphone_programs(top / "app", card); };
    made.mounted = [](int) { return true; };
    made.look_ms = 20; made.pause_ms = 200; made.pause_most_ms = 400; made.end_ms = 1000;
    return made;
}
static void fresh() {
    fs::remove_all(top);
    fs::create_directories(top / "usb/usb1"); // a bus, which has IDs of its own
    plug("1-1", "05e3", "0610");              // the hub
    script(top / "app/iphone/usbmuxd", mux_script);
    script(top / "app/iphone/iphone-link", link_script);
}

static void programs() {
    fresh();
    {
        IphoneTether tether(setup());
        plug("1-1.2", "05ac", "12a8");
        tether.want(false, {}); // a phone there, and the port a device: nothing runs
        rest(100);
        CHECK(tether.state() == PhoneState::None && !fs::exists(top / "run"));

        fs::remove_all(top / "usb/1-1.2");
        plug("1-1.3", "05ac", "024f"); // Apple's, and no phone
        tether.want(true, {});
        rest(100);
        CHECK(tether.state() == PhoneState::None && !fs::exists(top / "mux.log"));

        plug("1-1.2", "05ac", "12a8");
        CHECK(until([&] { return lines("mux.log") == 1 && lines("link.log") == 1 && tether.state() == PhoneState::Starting; }));
        const std::string socket = (top / "run/mux").string();
        CHECK(text(top / "mux.log").find(" -C " + (top / "run/lockdown").string() + " -S " + socket + " -P NONE\n") != std::string::npos);
        CHECK(text(top / "link.log").find(" iphone0 UNIX:" + socket + "\n") != std::string::npos);
        CHECK(mode(top / "run/lockdown") == 0700 && mode(top / "run") == 0700);

        for (const PhoneState state : {PhoneState::Trust, PhoneState::HotspotOff, PhoneState::Connecting, PhoneState::Online}) {
            std::ofstream(top / "say.new") << phone_line(state);
            fs::rename(top / "say.new", top / "say");
            CHECK(until([&] { return tether.state() == state; }));
        }

        fs::remove_all(top / "usb/1-1.2"); // pulled out: both end
        CHECK(until([&] { return tether.state() == PhoneState::None; }) && !runs("mux.log") && !runs("link.log") && !fs::exists(top / "run"));

        plug("1-1.2", "05ac", "12a8"); // in again, then USB HOST Off
        CHECK(until([&] { return tether.state() == PhoneState::Online; }) && runs("mux.log") && runs("link.log"));
        tether.want(false, {});
        CHECK(until([&] { return tether.state() == PhoneState::None; }) && !runs("mux.log") && !runs("link.log"));
        tether.want(true, {});
        CHECK(until([&] { return tether.state() == PhoneState::Online; }) && lines("mux.log") == 3 && lines("link.log") == 3);
    }
    CHECK(!runs("mux.log") && !runs("link.log")); // Melodee's end
}

static void failures() {
    fresh();
    plug("1-1.2", "05ac", "12a8");
    {
        IphoneTether tether(setup());
        std::ofstream(top / "say") << "online";
        tether.want(true, {});
        CHECK(until([&] { return tether.state() == PhoneState::Online; }));
        std::ofstream(top / "leave") << 0; // the phone's own end: the link alone, again soon
        CHECK(until([&] { return lines("link.log") == 2; }) && lines("mux.log") == 1 && runs("mux.log"));
        CHECK(until([&] { return tether.state() == PhoneState::Online; }));
    }
    fresh(); // one that fails at once: a pause each time, longer
    plug("1-1.2", "05ac", "12a8");
    script(top / "app/iphone/iphone-link", "echo $$ >> $T/link.log\nexit 1\n");
    {
        IphoneTether tether(setup());
        tether.want(true, {});
        rest(1500); // 0, 200, 600, 1000, 1400 ms at the most
        CHECK(lines("link.log") >= 2 && lines("link.log") <= 5 && lines("mux.log") == 1 && tether.state() == PhoneState::Starting);
    }
    fresh(); // an install without the programs, or with one of them: as before there were any
    plug("1-1.2", "05ac", "12a8");
    fs::remove(top / "app/iphone/usbmuxd");
    {
        IphoneTether tether(setup());
        tether.want(true, {});
        rest(100);
        CHECK(tether.state() == PhoneState::None && !fs::exists(top / "run") && lines("link.log") == 0);
    }
    fresh(); // on the card, as a release has them
    plug("1-1.2", "05ac", "12a8");
    fs::create_directories(top / "card/autorun/melodee");
    fs::rename(top / "app/iphone", top / "card/autorun/melodee/iphone");
    {
        IphoneTether tether(setup());
        tether.want(true, (top / "card").string());
        CHECK(until([&] { return lines("link.log") == 1; }));
        fs::remove_all(top / "card"); // they run from their copies
        CHECK(runs("link.log"));
    }
}

static void folder() {
    fresh();
    const std::string path = (top / "private").string();
    ::umask(0);
    CHECK(private_folder(path) && mode(path) == 0700 && private_folder(path));
    ::chmod(path.c_str(), 0775);
    CHECK(private_folder(path) && mode(path) == 0700);
    CHECK(!private_folder((top / "missing/private").string()));
    std::ofstream(top / "file") << "x";
    fs::create_directory_symlink(path, top / "link");
    CHECK(!private_folder((top / "file").string()) && !private_folder((top / "link").string()));
}

// The pairing records: used in RAM, kept on the card, and nowhere where the card is not.
static void records() {
    const std::string card = (top / "card").string();
    const fs::path kept = top / "card/Melodee/iPhone", used = top / "run/lockdown";
    const auto say = [](PhoneState state) {
        std::ofstream(top / "say.new") << phone_line(state);
        fs::rename(top / "say.new", top / "say");
    };
    fresh();
    fs::create_directories(card);
    plug("1-1.2", "05ac", "12a8");
    {
        IphoneTether tether(setup());
        tether.want(true, card);
        say(PhoneState::Trust);
        CHECK(until([&] { return tether.state() == PhoneState::Trust; }) && !fs::exists(kept));
        std::ofstream(used / "SystemConfiguration.plist") << "host";
        std::ofstream(used / "UDID.plist") << "keys";
        say(PhoneState::Connecting);
        CHECK(until([&] { return text(kept / "UDID.plist") == "keys"; }) && text(kept / "SystemConfiguration.plist") == "host");
        std::ofstream(used / "UDID.plist") << "new keys"; // changed later: kept at the end
        tether.want(false, card);
        CHECK(until([&] { return tether.state() == PhoneState::None; }) && text(kept / "UDID.plist") == "new keys" && !fs::exists(top / "run"));
        std::ofstream(kept / "._UDID.plist") << "a Mac's";
        tether.want(true, card); // the next time: no Trust again
        CHECK(until([&] { return tether.state() == PhoneState::Connecting; }) && text(used / "UDID.plist") == "new keys" &&
              text(used / "SystemConfiguration.plist") == "host" && !fs::exists(used / "._UDID.plist"));
    }
    fresh(); // the card gone, its folder left behind on the MPC's own storage: nothing is written there
    fs::create_directories(card);
    plug("1-1.2", "05ac", "12a8");
    {
        TetherSetup gone = setup();
        gone.mounted = {}; // a plain folder is no mount of its own
        IphoneTether tether(gone);
        tether.want(true, card);
        say(PhoneState::Trust);
        CHECK(until([&] { return tether.state() == PhoneState::Trust; }));
        std::ofstream(used / "UDID.plist") << "keys";
        say(PhoneState::Online);
        CHECK(until([&] { return tether.state() == PhoneState::Online; }));
        tether.want(false, card);
        CHECK(until([&] { return tether.state() == PhoneState::None; }) && fs::is_empty(card));
    }
    CHECK(TetherSetup().run.rfind("/run/", 0) == 0); // RAM, never the MPC's own storage
}

int main(int argc, char** argv) {
    CHECK(argc == 2);
    if (std::string(argv[1]) == "blocks") { blocks(); return 0; }
    top = fs::path(argv[1]) / "iphone";
    blocks();
    states();
    programs();
    failures();
    folder();
    records();
    std::puts("iphone ok");
}
