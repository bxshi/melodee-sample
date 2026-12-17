// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

// The Name sheet's text and how the controls change it, as plain data and
// functions (the shell routes the controls here; the page draws it).
// The pads are a phone's keypad, 1 2 3 along the top (pads 13-15), 0 under
// the 8 (pad 2); 1 has the signs, 0 the space. One tap is one character:
// shell/t9.h reads the taps as words. Pads 1 and 3 the reading before and
// the next one, pad 16 deletes, pad 12 switches to digits alone. Pad 8
// switches T9 off: ABC, where a key tapped again goes through its letters.
// Only characters a card takes in a file name are offered.
namespace melodee {

enum class NameTarget : uint8_t { None, ProjectSave, ProjectSaveAs, ProjectRename, Marker, Sound, Sample, Mixdown, Bank, Scene, Track, Kit,
                                  ProjectFolder,  // issue 168: the new folder SAVE AS makes, named after the project
                                  ProjectFind,    // issue 94: FIND in the project list (shell/project_find.h)
                                  Plugin,         // a name a plug-in's own page asks for (a search, a preset's name): answered to it
                                  SampleAs };     // issue 203: Save Sample, a kit pad with its settings as a new file

// A typed name as a folder's: no spaces at its ends, no dot at either (hidden, or the folder above). "" when nothing is left.
inline std::string folder_name(std::string text) {
    auto end = [](char c) { return c == ' ' || c == '.'; };
    while (!text.empty() && end(text.back())) text.pop_back();
    while (!text.empty() && end(text.front())) text.erase(text.begin());
    return text;
}

// B2: a capital at the start of each word, capitals, small letters.
enum class LetterCase : uint8_t { Title, Capitals, Small };

struct NameEntry {
    static constexpr unsigned capacity = 32;
    static constexpr uint32_t lit_ms = 600; // the key just tapped stays lit
    static constexpr const char* charset = " ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.()&'";
    // NameTarget::Plugin's: every printable ASCII character, so that a page's text (a search, a value) is never changed
    // by opening and confirming it (plugin/plugin_screen.h screen_name_most).
    static constexpr const char* plugin_charset =
        " ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.()&'/,:;!?\"#$%*+<=>@[\\]^`{|}~";
    static constexpr unsigned before_pad = 0, next_pad = 2, mode_pad = 7, digits_pad = 11, delete_pad = 15;
    static constexpr uint8_t by_pad = 0x1f, by_picked = 0x40; // in `by`
    // What each pad types, its digit last; "" for a pad that types nothing.
    static constexpr const char* keys[16] {"", " 0", "", "", "PQRS7", "TUV8", "WXYZ9", "", "GHI4", "JKL5", "MNO6", "", "-_.&'()1", "ABC2", "DEF3", ""};

    NameTarget target = NameTarget::None;
    char text[capacity] {};
    uint8_t length = 0, cursor = 0, limit = capacity - 1;
    bool caps_only = false;  // markers: capitals, as the boards draw them
    LetterCase letter_case = LetterCase::Title; // B2
    uint8_t by[capacity] {}; // the key each character was typed with, a pad + 1, and by_picked once its letter was picked; 0: not by a key
    // The word at the cursor (shell/t9.h NameTyper): how many readings it has, the first `words` of them words, then with
    // K1's longer words; the one shown, `word` when it is one, `picked` when pad 1 or 3 or K1 chose it.
    uint8_t readings = 0, words = 0, choices = 0, reading = 0;
    bool word = false, picked = false;
    int8_t held = -1;        // the pad held, for its digit; Delete goes on
    bool held_typed = false;
    uint32_t held_at = 0, held_next = 0;
    bool digits = false;     // pad 12: the digits alone
    bool abc = false;        // pad 8: T9 off, a key tapped again changes its character to the key's next one
    int8_t tapping = -1;     // ABC: the pad whose next tap changes the character before the cursor
    uint32_t tapped_at = 0;
    int8_t last_pad = -1;    // the pad just tapped
    uint32_t last_at = 0;
    uint8_t suggestion = 0;  // K1's place in the ready names
    char next_number[capacity] {}; // that name with its number one up, or a 2 (K1 after it)
    char first_suggestion[capacity] {}; // the ready name made for this target (a free project name, a sound's)
    // The typing strip a device's wheel walks (Ableton Move's): the characters, then SPACE, DEL and OK, where it starts.
    static constexpr unsigned strip_chars = unsigned(std::char_traits<char>::length(charset)) - 1; // the set but its space
    static constexpr unsigned strip_count = strip_chars + 3;
    enum class StripKey : uint8_t { Char, Space, Del, Ok };
    uint8_t strip = uint8_t(strip_count - 1);
    // stock_projects, saving a project: the sheet has a place (K3), the internal drive's projects or the card's, as the
    // stock app's Save sheet has (set after start()).
    bool place = false, internal = false;
    char title[capacity] {}; // NameTarget::Plugin: what its page asks for, as it says it (set after start())

    // Issue 168: where SAVE AS puts the project (K3): a place in SaveFolders, the one past its last a new folder. Only
    // numbers here: the interface's state is copied as bytes (Shell::usage_mark).
    uint16_t folders = 0; // how many there are; 0: the sheet saves nothing that has a folder
    uint16_t folder = 0;
    bool picks_folder() const { return folders > 0; }
    unsigned folder_count() const { return unsigned(folders) + 1; }
    bool new_folder() const { return picks_folder() && folder >= folders; }

    bool open() const { return target != NameTarget::None; }

    void start(NameTarget t, const char* initial, unsigned max_length, bool capitals) {
        *this = NameEntry {};
        target = t; limit = uint8_t(std::min<unsigned>(max_length, capacity - 1)); caps_only = capitals;
        set(initial);
        std::memcpy(first_suggestion, text, sizeof(text)); // text is always zero-terminated within capacity
        std::string name(text, length), number;
        while (!name.empty() && name.back() >= '0' && name.back() <= '9' && number.size() < 4) { number.insert(number.begin(), name.back()); name.pop_back(); }
        if (name.empty()) return; // a number alone, or nothing
        std::string up = std::to_string(number.empty() ? 2 : std::stoi(number) + 1);
        while (up.size() < number.size()) up.insert(up.begin(), '0'); // TAKE 09: TAKE 10
        name += (number.empty() ? " " : "") + up;
        if (name.size() <= limit) std::memcpy(next_number, name.c_str(), name.size());
    }
    void set(const char* value) {
        std::memset(text, 0, sizeof(text));
        length = 0;
        for (const char* c = value; *c && length < limit; ++c) if (allows(*c)) text[length++] = caps_only ? upper(*c) : *c;
        std::memset(by, 0, sizeof(by));
        cursor = length; last_pad = -1; shut();
    }
    void shut() { readings = words = choices = reading = 0; word = picked = false; tapping = -1; } // the word at the cursor, changed another way
    static bool allowed(char c) { return c && std::strchr(charset, c) != nullptr; }
    const char* chars() const { return target == NameTarget::Plugin ? plugin_charset : charset; } // what this name may hold
    unsigned chars_size() const { return unsigned(std::strlen(chars())); }
    bool allows(char c) const { return c && std::strchr(chars(), c) != nullptr; }
    static char upper(char c) { return c >= 'a' && c <= 'z' ? char(c - 32) : c; }
    static char lower_of(char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; }

    static bool letter(char c) { c = upper(c); return c >= 'A' && c <= 'Z'; }
    // A letter (a capital) in the case in force, as it would stand at `at`.
    char cased(char c, unsigned at) const {
        return cased_after(c, at ? text[at - 1] : ' ');
    }
    char cased_after(char c, char before) const {
        if (caps_only || letter_case == LetterCase::Capitals) return c;
        const bool first = !letter(before) && !(before >= '0' && before <= '9') && before != '\'';
        return letter_case == LetterCase::Title && first ? c : lower_of(c);
    }

    bool insert(char c) {
        if (length >= limit || !allows(c)) return false;
        std::memmove(text + cursor + 1, text + cursor, length - cursor);
        std::memmove(by + cursor + 1, by + cursor, length - cursor);
        by[cursor] = 0; shut();
        text[cursor++] = c; ++length;
        return true;
    }
    void erase() { // the character before the cursor
        if (!cursor) return;
        std::memmove(text + cursor - 1, text + cursor, length - cursor);
        std::memmove(by + cursor - 1, by + cursor, length - cursor);
        --cursor; --length; text[length] = 0; by[length] = 0;
        last_pad = -1; shut();
    }
    void clear() { std::memset(text, 0, sizeof(text)); std::memset(by, 0, sizeof(by)); length = cursor = 0; last_pad = -1; shut(); }
    void move(int way) { cursor = uint8_t(std::clamp(int(cursor) + way, 0, int(length))); last_pad = -1; shut(); }

    static char pad_digit(unsigned pad) { return pad < 16 && *keys[pad] ? keys[pad][std::strlen(keys[pad]) - 1] : char(0); }
    static unsigned pad_of(char c) { // the key a character is on; 16: none
        for (unsigned pad = 0; pad < 16; ++pad) if (*keys[pad] && std::strchr(keys[pad], upper(c))) return pad;
        return 16;
    }
    static bool pad_used(unsigned pad) { return pad < 16 && (*keys[pad] || pad == before_pad || pad == next_pad || pad == mode_pad || pad == digits_pad || pad == delete_pad); }
    bool multitap() const { return abc && target != NameTarget::ProjectFind; } // FIND matches by key: one tap a letter
    bool pad_on(unsigned pad) const { return pad_used(pad) && (pad != mode_pad || target != NameTarget::ProjectFind); }
    // Where the open word starts: the letters typed by keys up to the cursor, or a sign or space alone. The cursor: none.
    unsigned open_from() const {
        unsigned from = cursor;
        auto letters = [&](unsigned at) { const unsigned pad = (by[at] & by_pad) - 1u; return pad < 16 && letter(*keys[pad]); };
        while (from && letters(from - 1)) --from;
        return from == cursor && cursor && by[cursor - 1] ? cursor - 1u : from;
    }

    // K2 or Shift + wheel: the character under the cursor (before it at the end) through the whole set.
    unsigned char_at() const {
        unsigned at = cursor < length ? cursor : (cursor ? cursor - 1u : 0u);
        if (!length) return 0;
        const char* p = std::strchr(chars(), text[at]);
        return p ? unsigned(p - chars()) : 0;
    }
    static unsigned charset_size() { return unsigned(std::strlen(charset)); }
    void set_char(unsigned index) {
        char c = chars()[index % chars_size()];
        if (caps_only) c = upper(c);
        if (!length) { insert(c); return; }
        unsigned at = cursor < length ? cursor : cursor - 1u;
        text[at] = c; by[at] = 0;
        last_pad = -1; shut();
    }
    StripKey strip_key() const {
        return strip < strip_chars ? StripKey::Char : strip == strip_chars ? StripKey::Space : strip == strip_chars + 1 ? StripKey::Del : StripKey::Ok;
    }
    char strip_char() const { return strip < strip_chars ? charset[strip + 1] : ' '; }
    void strip_turn(int way) { strip = uint8_t(((int(strip) + way) % int(strip_count) + int(strip_count)) % int(strip_count)); }
    // The strip's push: its character typed (a capital with `capital`), a space, a backspace; true on OK.
    bool strip_push(bool capital) {
        switch (strip_key()) {
        case StripKey::Char: { const char c = strip_char(); insert(caps_only || capital ? upper(c) : c); last_pad = -1; return false; }
        case StripKey::Space: insert(' '); last_pad = -1; return false;
        case StripKey::Del: erase(); return false;
        case StripKey::Ok: break;
        }
        return true;
    }
    void step_char(int way) {
        unsigned n = chars_size();
        set_char((char_at() + n + unsigned(way % int(n) + int(n))) % n);
    }
    // The stock app's Save Sample (app_profile stock_record): the cursor is on a character, or on the free place after
    // the name (cursor == length). The wheel turns the character under it (on the free place a new one, from "A");
    // Push and Plus go on to the next place, the free one last; Erase blanks the character and goes back one.
    void stock_turn(int way) {
        if (cursor >= length) {
            if (!insert(charset[1])) return;
            --cursor;
            if (way > 0) --way; else if (way < 0) ++way;
            if (!way) return;
        }
        step_char(way);
    }
    void stock_next() { if (cursor < length) ++cursor; last_pad = -1; }
    void stock_erase() {
        if (cursor < length) { text[cursor] = ' '; by[cursor] = 0; }
        if (cursor) --cursor;
        last_pad = -1;
    }
};

// Issue 168: the folders SAVE AS offers on K3: the projects' folder itself (""), then each folder in it.
struct SaveFolders {
    std::vector<std::string> names;
    void offer(NameEntry& e, std::vector<std::string> all, const std::string& now) {
        names = std::move(all);
        names.insert(names.begin(), std::string());
        if (names.size() > 9999) names.resize(9999);
        e.folders = uint16_t(names.size());
        const auto at = std::find(names.begin(), names.end(), now);
        e.folder = at == names.end() ? uint16_t(0) : uint16_t(at - names.begin());
    }
    std::string picked(const NameEntry& e) const { return e.folder < names.size() ? names[e.folder] : std::string(); }
};

} // namespace melodee
