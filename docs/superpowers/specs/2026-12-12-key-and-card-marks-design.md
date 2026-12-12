# Key and card marks (issue 120)

Status: draft for Kerem's approval, 2026-12-12.

## 1. Why

Issue 120 comes from a user who is also a UI designer. They had to press keys to find out what the keys do. The marks on
B1-B3 and on the K1-K3 cards should say it before a press.

Points 3, 4, 8 and 9 of the issue were fixed in `6335f937`. Points 1, 2, 5, 6, 7, 10 and 11 are open. Kerem picked
(2026-12-12) to turn them into rules for every page, not to patch only the places the issue names.

## 2. Goals, non-goals, anti-goals

Goals

- Eight rules (section 4) that hold on every page, sheet and held-key row that Melodee draws.
- The preview tool reports a page that breaks a rule it can test, so a new page cannot bring a fault back unseen.

Non-goals

- The parked screen redesign, the Sound room and any change of page layout, page order or header.
- What a key or a knob does. Only labels and marks change.
- The Move's screens (`src/melodee/move_screens`): they have no B-key row.
- Purist's look. Purist draws its own keys and cards.
- A reply on GitHub. Kerem writes those.

Anti-goals (a failure even if it works)

- A label that is cut, under 11 px, or left out to make room for a mark.
- A Shift arrow on a key that has no Shift job, or a Shift job without an arrow.

## 3. Constraints

- The frame stays: B-key row 22 px, three keys of 106.7 px, cards 52 px.
- `ui::AppLook` (`ui/app_look.h`) replaces the key row and the card strip in Purist. Purist gets this repo as a
  submodule, so its code must still compile and its screens must not change.
- The TrimUI Brick's console code (`src/melodee/console`) reads the drawn row: the page's own key, the dots, the
  toggles. Its L1 / R1 keys must step the same pages as today.
- The checkout is shared with other sessions. Commit named files only.
- Checks run on the Mac: host tests and the Mac JUCE render. Docker only for the one run in section 9.

## 4. The rules

Mocks: canvas "Melodee key and card marks", https://claude.ai/artifact/U7BbAjuoHgJp2cgbTs9kLa. Kerem picked A for
both choices on it.

1. **Bar = where you are.** The bar over a key marks the page, view or mode in use, or the value in use on a row of
   values (Note Repeat's rates). A key that does a job never has a bar. The key a Push would press keeps its bright
   label.
2. **Arrow before a label = goes elsewhere.** The key leaves for another place or switches to what it names. A key
   without an arrow that names one of two choices names the one in use (Pad FX: TRACK, MASTER). Keys that step between
   a hub's pages, BACK, CANCEL and keys that open a sheet over the page have no arrow. Nor has a key named by its job
   (LOAD), even where the job is done on another page.
3. **LED = on or off.** Every key that turns a thing on and off has the LED. It has a bar only where it is also the page
   in view: Stage's FOLLOW, CLOUD, ARP and CHORD keep both, as today.
4. **Shift arrow = this key has a Shift job.** A hollow arrow after the label, in the same shape as on the cards. While
   Shift is held, the label is the Shift job's and the arrow is filled, in the row's accent colour. Every Shift job has
   a label.
5. **Dots = how many pages.** They show under every key that steps through two or more pages, on every page where that
   key does so. The page in view is a 7 px bar, the others 3 px dots, 3 px apart. A key none of whose pages is in view
   shows only dots.
6. **A key names the page it shows.** For a key whose page is not in view, the label names the page a press opens.
7. **Dim = does nothing now.** A card whose knob works is never dimmed.
8. **Orange frame = Knob FX has the knobs.** One frame round the three cards. The card being turned keeps its own ring.

## 5. Approaches

A. **Both rows (picked by Kerem).** A page gives its normal key row and its Shift row together. Shared code picks the
   row and draws the Shift arrow from the Shift labels, so arrow and label cannot disagree. Cost: every page with Shift
   jobs on its keys is edited.

B. **Hand-set flags.** A page marks which keys have a Shift job and keeps its own `if (shift)` row. Less to edit, but a
   flag can be forgotten or go out of date. Rejected.

## 6. The shared code

### Key rows

- A page passes a normal row and, if it has one, a Shift row to `frame()` (and to `draw_plugin_page()`, which takes a
  page's keys too). Each row is a full `ui::SoftKeys` with its own glyphs, LEDs and tints. Pages without Shift jobs
  keep today's call.
- A key has a Shift job when its Shift label is not empty and differs from its normal label. So Motion's Shift row
  (SCENES or CLIPS, ROLL, DRAW) marks B3 only.
- With Shift held, a page with a Shift row shows that row, empty keys included. A page without one keeps its normal row.
- A Shift job that cannot act now (TUNE with no pitch found, CLEAR on an empty layer) keeps its arrow. Its label dims
  while Shift is held, as today.
- Rows drawn without `frame()` follow the same path: sheets, Pad Bank held, 16 Levels held, Note Repeat's rates.

### Drawing (`ui/chrome.cpp`, `soft_keys`)

- Order in a key: glyph, label, LED, Shift arrow, the group centred in the key.
- `SoftKeys::active` stays the key with the bar. A new field marks the key with a bright label and no bar.
- The dot in view can be "none". A key without a bar can still have a page in view (Step Edit's NOTE, Auto Sample's B2):
  its wide dot shows.
- If a group is wider than its key less 4 px, the glyph is left out first. If it is still too wide, the preview's text
  audit reports it. The label is never cut.

### Cards (`ui/knobs.cpp`, `pages/overlays.cpp`)

- `draw_shift_layer` stops dimming the cards when no card has a Shift job. With an app's own card strip set
  (`app_look().knob_strip`: Purist) it dims as today.
- With Shift held, a card without a Shift job stays as it is beside the ones that change. The code does this today: the
  Shift layer draws only the changed cards, over the page's own.
- `knob_strip` draws the frame when any card has `knob_fx` set: 314 x 50.5 px at x 3, y 188.5, 1.5 px line, 5 px
  corners. The Knob FX page has it too. Today's white cards, knob icon and header chip stay.
- The frame's colour is a new palette entry, written by `tools/gen_palettes.py`: `#FF8A1F` on NIGHT; on every palette at
  least 3:1 against the ground (the light palettes get a darker orange).

### SEQ's row

One function makes the row for Scenes, Clips, Roll, Motion, MOD and MACRO, as `mix_keys` does for the mixer's pages. It
sets labels and dots for all three keys. Scenes Off, Basic mode and hidden MOTION keep today's rules for which pages
exist.

## 7. What changes, page by page

The rules decide, on every key. The lists below are what reading the code found. A case found during the build follows
the rules too, and is named to Kerem with the result.

### Shift rows (rule 4)

| Page | Shift labels on B1 / B2 / B3 |
|---|---|
| Stage TRIM (kit) | LOOP LOCK (LED) / NORMALIZE / STEMS (pad with a sample) |
| Stage LAYERS, TUNE | LOAD / CLEAR; TUNE and its note |
| Stage, plug-in pages | → PLUG-INS / → PRESETS (if it has any) / TRANSPORT (LED) |
| Stage, frozen track | DEEP FREEZE on B3, unless it is deep already |
| Chop | EXTRACT / SPLIT / MERGE |
| Clips | SCENE (Scenes On) / FOLLOW / VARY |
| Scenes | CAPTURE on B2, ALL on B3 |
| Motion | DRAW on B3, with an LED in place of its bar |
| MOD, MACRO | ADD on B3 |
| Step Edit | PADS (LED) / TIE / INSERT |
| Song | JAMS; on a clip → MOTION and OWN CLIP |
| Browser | STAR on B3 (LED) |
| Project | SAVE AS / AUTOSAVE / NEW. AUTOSAVE gets an LED in place of its check |
| Pad FX (punches) | QUANTIZE on B3 (LED) |
| Looper, a loop's sheet | CLEAR / + NOTE / STOP NOW or PLAY NOW |
| PRINT sheet | UNFREEZE (frozen) / empty / DEEP FREEZE |
| Pad's effect chain | FLATTEN, or CANCEL while it runs |
| Note Repeat's rates | the triplet rates |
| **Time Correct** | **ALL on B2. Works today, never named** |
| **Knob FX** | **ALL on B2. Works today, never named** |
| **Track, bus, master, loop and submix chains** | **OPTIONS on B3, with an effect under the cursor. Works today, never named** |

Conditions not listed are the ones the code has today. A key whose Shift job does not exist in a state has no arrow in
that state.

### Bars taken off (rule 1)

These keys do a job. The label stays bright, the bar goes: Chop TO PADS, the effect picker's ADD and CHANGE, VARY's DO
IT, the project list's OPEN, PICK, OPEN and DONE on the Keys page's sheets, the colour sheet's DONE, the loop sheet's
PLAY, START in the Menu's lessons, Settings' OPEN and KEEP, the Name sheet's SAVE, the two keys of a question, the Exit sheet's three keys, Project's three keys, and
BACK on the settings pages that light it.

On questions, Exit and Project the wheel picks a key. The raised chip or the raised tile that shows the pick today
stays.

Card Access EJECT is a job too: once the computer has let the card go, its label is bright, without a bar.

Bars that stay: hub pages, Stage's groups, the mixer's blocks, LOOPS and MIX, A and B on Knob FX, HERE and GO in the
Menu, SYSTEM, SCENE or FOLLOW on Clips with Shift held while K1-K3 hold its cards, MAP while the map is open, MOVE and COPY while picking, GROOVE while held, CAPTURE while a pad is awaited,
the rate in use.

### New LEDs (rule 3)

- Song: MUTE with an LED, lit while the clip is muted, in place of MUTE / UNMUTE.
- The Name sheet's Aa, lit while the pads write small letters, in place of its bar.
- Motion's DRAW and Project's AUTOSAVE (the table above).

### Arrows before labels (rule 2)

- INTERNAL and CARD, in the browser and in the project list.
- EDIT on a MIDI track's Stage.
- LOOPER on a loop's chain, MIXER on a submix's chain, in place of their left chevron.
- TRACKS while Pad Bank is held: it opens the mixer.
- In Shift rows: PLUG-INS, PRESETS, Song's MOTION.
- Step Edit's REST has this arrow as its glyph today and goes nowhere. Its glyph is taken off.

### Dots and names (rules 5 and 6)

- Dots under all three SEQ keys on all SEQ pages: SCENES or CLIPS 2 (Scenes On), ROLL 2, MOTION 3.
- Roll's B2 reads TRIG while the TRIG cards are up. Roll keeps that choice when you leave it, as today, so on the other
  SEQ pages B2 reads TRIG while a press would open TRIG.
- The list of page names that shows for a moment after a press (`key_pages`) gets ROLL and TRIG.
- Roll's Menu HERE list gets a row that switches to the TRIG cards, or back to the note's cards.

## 8. The console (TrimUI Brick)

`SoftRow::cycle_key()` takes the one key with dots when the page's own key has none. With dots on more keys it could
take a key that is not the page's. New rule: a page with an own key cycles that key or nothing; only a page without one
looks for the single key with dots.

## 9. Tests

- Host tests: which keys get a Shift arrow from two rows (same label, empty label, different label); the SEQ row's
  labels and dots on each SEQ page with Scenes On and Off, Basic and Full; `cycle_key()`.
- `shell/controls_rules.h`, run by the preview over every screen it draws, each also with Shift held:
  - labels with Shift held differ from the normal ones only on keys that show the arrow without it, or go blank. A
    key goes blank where it does nothing with Shift held, as today;
  - a key with an LED has no bar, Stage's four pages of rule 3 aside;
  - SEQ's row allows TRIG on B2 and has dots on every key with more than one page;
  - a group wider than its key is reported.
- A handler that does a Shift job without any label cannot be found this way. Section 7's table was made by reading
  every page's key handler; the build checks it again the same way.
- The preview over every screen runs only in the existing Docker image (`build.sh`). One run at the end, without
  building the image again. Approving this design approves that run. Until then: host tests and Mac renders.
- Renders on the Mac, looked at one by one: the mocked screens, the three newly named pages, the widest keys
  (`→ INTERNAL`, `DEEP FREEZE`, `BACKSPACE`), and the Knob FX frame on all nine palettes.
- Purist: compiled against this tree and its screens compared before and after. They must be the same.
- On the MPC: owed until done, and said so.

## 10. Documentation

- `docs/guide`: what the marks mean, once, in the basics page; the three newly named jobs; TRIG.
- The guide's screenshots show the old row and need new ones. They come from the same preview run
  (section 9).
- `CHANGELOG.md`, Unreleased.

## 11. Left to the builder

- Names and types of the new fields, and how a page passes its two rows.
- The order of the pages and how the work is split into commits, as long as each commit builds and passes the tests.
- The exact oranges for the other palettes, within the 3:1 rule.
