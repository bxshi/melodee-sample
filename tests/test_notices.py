# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
"""Every notice in Melodee's code is a glyph and one to three words (N9-A, shell/notice.h).

Reads each notice(...) and undo_notice(...) call in src/melodee: the first argument must name a glyph (ui::Icon), and
every text the second can make must have three words at most. The text is worked out from the expression: string
literals as written, std::to_string(...) a number, anything else (a name, a label, notice_name(...)) one word. Both
branches of a ?: count, except the branch a stock_*() or asks_before_undoable() condition gives the stock profile; a
third argument is the stock app's words and is not read. Runs on the host: python3 tests/test_notices.py.
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MAX_WORDS = 3
OPAQUE = "X"  # one word standing for what the code fills in


def calls(text):
    """(line, name, [arguments]) for each notice( / undo_notice( call, comments and definitions left out."""
    for m in re.finditer(r"\b(undo_notice|notice)\s*\(", text):
        start = text.rfind("\n", 0, m.start()) + 1
        before = text[start:m.start()]
        if "//" in before or re.search(r"\bvoid\s+(Context::)?$", before.strip() + " ") or re.search(r"\bvoid\b", before):
            continue
        if re.search(r"(draw_notice|track_off_notice|put_notice|job_notice)\s*$", before):
            continue
        args, depth, i, cur, quote = [], 1, m.end(), "", None
        while i < len(text) and depth:
            ch = text[i]
            if quote:
                cur += ch
                if ch == "\\":
                    cur += text[i + 1]
                    i += 1
                elif ch == quote:
                    quote = None
            elif ch in "\"'":
                quote = ch
                cur += ch
            elif ch in "([{":
                depth += 1
                cur += ch
            elif ch in ")]}":
                depth -= 1
                if depth:
                    cur += ch
            elif ch == "," and depth == 1:
                args.append(cur.strip())
                cur = ""
            else:
                cur += ch
            i += 1
        args.append(cur.strip())
        yield text.count("\n", 0, m.start()) + 1, m.group(1), args


TOKEN = re.compile(r'"(?:[^"\\]|\\.)*"|\'(?:[^\'\\]|\\.)*\'|::|[A-Za-z_][A-Za-z_0-9]*|\d+(?:\.\d+)?[a-zA-Z]*|[()\[\]{}?:+,]|==|!=|<=|>=|&&|\|\||->|\S')


def tokens(expr):
    return TOKEN.findall(expr)


def unescape(literal):
    body = literal[1:-1]
    return bytes(body, "utf-8").decode("unicode_escape").encode("latin-1").decode("utf-8")


def split_top(toks, sep):
    parts, depth, cur = [], 0, []
    for t in toks:
        if t in "([{":
            depth += 1
        elif t in ")]}":
            depth -= 1
        if t == sep and depth == 0:
            parts.append(cur)
            cur = []
        else:
            cur.append(t)
    parts.append(cur)
    return parts


def ternary(toks):
    """(condition, yes, no) for a top-level ?:, else None."""
    depth = 0
    for i, t in enumerate(toks):
        if t in "([{":
            depth += 1
        elif t in ")]}":
            depth -= 1
        elif t == "?" and depth == 0:
            level, d = 0, 0
            for j in range(i + 1, len(toks)):
                u = toks[j]
                if u in "([{":
                    d += 1
                elif u in ")]}":
                    d -= 1
                elif d == 0 and u == "?":
                    level += 1
                elif d == 0 and u == ":":
                    if level == 0:
                        return toks[:i], toks[i + 1:j], toks[j + 1:]
                    level -= 1
            return None
    return None


STOCK = re.compile(r"\bstock_\w+|\basks_before_undoable\b")


def texts(toks):
    """Every text the expression can give (at most 64)."""
    while toks and toks[0] == "(" and toks[-1] == ")" and balanced(toks[1:-1]):
        toks = toks[1:-1]
    if not toks:
        return [""]
    t = ternary(toks)
    if t:
        cond, yes, no = t
        out = texts(no)
        if not STOCK.search(" ".join(cond)):
            out = texts(yes) + out
        return out[:64]
    parts = split_top(toks, "+")
    if len(parts) > 1:
        out = [""]
        for part in parts:
            out = [a + b for a in out for b in texts(part)][:64]
        return out
    return [atom(toks)]


def is_glyph(toks):
    """A ui::Icon, or one a name holds (note->glyph, why.glyph); of a ?:, both branches."""
    while toks and toks[0] == "(" and toks[-1] == ")" and balanced(toks[1:-1]):
        toks = toks[1:-1]
    t = ternary(toks)
    if t:
        return is_glyph(t[1]) and is_glyph(t[2])
    return re.fullmatch(r"(?:ui::)?Icon::\w+|(?:\w+(?:\.|->))*\w*glyph\w*(?:\(.*\))?", "".join(toks)) is not None


def balanced(toks):
    depth = 0
    for t in toks:
        if t in "([{":
            depth += 1
        elif t in ")]}":
            depth -= 1
            if depth < 0:
                return False
    return depth == 0


def atom(toks):
    if all(t.startswith('"') for t in toks):  # adjacent literals
        return "".join(unescape(t) for t in toks)
    joined = "".join(toks)
    m = re.fullmatch(r'(?:std::)?string\((".*")\)', joined)
    if m:
        return "".join(unescape(t) for t in tokens(m.group(1)))
    if joined.startswith("std::to_string(") or re.fullmatch(r"\d+", joined):
        return "9"
    return OPAQUE


def words(text):
    count, counted = 0, False
    i = 0
    while i < len(text):
        ch = text[i]
        if ch == " ":
            counted = False
        elif not counted and (ch.isalnum()):
            count += 1
            counted = True
        i += 1
    return count


def problems():
    out = []
    for path in sorted((ROOT / "src/melodee").rglob("*")):
        if path.suffix not in (".cpp", ".h"):
            continue
        text = path.read_text()
        for line, name, args in calls(text):
            where = f"{path.relative_to(ROOT)}:{line}"
            if len(args) < 2 or not is_glyph(tokens(args[0])):
                out.append(f"{where}: {name} without a glyph first: {' '.join(args)[:90]}")
                continue
            if name == "undo_notice" and len(args) > 2 and "NoticeUndo" in args[2]:
                pass  # the undo kind, not stock words
            for said in texts(tokens(args[1])):
                if words(said) > MAX_WORDS:
                    out.append(f"{where}: {words(said)} words: {said!r}")
    return out


class NoticeTests(unittest.TestCase):
    def test_words(self):
        self.assertEqual(words("A01 · 2 notes"), 3)
        self.assertEqual(words("X · pad reset"), 3)
        self.assertEqual(words("A06-A16 down one"), 3)
        self.assertEqual(texts(tokens('n == 1 ? "1 bar" : std::to_string(n) + " bars"')), ["1 bar", "9 bars"])
        self.assertEqual(texts(tokens('stock_sequencer() ? "Erase Events now please" : "Erased"')), ["Erased"])
        self.assertEqual(texts(tokens('notice_name(file.name) + " opening"')), ["X opening"])

    def test_glyphs(self):
        for glyph in ("ui::Icon::Ban", "Icon::Ban", "glyph", "why.glyph", "note->glyph", "done ? ui::Icon::Check : ui::Icon::Ban",
                      'words == "Song full" ? ui::Icon::Bars : words == "No marker ahead" ? ui::Icon::Flag : ui::Icon::Ban'):
            self.assertTrue(is_glyph(tokens(glyph)), glyph)
        for other in ('"Song full"', "words", "why.words", 'done ? ui::Icon::Check : "Song full"', "done ? words : ui::Icon::Ban"):
            self.assertFalse(is_glyph(tokens(other)), other)

    def test_every_notice_is_a_glyph_and_three_words(self):
        found = problems()
        self.assertEqual(found, [], "\n" + "\n".join(found))


if __name__ == "__main__":
    unittest.main()
