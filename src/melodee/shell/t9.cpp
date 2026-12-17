// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/t9.h"
#include "melodee/shell/t9_data.h"
#include <algorithm>
#include <cstring>

namespace melodee {
namespace {
constexpr uint32_t used_weight = 1u << 16, learned_weight = 1u << 20; // over every built-in word's, by its place

// The words in a name, as capitals: its runs of letters, of two or more.
template<class F> void words_in(std::string_view name, F&& take) {
    std::string word;
    for (size_t n = 0; n <= name.size(); ++n) {
        const char c = n < name.size() ? NameEntry::upper(name[n]) : ' ';
        if (NameEntry::letter(c)) { word += c; continue; }
        if (word.size() > 1) take(word);
        word.clear();
    }
}
unsigned place(char c) { return NameEntry::letter(c) ? unsigned(NameEntry::upper(c) - 'A') + 1 : 0; }
} // namespace

std::string WordBook::keys_of(std::string_view word) {
    std::string keys;
    for (char c : word) {
        const unsigned pad = NameEntry::pad_of(c);
        if (!NameEntry::letter(c) || pad >= 16) return {};
        keys += char(pad);
    }
    return keys;
}

WordBook::WordBook() {
    words.reserve(1200);
    uint32_t weight = used_weight - 1;
    words_in(t9_data::words, [&](const std::string& w) { words.push_back({w, keys_of(w), weight--}); });
}

void WordBook::add(std::string_view name, uint32_t weight) {
    words_in(name, [&](const std::string& w) {
        for (auto& known : words) if (known.text == w) { known.weight = std::max(known.weight, weight); return; }
        words.push_back({w, keys_of(w), weight});
    });
}
void WordBook::use(std::string_view name) { add(name, used_weight); }
void WordBook::learn(std::string_view name) { add(name, learned_weight + ++learned); }

std::vector<std::string> WordBook::find(std::string_view keys, std::string_view fixed, bool longer, size_t most) const {
    std::vector<const Word*> found;
    for (const auto& w : words) {
        if (longer ? w.keys.size() <= keys.size() : w.keys.size() != keys.size()) continue;
        if (w.keys.compare(0, keys.size(), keys)) continue;
        bool fits = true;
        for (size_t n = 0; n < fixed.size() && n < keys.size(); ++n) fits &= !fixed[n] || fixed[n] == w.text[n];
        if (fits) found.push_back(&w);
    }
    std::stable_sort(found.begin(), found.end(), [](const Word* a, const Word* b) { return a->weight > b->weight; });
    std::vector<std::string> out;
    for (const auto* w : found) { if (out.size() >= most) break; out.push_back(w->text); }
    return out;
}

std::string WordBook::guess(std::string_view before, unsigned pad) {
    std::string letters;
    for (const char* c = NameEntry::keys[pad % 16]; *c; ++c) if (NameEntry::letter(*c)) letters += *c;
    if (letters.empty()) return letters;
    const unsigned last = before.empty() ? 0 : place(before.back()), first = last && before.size() > 1 ? place(before[before.size() - 2]) : 0;
    const unsigned key = unsigned(NameEntry::pad_digit(pad) - '2');
    for (char n = t9_data::orders[(first * 27 + last) * 8 + key]; n > 'A'; --n) std::next_permutation(letters.begin(), letters.end());
    return letters;
}

std::string kept_words(const std::string& kept, std::string_view name, size_t room) {
    std::vector<std::string> all;
    auto last = [&](const std::string& w) { all.erase(std::remove(all.begin(), all.end(), w), all.end()); all.push_back(w); };
    words_in(kept, last);
    words_in(name, last);
    std::string out;
    for (auto w = all.rbegin(); w != all.rend(); ++w) {
        if (out.size() + w->size() + !out.empty() > room) break;
        out = out.empty() ? *w : *w + " " + out;
    }
    return out;
}

// The open word as `word` (capitals) in the case in force, its keys kept: a longer word's letters get theirs.
void NameTyper::show(NameEntry& e, const std::string& word) {
    const unsigned from = e.open_from();
    const bool same = word.size() == size_t(e.cursor - from);
    std::array<uint8_t, NameEntry::capacity> by {};
    std::copy(e.by + from, e.by + e.cursor, by.begin());
    if (!same) {
        if (e.length - (e.cursor - from) + word.size() > e.limit) return; // no room
        for (size_t n = 0; n < word.size(); ++n) by[n] = uint8_t(NameEntry::pad_of(word[n]) + 1);
        while (e.cursor > from) e.erase();
        for (char c : word) e.insert(c);
    }
    for (size_t n = 0; n < word.size(); ++n) {
        e.by[from + n] = by[n];
        e.text[from + n] = e.cased(word[n], from + unsigned(n));
    }
}

void NameTyper::read(NameEntry& e, bool first) {
    choices.clear();
    e.readings = e.choices = e.reading = 0; e.word = false;
    const unsigned from = e.open_from(), n = e.cursor - from;
    if (!n || e.target == NameTarget::ProjectFind) return; // FIND: the keys find names themselves (shell/project_find.h)
    auto add = [&](const std::string& w) { if (std::find(choices.begin(), choices.end(), w) == choices.end()) choices.push_back(w); };
    std::string now, keys, fixed;
    for (unsigned k = from; k < e.cursor; ++k) {
        now += NameEntry::upper(e.text[k]);
        keys += char((e.by[k] & NameEntry::by_pad) - 1);
        fixed += e.by[k] & NameEntry::by_picked ? now.back() : char(0);
    }
    const unsigned pad = unsigned(keys.back());
    size_t words = 0;
    if (NameEntry::letter(*NameEntry::keys[pad])) {
        const bool end = e.cursor >= e.length || !NameEntry::letter(e.text[e.cursor]); // not in the middle of a word
        if (end) {
            for (const auto& w : book.find(keys, fixed, false, most_readings / 2)) add(w);
            for (const auto& w : book.find(keys, fixed, true, most_readings * 2)) if (choices.size() < most_readings / 2) add(w.substr(0, n));
        }
        words = choices.size();
        const std::string before = now.substr(0, n - 1);
        for (char c : WordBook::guess(before, pad)) add(before + c);
        add(before + NameEntry::pad_digit(pad));
        e.readings = uint8_t(choices.size());
        if (end && n > 1) {
            size_t longer = 0;
            for (const auto& w : book.find(keys, fixed, true, most_longer))
                if (e.length - n + w.size() <= e.limit && longer++ < most_longer) add(w);
        }
    } else {
        for (const char* c = NameEntry::keys[pad]; *c; ++c) add(std::string(1, *c));
        e.readings = uint8_t(choices.size());
    }
    e.choices = uint8_t(choices.size());
    if (first) show(e, choices[0]);
    else {
        const auto at = std::find(choices.begin(), choices.begin() + e.readings, now);
        e.reading = at == choices.begin() + e.readings ? uint8_t(0) : uint8_t(at - choices.begin());
    }
    e.word = e.reading < words; e.picked = e.reading != 0; // open again on another reading than the first: that one stays
    e.words = uint8_t(words);
}

void NameTyper::press(NameEntry& e, unsigned pad, uint32_t now) {
    e.held = int8_t(pad); e.held_at = now; e.held_typed = false; e.held_next = now + hold_ms;
    if (pad == NameEntry::digits_pad) { e.digits = !e.digits; e.held = e.tapping = -1; return; }
    if (pad == NameEntry::mode_pad) {
        e.held = -1;
        if (!e.pad_on(pad)) return;
        e.abc = abc = !e.abc; e.digits = false;
        reopen(e);
        return;
    }
    if (pad == NameEntry::delete_pad) { erase(e); return; }
    if (e.multitap() && (pad == NameEntry::before_pad || pad == NameEntry::next_pad)) {
        const bool ends = pad == NameEntry::next_pad && e.tapping >= 0 && now - e.tapped_at < multitap_ms;
        if (ends) e.tapping = -1; else move(e, pad == NameEntry::next_pad ? 1 : -1);
        return;
    }
    if (pad == NameEntry::before_pad || pad == NameEntry::next_pad) { next(e, pad == NameEntry::next_pad ? 1 : -1); return; }
    if (pad >= 16 || !*NameEntry::keys[pad]) return;
    if (e.digits) {
        if (!e.insert(NameEntry::pad_digit(pad))) return;
        e.last_pad = int8_t(pad); e.last_at = now;
        return;
    }
    if (e.multitap()) { press_abc(e, pad, now); return; }
    // What was picked for the word so far stays; a digit in it ends it.
    for (unsigned k = e.open_from(); k < e.cursor; ++k) {
        if (!NameEntry::letter(e.text[k])) for (unsigned b = e.open_from(); b <= k; ++b) e.by[b] = 0;
        else if (e.picked) e.by[k] |= NameEntry::by_picked;
    }
    const unsigned from = e.open_from();
    const char* key = NameEntry::keys[pad];
    const char c = NameEntry::letter(*key) ? WordBook::guess(std::string_view(e.text + from, e.cursor - from), pad)[0] : *key;
    if (!e.insert(e.cased(c, e.cursor))) return;
    e.by[e.cursor - 1] = uint8_t(pad + 1);
    e.held_typed = true; e.last_pad = int8_t(pad); e.last_at = now;
    read(e, true);
}

// ABC: a new character, or the one before the cursor changed to the key's next.
void NameTyper::press_abc(NameEntry& e, unsigned pad, uint32_t now) {
    const char* key = NameEntry::keys[pad];
    if (e.tapping == int(pad) && e.cursor && now - e.tapped_at < multitap_ms) {
        char& c = e.text[e.cursor - 1];
        const char* at = std::strchr(key, NameEntry::upper(c));
        c = e.cased(at && at[1] ? at[1] : *key, e.cursor - 1u);
    } else if (!e.insert(e.cased(*key, e.cursor))) return;
    choices.clear();
    e.tapping = int8_t(pad); e.tapped_at = now;
    e.held_typed = true; e.last_pad = int8_t(pad); e.last_at = now;
}

void NameTyper::reopen(NameEntry& e) {
    if (e.multitap()) { choices.clear(); e.shut(); } else read(e, false);
}

void NameTyper::tick(NameEntry& e, uint32_t now) {
    if (e.tapping >= 0 && now - e.tapped_at >= multitap_ms) e.tapping = -1;
    if (!e.open() || e.held < 0 || int32_t(now - e.held_next) < 0) return;
    const unsigned pad = unsigned(e.held);
    if (pad == NameEntry::delete_pad) {
        const bool words = now - e.held_at >= word_ms;
        if (words) erase_word(e); else erase(e);
        e.held_next = now + (words ? word_repeat_ms : repeat_ms);
        return;
    }
    e.held = -1;
    if (!e.held_typed) return;
    e.erase();
    e.insert(NameEntry::pad_digit(pad));
    e.last_pad = int8_t(pad); e.last_at = now;
    reopen(e);
}

void NameTyper::next(NameEntry& e, int way) {
    if (e.readings < 2 || choices.size() < e.readings) return;
    const int at = e.reading < e.readings ? e.reading : 0;
    choose(e, unsigned((at + way + e.readings) % e.readings));
}

void NameTyper::choose(NameEntry& e, unsigned choice) {
    if (choice >= choices.size() || !e.choices) return;
    const uint8_t readings = e.readings, words = e.words;
    show(e, choices[choice]); // a longer word closes the list as it changes the length: kept, so K1 goes on through it
    e.readings = readings; e.words = words; e.choices = uint8_t(choices.size());
    e.reading = uint8_t(choice); e.word = choice < words || choice >= readings; e.picked = true;
}

void NameTyper::erase(NameEntry& e) { e.erase(); reopen(e); }
void NameTyper::erase_word(NameEntry& e) {
    while (e.cursor && e.text[e.cursor - 1] == ' ') e.erase();
    while (e.cursor && e.text[e.cursor - 1] != ' ') e.erase();
    reopen(e);
}

void NameTyper::next_case(NameEntry& e) {
    if (e.caps_only) return;
    e.letter_case = LetterCase((unsigned(e.letter_case) + 1) % 3);
    const unsigned from = !e.multitap() ? e.open_from() : e.tapping >= 0 && e.cursor ? e.cursor - 1u : e.cursor;
    for (unsigned k = from; k < e.cursor; ++k) e.text[k] = e.cased(NameEntry::upper(e.text[k]), k);
}

} // namespace melodee
