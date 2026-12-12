# Key and Card Marks Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The marks on B1-B3 and on the knob cards follow eight rules on every page, so a key says what it does before a press.

**Architecture:** The decisions (which key has a Shift job, SEQ's labels and dots, what breaks a rule) are plain C++ in `shell/`, tested on the Mac. `soft_keys` and `knob_strip` draw the marks. Each page builds its normal and its Shift row and hands both to `key_rows()`, which picks the row and sets the Shift arrows.

**Tech Stack:** C++17, JUCE drawing, host tests in `tests/melodee.cpp`, the preview tool in `src/melodee/tools.cpp`.

**Spec:** `docs/superpowers/specs/2026-12-12-key-and-card-marks-design.md`

## Global Constraints

- Work in this checkout on `main`. No worktree, no push, no GitHub writes, no SSH to the MPC. Docker only in Task 8.
- Commit subject line only: no body, no trailers, no attribution. Stage files by name, never `git add -A` or `-u`. Other sessions share the checkout: leave their changes alone.
- New source files start with the SPDX line and `// Copyright (C) 2026 Kerem Kilic (Ellic Studio)`.
- No text under 11 px, no label cut. No change to what a key or knob does, except the new Menu row in Task 3.
- Keys 106.7 px wide, row 22 px, cards 52 px: unchanged.
- **Purist's screens stay the same.** Its row reads labels, dots, toggles, lit and tints. Where this plan changes one of those on a page Purist shows, the change is made only when `own_marks()` (Task 1) is true.
- Code comments and user text in plain words, as their neighbours. User text says clip and scene, never pattern or sequence.

Host tests, from the repository's top folder:

```bash
python3 build/key-marks/host.py $PWD build/key-marks/host
```

Passing output ends with `melodee ok`. The pages, `ui/*.cpp` and `tools.cpp` are not in the host tests: check that each changed one compiles with `c++ -fsyntax-only` and the JUCE flags in memory `mac-juce-host-render.md` (files that include Linux drivers are compiled in Task 8).

## Review Focus

- Shift held while a sheet is open over a page with Shift jobs: the sheet's keys show no arrow and stay as they are (Task 4; the audit in Task 7 draws them).
- TUNE with no pitch found: its Shift label is the same word as the page's, and it still needs its arrow (Task 1 test).
- The Brick's L1 / R1 on Clips with Scenes off, where B2 and B3 now have dots: they still move to the next page, and do not cycle ROLL (Task 2 test).
- TRIG left on in Roll, then Clips opened: B2 says TRIG, with no dot marked as in view (Task 3 test).
- A long Shift label with glyph, LED and arrow on one key: the glyph goes, the label stays whole (Task 1 drawing, Task 7 audit).

---

### Task 1: The rows' shared code and drawing

**Files:**
- Create: `src/melodee/shell/key_marks.h`
- Modify: `src/melodee/ui/chrome.h`, `src/melodee/ui/chrome.cpp` (`soft_keys`), `src/melodee/ui/paint.h` (`ControlsSeen`), `src/melodee/ui/app_look.h`, `src/melodee/pages/common.h`, `src/melodee/pages/common.cpp`
- Test: `tests/melodee.cpp`

**Interfaces:**
- Produces, in `shell/key_marks.h` (no JUCE), namespace `melodee`:
  - `constexpr uint8_t no_dot = 0xff;` a key none of whose pages is in view
  - `uint8_t shift_jobs(const std::array<std::string, 3>& now, const std::array<std::string, 3>& shift, uint8_t same_name = 0);` a bit per key: the Shift label is not empty and it differs from the normal one or its `same_name` bit is set
- Produces, in `ui::SoftKeys`: `uint8_t bright = 0;` (bright label, no bar), `uint8_t same_name = 0;` (in a Shift row: a job under the page's own word), `uint8_t shift = 0;` (keys with the arrow), `bool shift_held = false;` (arrow filled, in `accent`)
- Produces, in `ui::ControlsSeen`: `uint8_t shift = 0; std::array<float, 3> group {};` (each key's drawn width)
- Produces, in `pages/common.h`: `ui::SoftKeys key_rows(const Snapshot& s, ui::SoftKeys now, ui::SoftKeys shift);` A page without a Shift row in this state does not call it.
- Produces, in `ui/app_look.h`: `inline bool own_marks() { return !app_look().soft_keys; }`

- [ ] **Step 1: Write the failing test** `key_marks()` in `tests/melodee.cpp`, called beside `controls_audit()`:

```cpp
void key_marks() {
    using Row = std::array<std::string, 3>;
    CHECK(shift_jobs(Row {"SCENES", "ROLL", "MOTION"}, Row {"SCENES", "ROLL", "DRAW"}) == 4); // Motion: B3 alone
    CHECK(shift_jobs(Row {"SCENES", "ROLL", "MOTION"}, Row {"", "CAPTURE", "ALL"}) == 6);     // an empty label: no job
    CHECK(shift_jobs(Row {"", "", ""}, Row {"", "", "DEEP FREEZE"}) == 4);
    CHECK(shift_jobs(Row {"TUNE", "AMP ENV", "FX"}, Row {"TUNE", "", ""}) == 0);
    CHECK(shift_jobs(Row {"TUNE", "AMP ENV", "FX"}, Row {"TUNE", "", ""}, 1) == 1);           // no pitch found: still a job
    CHECK(shift_jobs(Row {"A", "B", "C"}, Row {"", "", ""}, 7) == 0);
    std::puts("key marks ok");
}
```

- [ ] **Step 2: Run the host tests.** Expected: compile error, `shift_jobs` not declared.
- [ ] **Step 3: Add `shell/key_marks.h`** and run again. Expected: `key marks ok`, `melodee ok`.
- [ ] **Step 4: Add the fields and `key_rows()`.** `key_rows` computes `shift_jobs` from the two rows' labels and `shift.same_name`, returns `s.ui.shift ? shift : now`, and sets `shift` and `shift_held` on it.
- [ ] **Step 5: Draw them in `soft_keys`:**
  - label colour `text` for the active key, a lit key or a `bright` one; the bar as today, never from `bright`;
  - order: glyph, label, `after` glyph, LED, then `shift_mark()` (7 x 8, from `ui/knobs.h`) 4 px after; `colour::mid` hollow, or `accent` filled while `shift_held`; the whole group centred;
  - a group wider than `column - 4` is laid out again without its glyph; the width drawn goes to `seen->group`;
  - dots: 3 x 3, 3 px apart; the one at `dot_at` is 7 x 3; `no_dot` draws 3 px dots only. The wide dot is `accent` on a bright key, `mid` otherwise.
- [ ] **Step 6: Make today's callers right for `dot_at`.** Set `no_dot` where the key's page is not in view: `stage_keys` and `sampler_keys` (other groups; `sound_keys` off Stage: all), `mix_keys` (no FX page in view), `mixer_page.cpp` (B1 and B2 when their block is not in hand), `draw_repeat_keys` (rate not in use).
- [ ] **Step 7: Render on the Mac** with a small harness in `build/key-marks/` (git-ignored; flags in memory `mac-juce-host-render.md`): rows `SCENE FOLLOW VARY` held and not held, `BACKSPACE` with glyph and arrow, `DEEP FREEZE`, `→ INTERNAL`, dots 2 / 2 / 3 with one in view. Look at the PNG beside `build/key-marks/png/Main.png`. Expected: same marks, no label cut.
- [ ] **Step 8: Run the host tests, commit** `feat(ui): soft keys draw a Shift arrow, a wide dot for the page in view`.

### Task 2: The Brick's L1 / R1 keys

**Files:**
- Modify: `src/melodee/console/console.h` (`SoftRow::cycle_key`)
- Test: `tests/melodee.cpp`

**Interfaces:** `int SoftRow::cycle_key() const` keeps its signature.

- [ ] **Step 1: Write the failing test** (include `melodee/console/console.h`; if it does not build in the host tests, move `SoftRow` to `src/melodee/console/soft_row.h` and include that from both):

```cpp
console::SoftRow row;
row.active = 0; row.dots = {0, 2, 3};
CHECK(row.cycle_key() == -1);             // Clips, Scenes off: its own key has no cycle, ROLL's is not taken
row.dots = {0, 2, 0}; CHECK(row.cycle_key() == -1);
row.active = 1; CHECK(row.cycle_key() == 1);
row.active = -1; CHECK(row.cycle_key() == 1); // Step Edit: the one key with dots
row.dots = {2, 2, 3}; CHECK(row.cycle_key() == -1);
```

- [ ] **Step 2: Run.** Expected: the second CHECK fails.
- [ ] **Step 3: Change `cycle_key()`:** with an active key, that key if it has more than one dot, else -1; the search only when `active < 0`.
- [ ] **Step 4: Run, expect `melodee ok`, commit** `fix(console): L1 and R1 cycle the page's own key only`.

### Task 3: SEQ's row and TRIG

**Files:**
- Modify: `src/melodee/shell/key_marks.h`, `src/melodee/pages/common.{h,cpp}`, `scenes_page.cpp`, `patterns_page.cpp`, `roll_page.cpp`, `motion_page.cpp`, `mod_page.cpp`, `seq_sheet.cpp` (all in `src/melodee/pages`), `src/melodee/shell/menu.h`, `src/melodee/shell/menu.cpp`
- Test: `tests/melodee.cpp`

**Interfaces:**
- Produces: `struct SeqRow { std::array<const char*, 3> labels; std::array<uint8_t, 3> dots, dot_at; int active; };` and `SeqRow seq_row(const UiState& ui, const Pattern& pattern);` in `shell/key_marks.h`; `ui::SoftKeys seq_keys(const Snapshot& s);` in `pages/common.h`, accent `colour_of(s)`
- Produces: `MenuJob::RollTrig`
- `seq_b1_key` and `motion_key` go when nothing uses them.

- [ ] **Step 1: Write the failing tests** for `seq_row`, with Full and Basic set as the test at `Settings::full_features` does:

| Page and state | labels | dots | dot_at | active |
|---|---|---|---|---|
| Scenes, Scenes On, Full | SCENES ROLL MOTION | 2 2 3 | 0, none, none | 0 |
| Clips, Scenes On, Full | CLIPS ROLL MOTION | 2 2 3 | 1, none, none | 0 |
| Clips, Scenes Off, Full | CLIPS ROLL MOTION | 0 2 3 | -, none, none | 0 |
| Clips, Scenes On, `trig_cards` | CLIPS TRIG MOTION | 2 2 3 | 1, none, none | 0 |
| Roll | SCENES ROLL MOTION | 2 2 3 | none, 0, none | 1 |
| Roll, `trig_cards` | SCENES TRIG MOTION | 2 2 3 | none, 1, none | 1 |
| Motion | SCENES ROLL MOTION | 2 2 3 | none, none, 0 | 2 |
| ModPage, `mod_view` 0 / 1 | SCENES ROLL MOD / MACRO | 2 2 3 | none, none, 1 / 2 | 2 |
| Roll, Basic, no motion in the clip | B3 empty | 2 2 0 | none, 0, - | 1 |
| Roll, Basic, motion in the clip | B3 MOTION | 2 2 0 | none, 0, - | 1 |

  Also: `menu_here` on Roll lists `TRIG CARDS` (key text `ROLL, B2`), or `NOTE CARDS` while `trig_cards`; on Motion and Step Edit neither.
- [ ] **Step 2: Run.** Expected: `seq_row` not declared.
- [ ] **Step 3: Implement `seq_row`**, its rules from `sequences_on`, `motion_shown`, `mod_shown`, `trig_cards`. Motion's own page always says MOTION. Run, expect `melodee ok`.
- [ ] **Step 4: `seq_keys` from it**, used by the five pages and the held SEQ sheet (`seq_sheet.cpp`: `active` -1, every `dot_at` `no_dot`). When `own_marks()` is false it keeps today's row: ROLL always, dots only under the page's own key.
- [ ] **Step 5: Their Shift rows through `key_rows`:** Clips SCENE / FOLLOW / VARY with the bar on the set K1-K3 hold; Scenes CAPTURE and ALL; Motion the same row with DRAW on B3, an LED lit while drawing (Purist: the bar, as today); MOD and MACRO ADD. Conditions as today. Sheets and CAPTURE awaiting a pad: no Shift row. Clips' DO IT: `bright`, no bar.
- [ ] **Step 6: `key_pages`:** Roll's B2 lists ROLL and TRIG.
- [ ] **Step 7: `MenuJob::RollTrig`** in `menu_here` (Roll only, first) and `menu.cpp`: it flips `ui.trig_cards`.
- [ ] **Step 8: Run the host tests, commit** `feat(seq): dots under every SEQ key, Roll's second page says TRIG`.

### Task 4: The other Shift rows

**Files:**
- Modify, in `src/melodee/pages`: `stage_page.cpp`, `chop_page.cpp`, `step_edit_page.cpp`, `song_page.cpp`, `samples_page.cpp`, `project_page.cpp`, `punch_page.cpp`, `looper_page.cpp`, `print_page.cpp`, `chain_page.cpp`, `time_correct_page.cpp`, `knob_fx_page.cpp`, `overlays.cpp` (`draw_repeat_keys`)

**Interfaces:**
- Consumes: `key_rows`, `own_marks`, `SoftKeys::{same_name, bright}`

Each page builds its Shift row whether or not Shift is held, and calls `key_rows` only in the states that have one. Labels and conditions are the spec's section 7 table; these are the points the table does not settle:

- [ ] **Step 1: Stage.** `tune_keys` sets `same_name = 1`. Frozen and deep already: a Shift row of three empty labels, as today. Both calls at the end (`draw_plugin_page` and `frame`) take the resolved row. A track with no sound: no Shift row.
- [ ] **Step 2: Looper's sheet.** `sheet_keys(s, bool shift)`: the keys for both rows; `draw_sheet` gets the one in view. A queued CANCEL stays the normal row's.
- [ ] **Step 3: Project.** AUTOSAVE: LED lit while `settings.autosave`, no glyph (Purist: the check glyph, no LED). The tile under it stays. A project with no file: SAVE AS in both rows, so no arrow.
- [ ] **Step 4: The three jobs never named**, only when `own_marks()`. The keys that work the same with Shift held keep their labels:
  - Time Correct: APPLY / ALL / QUANTIZE, no Shift row while GROOVE is held;
  - Knob FX: A / ALL / BYPASS, the bar still on A or on none while B is in hand;
  - chains other than Pad FX, with an effect under the cursor and no picker or sheet: B1 as it is, B2 as it is, OPTIONS on B3.
- [ ] **Step 5: The rest by the table:** Chop, Step Edit, Song (not in JAMS or EXPORT), browser STAR (on a file that can be starred, also over the trim sheet; not over LOAD KIT's cards), Pad FX page QUANTIZE, PRINT (not while printing), Pad chain FLATTEN / CANCEL, Note Repeat's triplets.
- [ ] **Step 6: Check against the handlers.** For each page file run `grep -n "shift" <file>` and read `soft()`: every Shift branch on a key has a label in its Shift row, and every label has a branch. Write down any case the spec's table lacks; it goes into the hand-over message.
- [ ] **Step 7: Syntax check each file, run the host tests, commit** `feat(ui): every Shift job on B1-B3 is named and marked`.

### Task 5: Bars, LEDs and arrows on the other rows

**Files:**
- Modify, in `src/melodee/pages`: `chop_page.cpp`, `chain_page.cpp`, `project_page.cpp`, `keys_page.cpp`, `colour_sheet.cpp`, `looper_page.cpp`, `menu_sheet.cpp`, `settings_page.cpp`, `name_sheet.cpp`, `ask_sheet.cpp`, `overlays.cpp` (`draw_exit_sheet`), `card_access_page.cpp`, `samples_page.cpp`, `stage_page.cpp`, `song_page.cpp`, `common.cpp` (Pad Bank held), `step_edit_page.cpp`

**Interfaces:**
- Consumes: `SoftKeys::bright`, `own_marks`

- [ ] **Step 1: Bar to `bright`** (active becomes -1): TO PADS; ADD / CHANGE; the project list's OPEN; Project's `pick`; Keys' PICK / OPEN / DONE; colour sheet DONE; loop sheet PLAY / STOP; lessons START; Settings OPEN and KEEP; USB Device BACK; Name SAVE; the question's key under the wheel (its chip stays, its `accent` tint too); Exit's key under the wheel; EJECT once ejected. SYSTEM keeps its bar.
- [ ] **Step 2: LEDs.** Name sheet `Aa`: toggle, lit while `e.lower`, only where the key has a label. Song: `MUTE`, toggle, lit while `clip->muted` (Purist: MUTE / UNMUTE as today).
- [ ] **Step 3: Arrows.** `Icon::ArrowRight` in `glyphs` for: the browser's and the project list's drive key; Stage's key where `stage_opens_edit(t, key)`; LOOPER and MIXER on loop and submix chains in place of `ChevronLeft`; TRACKS with Pad Bank held; Stage's PLUG-INS and PRESETS and Song's MOTION in their Shift rows. Step Edit's REST: no glyph.
- [ ] **Step 4: Look for what the spec's lists miss:** `grep -rn "SoftKeys\|soft_keys(" src/melodee/pages`; every row with a bar or a lit key that is no toggle is a page, view, mode or value in use. The rules decide; name each extra change in the hand-over.
- [ ] **Step 5: Syntax check, host tests, commit** `feat(ui): bars only where you are, LEDs for on and off, arrows to other places`.

### Task 6: The cards

**Files:**
- Modify: `tools/gen_palettes.py`, `src/melodee/ui/palettes.h` (generated), `src/melodee/ui/tokens.h`, `src/melodee/ui/knobs.cpp`, `src/melodee/pages/overlays.cpp` (`draw_shift_layer`)
- Test: `tests/melodee.cpp`

**Interfaces:**
- Produces: `PaletteSpec::orange` after `ice`; `ui::colour::orange`

- [ ] **Step 1: Write the failing test** (`ui/palettes.h` has no JUCE): for every palette the WCAG contrast of `orange` on `bg` is at least 3.0, and `palettes[0].orange == 0xFF8A1F`.
- [ ] **Step 2: Run.** Expected: no member `orange`.
- [ ] **Step 3: Generator:** `orange=0xFF8A1F` in NIGHT, the key in both `for key in ("rec", "amber", "play", "ice")` loops, in `keys` and in `weakest`. Run `python3 tools/gen_palettes.py`; `git diff src/melodee/ui/palettes.h` shows only the added value. Set it in `use_palette`. Run the tests, expect `melodee ok`.
- [ ] **Step 4: The frame** at the end of `knob_strip`, after the cards, when any card has `knob_fx`: `p.ring(3, 188.5, 314, 50.5, colour::orange, 5, 1.5)`.
- [ ] **Step 5: `draw_shift_layer`:** with no Shift card, dim only when `app_look().knob_strip` is set. Correct its comment.
- [ ] **Step 6: Render the strip on the Mac** with Knob FX on, one card turning, on all nine palettes. Look at each. Expected: one closed frame, not touching the cards, the turning card's ring visible.
- [ ] **Step 7: Commit** `feat(ui): an orange frame round Knob FX's cards, live cards stay bright under Shift`.

### Task 7: The preview's audit

**Files:**
- Modify: `src/melodee/shell/controls_rules.h`, `src/melodee/tools.cpp` (`preview`)
- Test: `tests/melodee.cpp` (`controls_audit`)

**Interfaces:**
- Consumes: `shift_jobs`, `ControlsSeen::{shift, group}`
- Produces, in `ControlsRow`: `int active = -1; uint8_t toggles = 0, shift = 0; std::array<uint8_t, 3> dots {}; std::array<float, 3> group {}; bool shift_drawn = false; std::array<std::string, 3> shift_keys;`

- [ ] **Step 1: Write the failing tests.** One row per break, each the only one reported; and one good row each:

| Break text | Row |
|---|---|
| `shift: CAPTURE on B2 without an arrow` | `shift_drawn`, shift key 2 CAPTURE over ROLL, `shift` 0 |
| `shift: an arrow on B1 without a job` | `shift_drawn`, `shift` 1, shift key 1 empty |
| `bar: LED and bar on B2 PREVIEW` | `active` 1, `toggles` 2 |
| `seq: no dots on B2` | Roll, `dots` {2, 0, 3} |
| `wide: B3 104` | `group[2]` 104 |

  Good: Stage with FOLLOW, CLOUD, ARP or CHORD as bar and LED; a key that goes blank under Shift; B1 named CLIPS with 0 dots; B3 on SEQ with 0 dots (Basic); `TRIG` on B2 of a SEQ page.
- [ ] **Step 2: Run, see them fail, implement, run.** Shift, bar and SEQ checks only on rows without an overlay; wide on all. Expected: `controls audit ok`, `melodee ok`.
- [ ] **Step 3: In `preview()`:** fill the new fields. Where the row has no overlay, draw the snapshot a second time with `ui.shift = true` into a scratch image, text audit off and its own `ControlsSeen`, and fill `shift_keys`. Restore the snapshot. Add a `shift` column to the table.
- [ ] **Step 4: Three previews:** `timecorrectshift`, `knobfxshift`, `rackshift`, each the existing page's setup with `ui.shift = true`; and `rolltrigclips`: Clips with `trig_cards`.
- [ ] **Step 5: Commit** `test(preview): the controls audit checks Shift arrows, bars, dots and widths`.

### Task 8: Docs, the full run, Purist

**Files:**
- Modify: `docs/guide/basics.md` (The screen), `docs/guide/mixer-and-effects.md` (68, 290-296, Effect chains, Knob FX), `docs/guide/sequencing.md` (88, 623, Roll, 705), `CHANGELOG.md`, `docs/images/screens/*.png`

- [ ] **Step 1: Guide.** In basics, The screen: one short list of the marks (bar, dots, Shift arrow, arrow before a name, LED, dim, orange frame). ALL on Knob FX and OPTIONS on chains where those pages are described; TRIG and its Menu row at Roll; the dots sentences at the lines above.
- [ ] **Step 2: CHANGELOG:** an `## Unreleased` section above 0.15.1, with `### Changed` entries in the form of the ones below it, naming issue 120.
- [ ] **Step 3: The one Docker run**, in the existing image, no `docker build`, in the background:

```bash
docker run --rm --platform linux/arm64 -v "$PWD:/work" -e MELODEE_VERSION=dev melodee-builder sh -c 'make -j4 && python3 -m unittest discover -s tests -v && mkdir -p build/melodee-preview && build/melodee --melodee-preview build/melodee-preview'
```

  Expected: tests OK, no `MELODEE_CONTROLS` line, no `MELODEE_TEXT` line. Any line: fix the cause, then check on the Mac; ask Kerem before a second run.
- [ ] **Step 4: Look at the PNGs** of every page in the spec's tables, the three newly named pages and the widest keys, beside the old ones in `docs/images/screens`. Note anything that shows less than before.
- [ ] **Step 5: Copy the new PNGs** over the guide's files of the same name in `docs/images/screens`; leave files with no preview of that name.
- [ ] **Step 6: Purist.** Syntax check `../sample-purist/src/purist/pages.cpp` against this tree with the Mac flags; change nothing in that repository. Read every `own_marks()` branch against `keys_of` there. Comparing its drawn screens needs Docker builds of Purist: do it only if Kerem said yes, in copies in the scratchpad, at `3ecec701` and at the tip; every PNG must be identical. Without his yes, report it as not done.
- [ ] **Step 7: Commit** `docs: what the key and card marks mean`, then report: what changed, each case beyond the spec's lists, what is not checked (the MPC, Purist's screens if not compared).
