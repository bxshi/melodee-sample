// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/net/page_access.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <sys/random.h>
#include <unistd.h>

namespace melodee::net {
namespace {
constexpr unsigned wrong_limit = 5;
constexpr uint64_t wait_ms = 60000;
constexpr size_t session_limit = 16;
const std::string cookie_name = "melodee=";

// Six digits, each PIN as likely as any other: a number past the last whole million is drawn again.
std::string make_pin() {
    constexpr uint32_t pins = 1000000, whole = UINT32_MAX / pins * pins;
    uint32_t number = 0;
    do {
        if (::getentropy(&number, sizeof number) != 0) return {};
    } while (number >= whole);
    char text[8];
    std::snprintf(text, sizeof text, "%06u", unsigned(number % pins));
    return text;
}

std::string make_token() {
    unsigned char bytes[16];
    if (::getentropy(bytes, sizeof bytes) != 0) return {};
    std::string text;
    for (unsigned char byte : bytes) {
        char hex[3];
        std::snprintf(hex, sizeof hex, "%02x", byte);
        text += hex;
    }
    return text;
}

uint64_t machine_ms() {
    return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
} // namespace

PageAccess::PageAccess(Clock given) : clock(given ? std::move(given) : Clock(machine_ms)), digits(make_pin()) {}

std::string PageAccess::pin() const {
    std::lock_guard<std::mutex> held(lock);
    return digits;
}

void PageAccess::renew() {
    std::lock_guard<std::mutex> held(lock);
    digits = make_pin();
    sessions.clear();
    wrong = 0;
}

PageAccess::Entry PageAccess::enter(const std::string& pin, std::string& token) {
    std::lock_guard<std::mutex> held(lock);
    token.clear();
    const uint64_t now = clock();
    if (wrong >= wrong_limit) {
        if (now - closed_at < wait_ms) return Entry::Wait;
        wrong = 0;
    }
    if (digits.empty() || pin != digits || (token = make_token()).empty()) {
        if (++wrong >= wrong_limit) closed_at = now;
        return Entry::Wrong;
    }
    wrong = 0;
    if (sessions.size() >= session_limit) sessions.pop_front();
    sessions.push_back(token);
    return Entry::In;
}

bool PageAccess::known(const std::string& cookies) const {
    std::lock_guard<std::mutex> held(lock);
    for (size_t at = 0; at < cookies.size();) {
        size_t end = cookies.find(';', at);
        if (end == std::string::npos) end = cookies.size();
        while (at < end && cookies[at] == ' ') ++at;
        if (cookies.compare(at, cookie_name.size(), cookie_name) == 0 && at + cookie_name.size() < end
            && std::find(sessions.begin(), sessions.end(), cookies.substr(at + cookie_name.size(), end - at - cookie_name.size())) != sessions.end())
            return true;
        at = end + 1;
    }
    return false;
}

} // namespace melodee::net
