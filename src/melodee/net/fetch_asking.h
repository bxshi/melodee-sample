// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/net/https.h"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

// A fetch (https.h) that asks for the internet where there is none, as Schwung's manager (schwung/manager.h) and the
// plug-in store (store/store.h) both do it, and what a fetch says of the network. The caller's thread.
namespace melodee::net {

// Where one try of a fetch goes: opened before it (false with why: not tried), closed after it, with its result.
struct Into {
    std::function<bool(std::string& why)> open;
    std::function<bool(const char*, size_t)> take;
    std::function<void(uint64_t)> size;
    std::function<void(const FetchResult&)> close;
};
inline Into into_text(std::string& text) { // memory; each try starts empty
    return {[&text](std::string&) { text.clear(); return true; },
            [&text](const char* data, size_t n) { text.append(data, n); return true; }, {}, [](const FetchResult&) {}};
}

// fetch() into `into`, tried once more where it failed for the network's sake, unless `ask` (asks for the internet, and
// says whether there is some) says there is none. `into` is closed before `ask` is called, so nothing of a card's is open
// while it waits. `noted` is told each try's result. `stop` set ends it at once (Stopped).
inline FetchResult fetch_asking(const std::string& url, unsigned timeout_s, unsigned idle_s, uint64_t most, const Into& into,
                                const std::atomic<bool>& stop, const std::function<void(const FetchResult&)>& noted,
                                const std::function<bool()>& ask) {
    for (int tries = 0;; ++tries) {
        std::string why;
        if (!into.open(why)) return {FetchError::Write, 0, why};
        auto result = fetch(url, timeout_s, most, into.take, stop, into.size, idle_s);
        into.close(result);
        noted(result);
        if (tries > 0 || !network_failure(result) || stop) return result;
        const bool there = ask();
        if (stop) return {FetchError::Stopped, 0, "stopped"};
        if (!there) return result;
    }
}

// What `result` says of the network, as schwung::ManagerState has it (network, network_why); nothing where it was
// stopped, or failed for another reason.
inline void note_network(const FetchResult& result, std::string& state, std::string& why) {
    switch (result.error) {
    case FetchError::None:
    case FetchError::Http:
    case FetchError::TooLarge:
    case FetchError::Write: state = "online"; why.clear(); break;
    case FetchError::NoNetwork: state = "offline"; why = result.why; break;
    case FetchError::Certificate: state = "certificate"; why = result.why; break;
    case FetchError::NoLibrary: state = "no_library"; why = result.why; break;
    default: break;
    }
}

} // namespace melodee::net
