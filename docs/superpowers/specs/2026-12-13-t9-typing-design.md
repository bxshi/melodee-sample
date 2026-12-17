# T9 typing on the Name sheet

Kerem, 2026-12-13: replace the typing pads with a phone keypad, in depth, with
no wait between two letters of one key and no setting to switch it on or off.

## Layout (pads)

| | | | |
|---|---|---|---|
| 13: 1 `-_.&'()` | 14: 2 ABC | 15: 3 DEF | 16: Delete |
| 9: 4 GHI | 10: 5 JKL | 11: 6 MNO | 12: 123 |
| 5: 7 PQRS | 6: 8 TUV | 7: 9 WXYZ | 8: T9 |
| 1: reading before | 2: 0, space | 3: next reading | 4: none |

## Rules

- With T9 on, one tap is one character, with no timeout.
- Kerem, 2026-12-17: as on phones before smartphones, T9 must not get in the
  way of typing by hand. Pad 8 switches T9 off: repeated taps go through a
  key's letters, with 0.8 s or pad 3 between two on one key.
- The open word is read as a whole: words kept and in use, then the built-in
  list. Where none fits, the last letter is guessed from the two before it
  and pad 3 walks its key, the digit last. So every name can be typed.
- A reading picked by hand stays while the word goes on.
- A key held 0.5 s gives its digit. Delete held repeats, then goes by words.
- Delete back to a word opens it again.
- B2: Abc, ABC, abc. Markers and other capital-only names stay capitals.
- K1: the readings, then longer words; with no word open the ready names, with
  the next number (Kick 2: Kick 3).
- FIND matches key classes against the names themselves, so it needs no word
  list. They match at word starts; inside a
  word from three keys on, and only when no word starts with them.
- The words of a saved name go in the settings file (`name_words=`), the
  oldest dropped past 511 bytes. No new file on the card.

## Approaches compared

Taps for 52 usual names, counted by script: multi-tap 503 and 20 waits; the
two-letter pads before this 329; a guess for each letter about 320; whole
words 230. Whole words first, with the guess where none fits, was picked.

## Left out

Next-word prediction, correction of neighbour keys, and letters reordered on
the keys.
