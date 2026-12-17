// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/shell/name_entry.h"
#include <array>
#include <string>
#include <string_view>
#include <vector>

// Typing on the Name sheet's keypad: one tap a letter, never a wait. The taps of a word are read as the words that have
// those letters on those keys (tools/t9_words.txt, the names in use, the words picked before); where none has, each
// letter is guessed from the two before it (LetterWise: MacKenzie et al., UIST 2001). Another reading is one tap away
// (pads 1 and 3), so any name can be typed, in the list or not.
// With T9 off (pad 8: ABC) no tap is read as a word: a key tapped again within multitap_ms changes its character to the
// key's next one. Pad 3 ends that at once; otherwise pads 1 and 3 move the cursor.
namespace melodee {

class WordBook {
public:
    WordBook();                                  // the built-in words
    void use(std::string_view name);             // the words of a name in use: before the built-in ones
    void learn(std::string_view name);           // the words of a name just kept: the first from now on
    // The words on `keys` (a pad a letter), the likeliest first; with `longer`, those that only start with them.
    // `fixed`: a letter each place must have, 0 for any.
    std::vector<std::string> find(std::string_view keys, std::string_view fixed, bool longer, size_t most) const;
    // A key's letters, the likeliest after `before` first.
    static std::string guess(std::string_view before, unsigned pad);
    static std::string keys_of(std::string_view word); // "" when a letter has no key
private:
    struct Word { std::string text, keys; uint32_t weight; };
    void add(std::string_view name, uint32_t weight);
    std::vector<Word> words;
    uint32_t learned = 0;
};

// The words kept (Settings::name_words, the last one last) with a name's after them, the oldest dropped past `room`.
std::string kept_words(const std::string& kept, std::string_view name, size_t room);

// What the pads do to a NameEntry. The readings are kept here: the sheet's state is plain bytes and has their number.
class NameTyper {
public:
    static constexpr uint32_t hold_ms = 500, repeat_ms = 110, word_ms = 1500, word_repeat_ms = 320, multitap_ms = 800;
    static constexpr size_t most_readings = 12, most_longer = 8;
    WordBook book;
    bool abc = false, abc_kept = false; // the mode used last, for the next name; as Settings::name_abc had it
    std::vector<std::string> choices; // the open word's readings, then longer words that start like it (K1)

    void press(NameEntry& e, unsigned pad, uint32_t now);
    void release(NameEntry& e, unsigned pad) { if (e.held == int(pad)) e.held = -1; }
    void tick(NameEntry& e, uint32_t now);       // a key held types its digit; Delete held goes on, then by words
    void next(NameEntry& e, int way);            // the next reading, or the one before
    void choose(NameEntry& e, unsigned choice);  // K1
    void erase(NameEntry& e);                    // the character before the cursor; the word it was in is open again
    void erase_word(NameEntry& e);
    void move(NameEntry& e, int way) { e.move(way); reopen(e); }
    void next_case(NameEntry& e);                // B2, the open word with it
private:
    void read(NameEntry& e, bool first);         // the open word's readings; `first`: show the first one
    void show(NameEntry& e, const std::string& word);
    void reopen(NameEntry& e);
    void press_abc(NameEntry& e, unsigned pad, uint32_t now);
};

} // namespace melodee
