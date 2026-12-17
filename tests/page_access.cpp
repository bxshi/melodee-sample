// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The web page's PIN, its sessions and the wait after wrong ones (src/melodee/net/page_access.h), on a made-up clock.
#include "melodee/net/page_access.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)
using melodee::net::PageAccess;
using Entry = PageAccess::Entry;

static bool digits(const std::string& pin) {
    return pin.size() == 6 && std::all_of(pin.begin(), pin.end(), [](char c) { return c >= '0' && c <= '9'; });
}
static std::string other(const std::string& pin) { return (pin[0] == '9' ? "0" : std::string(1, char(pin[0] + 1))) + pin.substr(1); }

int main() {
    uint64_t now = 5000;
    PageAccess access([&] { return now; });
    CHECK(digits(access.pin()));
    bool differs = false, leading_zero = false;
    for (int i = 0; i < 400; ++i) {
        const std::string before = access.pin();
        access.renew();
        CHECK(digits(access.pin()));
        differs = differs || access.pin() != before;
        leading_zero = leading_zero || access.pin()[0] == '0';
    }
    CHECK(differs && leading_zero);

    // In: a token its browser is known by.
    std::string token, none;
    CHECK(access.enter(access.pin(), token) == Entry::In);
    CHECK(token.size() == 32 && token.find_first_not_of("0123456789abcdef") == std::string::npos);
    CHECK(access.known("melodee=" + token));
    CHECK(access.known("theme=dark; melodee=" + token + "; x=1") && access.known("melodee=old;melodee=" + token));
    std::string off = token;
    off.back() = off.back() == '0' ? '1' : '0';
    CHECK(!access.known("melodee=" + off) && !access.known("") && !access.known("melodee=") && !access.known("melodee"));
    CHECK(!access.known("xmelodee=" + token) && !access.known("melodee=" + token + "0") && !access.known(token));

    // Five wrong, from anyone: no new sign-in for a minute, the right PIN neither; who is in stays in.
    const std::string wrong = other(access.pin());
    for (int i = 0; i < 5; ++i) CHECK(access.enter(wrong, none) == Entry::Wrong && none.empty());
    CHECK(access.enter(access.pin(), none) == Entry::Wait && none.empty());
    CHECK(access.known("melodee=" + token));
    now += 59999;
    CHECK(access.enter(access.pin(), none) == Entry::Wait);
    now += 1;
    CHECK(access.enter(access.pin(), none) == Entry::In && access.known("melodee=" + none));

    // A right one starts the count again; after the wait too.
    for (int round = 0; round < 3; ++round) {
        for (int i = 0; i < 4; ++i) CHECK(access.enter(wrong, none) == Entry::Wrong);
        CHECK(access.enter(access.pin(), none) == Entry::In);
    }
    for (int i = 0; i < 5; ++i) CHECK(access.enter(i & 1 ? "" : "letters", none) == Entry::Wrong);
    CHECK(access.enter(wrong, none) == Entry::Wait);
    now += 60000;
    for (int i = 0; i < 5; ++i) CHECK(access.enter(wrong, none) == Entry::Wrong);
    CHECK(access.enter(wrong, none) == Entry::Wait);

    // NEW PIN: everyone out, and no wait.
    const std::string old = access.pin();
    access.renew();
    CHECK(!access.known("melodee=" + token));
    CHECK(access.enter(access.pin(), token) == Entry::In);

    // Sixteen browsers: the next ends the oldest.
    std::vector<std::string> tokens {token};
    for (int i = 0; i < 16; ++i) {
        CHECK(access.enter(access.pin(), token) == Entry::In);
        CHECK(std::find(tokens.begin(), tokens.end(), token) == tokens.end());
        tokens.push_back(token);
    }
    CHECK(!access.known("melodee=" + tokens[0]));
    for (size_t i = 1; i < tokens.size(); ++i) CHECK(access.known("melodee=" + tokens[i]));

    PageAccess own; // the machine's clock, a PIN at once
    CHECK(digits(own.pin()) && own.enter(own.pin(), token) == Entry::In);
}
