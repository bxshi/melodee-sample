#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""Writes src/melodee/shell/t9_data.h from tools/t9_words.txt: the words the Name sheet's keypad finds, and for each two
letters and key the order its letters are guessed in. The guessing also counts a plain word list where one is given
(macOS's /usr/share/dict/words): only the orders are kept. Usage: gen_t9.py [word list]"""
import collections
import itertools
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
KEYS = ["ABC", "DEF", "GHI", "JKL", "MNO", "PQRS", "TUV", "WXYZ"]
PLACES = "^ABCDEFGHIJKLMNOPQRSTUVWXYZ"  # ^: before the word
OWN_WEIGHT = 40  # a word of our list counts as this many of the plain list's


def own_words():
    words = {}
    for line in (ROOT / "tools/t9_words.txt").read_text().splitlines():
        if not line.startswith("#"):
            words.update(dict.fromkeys(line.split()))
    return list(words)


def counts(words, plain):
    seen = collections.defaultdict(collections.Counter)
    for word, weight in [*((w, OWN_WEIGHT) for w in words), *((w, 1) for w in plain)]:
        text = "^^" + word
        for n in range(2, len(text)):
            for back in range(3):
                seen[text[n - back:n]][text[n]] += weight
    return seen


def order(seen, before, key):
    return "".join(sorted(key, key=lambda c: (-seen[before][c], -seen[before[1:]][c], -seen[""][c], c)))


def table(words, plain):
    seen = counts(words, plain)
    out = []
    for before in map("".join, itertools.product(PLACES, PLACES)):
        for key in KEYS:
            at = list(map("".join, itertools.permutations(key))).index(order(seen, before, key))
            out.append(chr(ord("A") + at))
    return "".join(out)


def main():
    words = own_words()
    plain = []
    if len(sys.argv) > 1:
        plain = [w.strip().upper() for w in open(sys.argv[1])]
        plain = [w for w in plain if w.isascii() and w.isalpha() and 1 < len(w) < 10]
    data = table(words, plain)
    lines = ["// SPDX-License-Identifier: AGPL-3.0-only", "// Copyright (C) 2026 Kerem Kilic (Ellic Studio)",
             "// Written by tools/gen_t9.py from tools/t9_words.txt: not by hand.", "#pragma once", "", "namespace melodee::t9_data {", "",
             "// The words, the usual ones first.", "inline constexpr const char* words ="]
    row = ""
    for w in words:
        if len(row) + len(w) > 110:
            lines.append(f'    "{row}"')
            row = ""
        row += w + " "
    lines.append(f'    "{row}";')
    lines += ["", "// For the two letters before (27 x 27, 0 for none) and the key (2 to 9): which order of its letters, 'A' the first in",
              "// the dictionary's order of orders (std::next_permutation).", "inline constexpr const char* orders ="]
    lines += [f'    "{data[n:n + 110]}"' for n in range(0, len(data), 110)]
    lines[-1] += ";"
    lines += ["", "} // namespace melodee::t9_data", ""]
    (ROOT / "src/melodee/shell/t9_data.h").write_text("\n".join(lines))
    print(len(words), "words,", len(data), "orders")


if __name__ == "__main__":
    main()
