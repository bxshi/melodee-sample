// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/net/phone_state.h"
#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <string>
#include <sys/types.h>
#include <thread>

// An iPhone in the hub that shares its internet (Personal Hotspot). The firmware's kernel has no driver for it, so two
// programs beside Melodee do the work (tools/iphone/build.py): usbmuxd pairs with the phone, iphone-link joins its
// tethering to a network interface, iphone0, which the firmware's connman configures as it does a USB Ethernet adapter
// (net/adapter.h reads it). They run only while the port is a USB host and an Apple phone is on it. Their output but the
// link program's state word is thrown away: it can name the phone.
namespace melodee::net {

struct TetherSetup {
    std::string devices = "/sys/bus/usb/devices";
    // In RAM: the programs' copies (the card is mounted noexec), usbmuxd's socket and its pairing records (lockdown),
    // which are kept on the card, in Melodee/iPhone, and never on the MPC's own storage.
    std::string run = "/run/melodee-iphone";
    // Whether the folder `top` (opened) is a card's own mount, not the folder it was mounted on (the MPC's own storage);
    // unset: schwung::mount_of_its_own().
    std::function<bool(int top)> mounted;
    // The folder with both programs, empty where there is none. `card`: the card's top folder, or empty.
    std::function<std::string(const std::string& card)> programs;
    unsigned look_ms = 1000, pause_ms = 5000, pause_most_ms = 60000, end_ms = 2000;
};

inline constexpr const char* mux_program = "usbmuxd";
inline constexpr const char* link_program = "iphone-link";

class IphoneTether {
public:
    explicit IphoneTether(TetherSetup setup);
    ~IphoneTether(); // both programs ended
    // Service thread: whether the port is a USB host, and where the card is. The first time it is a host starts the
    // thread, on the cores the service thread is kept on.
    void want(bool host, const std::string& card);
    PhoneState state() const { return now.load(std::memory_order_relaxed); } // any thread

private:
    using Clock = std::chrono::steady_clock;
    struct Program {
        const char* name;
        pid_t pid = -1;
        Clock::time_point started {}, next {}; // when it was started; not again before
        unsigned pause = 0;                    // ms, after it failed
    };
    void run();
    void look();                  // one pass: the phone, the programs
    bool phone_there() const;
    bool prepare();               // the folder in RAM, the programs' copies and the card's records
    int records(bool make, const std::string& top) const; // the card's records folder, opened; -1 without a card
    void load_records(const std::string& top); // the card's into RAM
    void save_records();                       // those that are new or changed onto the card
    void start(Program& program);
    void reap(Program& program);  // one that has ended by itself
    void end(Program& program);
    void end_all();
    void hear(bool last);         // the link program's words
    void show(PhoneState state);

    const TetherSetup setup;
    std::atomic<PhoneState> now {PhoneState::None};
    std::mutex lock;
    bool wanted = false, stopping = false; // under lock
    std::string card;                      // under lock
    int wake[2] = {-1, -1};
    std::thread thread;
    // The thread's own.
    Program mux {mux_program}, link {link_program};
    int words = -1; // the link program's output
    std::string line;
    bool ready = false; // prepared for this phone
    Clock::time_point prepare_next {};
};

// `path` as a folder only its owner opens (0700), made where it is missing. False where it cannot be: a link, a file or
// another's folder stands there, or the folder above is missing.
bool private_folder(const std::string& path);

} // namespace melodee::net
