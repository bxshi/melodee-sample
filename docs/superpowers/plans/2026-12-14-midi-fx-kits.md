# MIDI FX on Kits Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A kit gets the MIDI FX chain the other tracks have, and a plug-in in it plays the kit's pads.

**Architecture:** The chain, its place in `EngineHost` and its plug-in host stay. A kit's `NoteEvent` also carries the sampler's packed pad note, and the chain's end has a second way to track what sounds: by pad and pitch, newest hit last, with no cut of an earlier hit. Pads past note 127 never enter the chain.

**Tech Stack:** C++17, `core/` (ellic-core), JUCE drawing, CLAP and VST2 (Sample Plugin SDK example).

**Spec:** `docs/superpowers/specs/2026-12-14-midi-fx-kits-design.md`, which extends `2026-12-13-midi-fx-design.md`.

## Global Constraints

- Work in this checkout on `main`. No worktree, no push, no GitHub writes. No Docker without Kerem's yes, asked once (Task 7).
- Commit subject line only: no body, no trailers, no attribution. Stage files by name. Core first: `git -C core fetch origin`, be on `origin/main`, commit in `core/`, then the gitlink here. The same for `sdk/sample-plugin-sdk`.
- New files start with their neighbours' SPDX line and `// Copyright (C) 2026 Kerem Kilic (Ellic Studio)`.
- Audio thread: no allocation, no lock, no file access.
- **A kit with no active chain plays exactly as before**: same samples, same MIDI events and times. So does every other track type, with or without a chain.
- **A clip's notes are never changed by an effect, or recorded with it in them.**
- Notes 36 to 127 are pads A01 to F12. Pads F13 to H16 go past the chain.
- Kits have STRUM, ECHO and RANDOM without PITCH, OCTAVE and RANGE, and no SCALE. The engine ignores those values; hiding them is not enough.
- B2 on a kit: PLAY, COLOUR, FOLLOW, CLOUD, MIDI FX. No page moves.
- Purist and Melodee Move do not show the page, and both must build.
- User text says clip and scene. No text under 11 px. `UiState` gets plain bytes only.

Tests, from the repository's top folder:

```bash
python3 build/midi-fx/core.py "$PWD" build/midi-fx/core
```

Ends with `core ok`.

```bash
python3 build/midi-fx/host.py "$PWD" build/midi-fx/host
```

Ends with `melodee ok`. Pages are not in it: check each changed one with `c++ -fsyntax-only` as memory `no-docker-rebuilds.md` says.

## Review Focus

- A 16 Levels pad held on a Note On pad while the chain is switched on, off or changed: its release must still end it (Task 2).
- Two hits of one Note On pad on the same frame, and a short hit inside a long one: today's result, with a neutral chain too (Tasks 1 and 2).
- A 16 Levels melody or a chop slice played by hand while a drum sequencer is in the slot: it keeps its pitch or slice (Task 1).
- A busy kit whose clip owes more than 32 ends at once: no Note On pad hangs and no new hit is cut (Task 2).
- A keygroup or plug-in track saved by 0.17.0 with a chain: its `TRAK` section says None, and its own section (`KGRP`, `PLGT`) says what it is. Its chain must not be dropped (Task 3).

## Files

| File | Change |
| --- | --- |
| `core/src/melodee/engine/note_fx.h`, `.cpp` | The pad note in an event; kit ends; built-ins and plug-ins on a kit |
| `core/src/melodee/engine/engine_host.h`, `.cpp` | Every kit path into the chain, F13 and up past it |
| `core/src/melodee/model/note_fx.h`, `.cpp` | Which engines and which values |
| `core/src/melodee/model/project_file.cpp` | `MIFX` version 2 |
| `core/src/melodee/engine/engine_info.cpp` | `load_sound()` clears the chain of a track that becomes a kit; the page on B2 |
| `src/melodee/shell/note_fx_view.h`, `note_fx_edits.cpp`, `note_fx_jobs.cpp` | The list and the cards of a kit |
| `src/melodee/pages/note_fx_page.cpp`, `stage_page.cpp`, `common.cpp` | The list, the header, the LED |
| `src/melodee/note_fx_screens/*` | ECHO and RANDOM without the hidden values |
| `sdk/sample-plugin-sdk/examples/midi-fx/drum_euclid.cpp` (new) | The example |

---

### Task 1: Kit notes in the chain

**Files:**
- Modify: `core/src/melodee/engine/note_fx.h`, `core/src/melodee/engine/note_fx.cpp`
- Test: `core/tests/core_tests.cpp` (new `note_fx_kit()`, beside `note_fx_effects()` and `note_fx_runner()`)

**Interfaces:**
- Produces:
  - `NoteEvent::pad`, `int32_t`, initial `-1`: the packed pad note (`pad_note()` in `model/sampler.h`). `key` is always its low 7 bits. `-1` on a track that is not a kit. A Slide carries its new pad note; `int32_t pad_from = -1` carries the old one.
  - `NoteContext::kit`, `bool`, the last member, initial `false`.
  - `constexpr int pad_voice(int pad) { return pad & 0xffff; }` in `note_fx.h`: pad and semitones, which is what the sampler's release matches.
- The rules for a kit (`context.kit`):
  - **Sound.** A table of 256 `{int voice; uint32_t id; NoteEvent note;}` replaces `keys[0]`. An On puts its id in its voice's entry, and sends no Off for the one before. An Off goes out with sound only if its id is the entry's, and then frees the entry. An Off of an earlier id sends no sound. Table full: the new On is left out.
  - **MIDI.** `keys[1]` as now: one note a key.
  - A Slide moves the entry from `pad_voice(pad_from)` to `pad_voice(pad)`.
  - Restart, silence and leave end every entry of the table. `sounding` counts them, so the list keeps room for their ends.
  - **STRUM** orders by `key * 256 + semitones` (semitones signed, +128).
  - **ECHO** uses pitch 0 and **RANDOM** octave chance 0. **SCALE** lets the note through.
  - **Plug-in.** A note the plug-in sends gets `pad = key`. But when an On of the same key went into it on the frame `at - latency`, not used yet by another sent note, the sent note takes that one's `pad` and `step`. Two such Ons are used in the order they came.

- [ ] **Step 1: Write the failing tests** in `note_fx_kit()`, windows of 128 frames, `context.kit = true`:

```cpp
// carried whole
for (auto kind : {NoteFxKind::Strum, NoteFxKind::Echo, NoteFxKind::Random}) // neutral values, but ECHO with 1 repeat
    CHECK(every On out, repeats too: e.pad == pad_note(40, -5, 60, 3) && e.step.sample == 7 && e.step.play == 1);
// values that are not a kit's
CHECK(ECHO with PITCH 12: each repeat's key == 40 && pad == the first's);
CHECK(RANDOM with OCTAVE 100, RANGE 3, 200 hits: every key == 40);
CHECK(SCALE Steps: key and pad as they came);
// overlap: A at 0 to 100, B of the same pad and pitch at 50 to 60
CHECK(sound: On 0, On 50, Off 60 and nothing at 100);
CHECK(the same with B at -5 semitones: On 0, On 50, Off 60 (B's voice), Off 100 (A's voice));
CHECK(two Ons of one voice on frame 10, ends at 20 and 30: one Off, at 30);
CHECK(midi of the first case: On 0, Off 50, On 50, Off 60);
// nothing left: restart, silence, leave, bypass with 40 voices held: 40 Offs, then none
// not a kit: the same overlap on one key gives On 0, Off 50, On 50, Off 60 as before
```

  and, with `NoteRunner` in the slot:

```cpp
CHECK(a note of its own on key 38: pad == 38, step.own());
CHECK(a note sent on, same key and frame: pad == pad_note(40, -5, -1, 3) and the step as they came in);
CHECK(the same with a latency of 64: kept, 64 frames later);
CHECK(sent on one frame late, or on key 41: pad == that key);
CHECK(two pitches of pad 40 on one frame, both sent on: both pads, in order);
```

- [ ] **Step 2: Run** `core.py`. Expected: it does not compile (`pad`, `kit`).
- [ ] **Step 3: Implement** the interface and rules above. The kit's end is a function of its own, `finish_pad(const NoteEvent&, NoteList&)`, chosen at the top of `finish()`. The code for other tracks is not changed.
- [ ] **Step 4: Add a kit to `note_fx_never_hangs()`:** its random runs once more with `kit = true`, keys 36 to 127, semitones -48 to 48. After the last Off and one restart no voice and no MIDI key is left on.
- [ ] **Step 5: Run** `core.py`. Expected: `core ok`.
- [ ] **Step 6: Commit** in `core/`: `feat(midi fx): a kit's hits in the chain`

### Task 2: Every kit path into the chain

**Files:**
- Modify: `core/src/melodee/engine/engine_host.h`, `core/src/melodee/engine/engine_host.cpp`, `core/src/melodee/model/note_fx.h`, `core/src/melodee/model/note_fx.cpp`
- Test: `core/tests/core_tests.cpp` (new `note_fx_kit_host()`, beside `note_fx_host()`)

**Interfaces:**
- Consumes: `NoteEvent::pad`, `pad_from`, `NoteContext::kit`, `pad_voice()` from Task 1.
- Produces:
  - `note_fx_takes(EngineKind::Sampler)` is true.
  - `bool EngineHost::into_fx(const Slot&, int note) const`: `slot.fx_notes`, and the low 8 bits of `note` are under 128. It takes the place of `slot.fx_notes` wherever one note's way is chosen.
  - `NoteEvent EngineHost::fx_note(const Slot&, int note) const`: `key` from the low bits, and on a kit `pad = note`.

The places, each with the full pad note:

| Place | On a kit |
| --- | --- |
| `NoteOn`, `NoteOff` | A table `pad_hands` of 64 `{int voice; uint32_t id;}` in the slot takes the place of `hand_ids`. **A release that finds no entry goes straight to the sampler**, as today |
| `PadNote` | `pad_note(sampler_first_note + c.index, int(c.pattern) - 64, int(c.position) - 1, slice)`, slice from `micros` as now, into the chain through the same table |
| `play_event()` | `pad = sounded`; a slide has `pad` and `pad_from`. From or to a pad past 127: the old note ends, the new one starts |
| `play_hit()` | `pad = hit.key` |
| `repeat_step()`, `arp_note()` | `pad` = the key as kept, with its semitones and cutoff |
| `press_key()` | The newest sounding note of that pad |
| `follow_note_fx()`, `drop_notes()` | `pad_hands` ends and empties with `hand_ids` |
| `play_notes()` | `call.a = e.pad` when `e.pad >= 0`, for On, Off (its voice) and both ends of a Slide |

- `owe_off()` on a kit: an earlier end of the same pad stays as it is. With all 32 places taken, the entry of the same voice with the nearest end goes first, its note ended one frame after the new one starts; with none of that voice, as now.
- `keep_call()` order, `sound`, `midi`, `place` and Mute Notes stay as they are.

- [ ] **Step 1: Keep today's output.** Before any change of this task, write `build/midi-fx/kit_golden.cpp` (ignored by git): a kit of eight pads made in code (One Shot, One Shot with loop, Note On, Mono, a choke pair, a linked pair, a chopped pad, pads at B04 and H01) and one clip with ratchets, pitched notes, cutoffs, slices, reverse, slide, tie, chance 50 and a condition. It also plays `NoteOn`/`NoteOff`, `PadNote` with its release, `RepeatKey` and `ArpKey`. It renders 60 s in blocks of 128 and 64, and prints a hash of the samples and of the MIDI events. Link it to the core's objects from `core.py`. Save the lines in `build/midi-fx/kit_golden.txt`.
- [ ] **Step 2: Write the failing tests** in `note_fx_kit_host()` with the same kit:

```cpp
// neutral chain (RANDOM 0, 100, 0, 1): what each path plays
CHECK(samples(neutral) == samples(no chain)); // clip, ratchets, slices, repeat, arp, NoteOn, PadNote; blocks 128 and 64
CHECK(midi frames of the clip(neutral) == midi frames of the clip(no chain));
// hands
CHECK(PadNote at +7 on a Note On pad, then NoteOff of pad_note(note, 7): silent after its release time);
CHECK(the same with the chain switched on between the two, and off between the two);
CHECK(three pitches of one pad held, the middle one let go: the other two sound);
CHECK(NoteOn and a clip's note of pad 164 (H01) with ECHO on: heard once, no repeat, released);
// ends
CHECK(40 overlapping hits of 40 steps' length on 4 Note On pads: after Stop and 2 s, silent; each hit heard at its start);
// recording
CHECK(Recorded notes of NOTE REPEAT with ECHO on: those of NOTE REPEAT alone);
```

- [ ] **Step 3: Run** `core.py`. Expected: `note_fx_kit_host` fails (no chain on a kit).
- [ ] **Step 4: Implement** the table above.
- [ ] **Step 5: Run** `core.py`. Expected: `core ok`.
- [ ] **Step 6: Compare** `kit_golden` with the saved lines. Expected: no difference.
- [ ] **Step 7: Add a kit to `note_fx_host_never_hangs()`** with Note On pads, hands at random pitches, chain changes and Stop. Run `core.py` again: `core ok`.
- [ ] **Step 8: Commit** in `core/`: `feat(midi fx): clips, pads and 16 Levels of a kit go through the chain`

### Task 3: Projects, freeze, mute and stop

**Files:**
- Modify: `core/src/melodee/model/project_file.cpp`, `core/src/melodee/engine/engine_info.cpp`, `src/melodee/shell/note_fx_jobs.cpp`
- Test: `core/tests/core_tests.cpp` (`note_fx_model()`, `note_fx_kit_host()`), `tests/melodee.cpp`

**Interfaces:**
- Consumes: `note_fx_takes()` from Task 2.
- Produces:
  - `MIFX` version byte 2 when the track's engine is `EngineKind::Sampler`, else 1. The layout is the same.
  - The reader takes 1 and 2. After the last section, a track that is a kit and whose chain came from version 1 gets an empty chain. Not while `MIFX` is read: what a track is comes from several sections (`TRAK`, `KGRP`, `PLGT`), and the reader must not depend on their order.
  - `load_sound(track, EngineKind::Sampler, …)` on a track with another engine clears `track.note_fx`. `Context::load_sound()` then sends `note_fx_commands()` for it.
  - `frozen_in_key()` passes over kits.

- [ ] **Step 1: Write the failing tests:**

```cpp
CHECK(a kit with STRUM and a plug-in slot, saved and loaded: same chain, and the same bytes when saved again);
CHECK(its MIFX section has version 2; a MIDI track's has version 1);
CHECK(a kit's section with its version byte set to 1: loaded with no chain);
CHECK(a Keygroup and a Plugin track with version 1 chains: chains kept);
CHECK(load_sound(midi track with ECHO, Sampler): no chain; load_sound(kit with ECHO, Sampler): kept; kit to Midi: kept);
CHECK(frozen_in_key with a frozen kit that has a SCALE slot: -1);
// with a plug-in that starts Note On pads and never ends them
CHECK(Stop, track mute, clip change, bypass and project load: each silent within the pad's release time);
CHECK(a frozen kit: its print has the plug-in's hits, played once; a pad by hand wakes it and plays through the chain);
CHECK(print hash changes when a kit's chain changes);
```

- [ ] **Step 2: Run** both runners. Expected: failures in the new checks.
- [ ] **Step 3: Implement.** Look through `model/print.cpp`, `shell/print_jobs.cpp`, `shell/track_copy.cpp`, `plugin_used_by()` and `plugin/plugin_sleep.h` for a test on the engine that leaves kits out; the first spec names these as the places that lose a plug-in's state.
- [ ] **Step 4: Run** both. Expected: `core ok`, `melodee ok`.
- [ ] **Step 5: Commit** in `core/`: `feat(midi fx): a kit's chain in projects`; then here with the gitlink: `feat(midi fx): kits keep, copy and freeze their chain`

### Task 4: The page

**Files:**
- Modify: `core/src/melodee/engine/engine_info.cpp`, `core/src/melodee/model/note_fx.h`, `.cpp`, `src/melodee/shell/note_fx_view.h`, `note_fx_edits.cpp`, `src/melodee/pages/note_fx_page.cpp`, `stage_page.cpp`, `common.cpp`, `src/melodee/note_fx_screens/screens.h`, `screens.cpp` and the ECHO and RANDOM pictures, `src/melodee/tools.cpp`
- Test: `tests/melodee.cpp` (`note_fx_page()`), `tests/note_fx_screens.cpp`

**Interfaces:**
- Produces:
  - `bool note_fx_has(NoteFxKind kind, unsigned param, bool kit)` in `model/note_fx.h`: the effect has that value. On a kit false for ECHO 3, RANDOM 2 and 3, and all of SCALE.
  - `constexpr unsigned note_fx_built_in(bool kit)`: 4, on a kit 3. `note_fx_picks(bool kit)`: one more. `note_fx_pick(unsigned row, bool kit)`: on a kit Strum, Echo, Random. They replace the constants of those names.
  - `NoteFxScreenState::kit`, `bool`, initial `false`, also in `drawn_of()`.
  - `stage_note_fx` is the fifth page of the kit's B2 group.
- Behaviour:
  - Cards, `controls()`, Erase + pot and the Shift row use `note_fx_has()`. On a kit ECHO's Shift row has GATE on K2 only, and RANDOM has none.
  - RANDOM's picture on a kit has no raised dice and no dotted octave line. STRUM's is unchanged.
  - `add_note_fx()` and `replace_note_fx()` refuse SCALE on a kit.
  - On this page the header shows the kit's name, not the last pad's. The LED after MIDI FX works as on the other tracks.
  - Basic: PLAY, MIDI FX.

- [ ] **Step 1: Write the failing tests:**

```cpp
CHECK(kit, Full: B2 pressed five times from B1's page: PLAY, COLOUR, FOLLOW, CLOUD, MIDI FX; then PLAY);
CHECK(kit, Basic: PLAY, MIDI FX, PLAY);
CHECK(kit: note_fx_picks(true) == 4; note_fx_pick(2, true) == Random; track: 5 and Scale as before);
CHECK(kit ECHO: cards TIME, REPEATS, DECAY; Shift: none, GATE, none);
CHECK(kit RANDOM: cards VELOCITY, CHANCE, none; Shift: none);
CHECK(Purist's profile (midi_fx false): B2 on a kit has four pages);
// screens: for a kit, controls() gives SAMPLE_SCREEN_NO_CONTROL where a card is none; RANDOM's picture does not change with OCTAVE
```

- [ ] **Step 2: Run** `host.py` and the screen test (`tests/test_note_fx_screens.py`). Expected: failures.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Previews.** Add `stagekitnotefx` (STRUM and a plug-in), `stagekitnotefxecho`, `stagekitnotefxrandom`, `stagekitnotefxshift` and `stagekitnotefxpicker` to `src/melodee/tools.cpp`. Draw them with the Mac render and look at each.
- [ ] **Step 5: Run** both tests, then `c++ -fsyntax-only` on every changed page. Expected: `melodee ok`, no errors.
- [ ] **Step 6: Commit** in `core/`: `feat(midi fx): the page on a kit's B2`; then here: `feat(midi fx): MIDI FX page on kits`

### Task 5: Drum Euclid, the SDK's third example

**Files:**
- Create: `sdk/sample-plugin-sdk/examples/midi-fx/drum_euclid.cpp`
- Modify in the SDK: `examples/midi-fx/midi_fx.h`, `notes.cpp`, `formats.cpp`, `screen.cpp`, `octaver.cpp`, `pulse.cpp`, `Makefile`, the top `Makefile`, `tests/midi_fx_tests.cpp`, `tests/run.sh`, `docs/midi-fx.md`, `README.md`

**Interfaces:**
- Produces:
  - `Info` gets `int count` before `params`; `param_count` becomes `param_most = 18`, the arrays' size. Octaver and Pulse have 2, and their saved states stay as they are.
  - `void Notes::end_own(Out&, uint32_t at, int key)`: the plug-in's own note on one key.
  - `virtual void Effect::knobs(int out[3], bool shift) const`: the parameter each knob turns, -1 none. First two parameters by default.
  - `bool euclid(int step, int steps, int hits, int turn)`: step `n` of `steps` (1 to 16) plays. With `s = (step + turn) mod steps`, it plays when `(s * hits) mod steps < hits`.
- Drum Euclid: CLAP id `sample-plugin-sdk.drum-euclid`, VST2 id `SpDE`. Three lanes of six, in order: STEPS 1 to 16, HITS 0 to 16 (at most STEPS plays), TURN 0 to 15, PAD 36 to 127 shown as `A01` to `F12`, VELOCITY 1 to 127, CHANCE 0 to 100 %. At first: A01 16, 4, 0; A02 16, 2, 12; A03 16, 8, 0; velocity 100; chance 100.
  - A step is 1/16. A note lasts half a step. Transport, loop and locate as Pulse does them, with one end time a lane. Two lanes on one pad: the second hit on a frame is left out.
  - CHANCE draws from the step's number since the song's top, the lane and a constant, so each pass is the same.
  - Notes that come in go on as they are.
  - K1 to K3 STEPS, HITS, TURN of the lane in hand; with SHIFT PAD, VELOCITY, CHANCE. The wheel and Minus / Plus pick the lane.
  - Screen: three rings, a dot a step, filled where it plays, the sounding one lit, the lane in hand in the track's colour; the three values under them. In the strip at 320x96 the rings may go and the values stay.

- [ ] **Step 1: Write the failing tests** in `midi_fx_tests.cpp`:

```cpp
CHECK(euclid: 16 steps, 4 hits, turn 0 plays 0, 4, 8, 12; turn 4 the same; 8 steps, 3 hits gives 3 steps; hits 0 none; hits 16 of 8 all);
CHECK(a bar at 120 BPM in blocks of 64 and 4096: the same ons and offs at the same frames, each on with its off);
CHECK(chance 50 over 4 bars, played twice from the top: the same notes);
CHECK(a loop of one bar, and a stop inside a note: no note left on);
CHECK(two lanes on A01: one on a frame, and its off);
CHECK(state saved and loaded: 18 values; an Octaver state saved by SDK 52fba94 loads);
```

  and in `run.sh`: `drum_euclid` in both formats, `controls=0,1,2`, pictures at 320x218, the strip and 240x96.
- [ ] **Step 2: Run** `make test` in the SDK (its CLAP headers as the Makefile asks). Expected: `drum_euclid` does not build.
- [ ] **Step 3: Implement.** Look at the pictures `run.sh` writes.
- [ ] **Step 4: Run** `make test`. Expected: `run ok`.
- [ ] **Step 5: Docs.** `docs/midi-fx.md`: a section "On a kit" (notes 36 to 127 are A01 to F12; a note sent on with the same key and frame keeps its pitch and slice; one the plug-in makes plays the pad as it is set) and the example in the list.
- [ ] **Step 6: Commit** in the SDK: `MIDI FX: Drum Euclid, a drum sequencer example`; then the gitlink here: `build(sdk): Drum Euclid example`

### Task 6: Guide and changelog

**Files:**
- Modify: `docs/guide/instrument-and-midi-tracks.md`, `docs/guide/plug-ins.md`, the kit's Stage pages in `docs/guide/`, `docs/guide/shortcut-tables.md`, `docs/MELODEE.md`, `README.md`, `CHANGELOG.md`
- Create: `docs/images/screens/stagekitmidifx.png`, `stagekitmidifxrandom.png`

- [ ] **Step 1: Find the old text:** `grep -rn "Kits have no MIDI FX\|keygroup or MIDI track\|keygroup and MIDI" docs README.md`. Change every line that is now wrong. The 0.17.0 section of the changelog stays as it is.
- [ ] **Step 2: Write** "MIDI FX on kits" in the MIDI FX chapter: where the page is, the three effects, A01 to F12 and F13 to H16, what a plug-in's note does, One Shot with loop under ECHO, exports, and changing a track to a kit. Plain sentences, with clip and scene.
- [ ] **Step 3: Changelog,** `## Unreleased`, Added: `**MIDI FX on kits.** …`; Changed: a track that becomes a kit loses its MIDI FX.
- [ ] **Step 4: Commit:** `docs(guide): MIDI FX on kits`

### Task 7: Linux build and MPC check

- [ ] **Step 1: Ask Kerem** for the Docker build and the deploy, in one question.
- [ ] **Step 2: Build** with the project's usual build. Expected: exit 0, all tests, monkey with 0 failed, previews with 0 text issues and 0 control breaks. The monkey runs reach a kit's MIDI FX page.
- [ ] **Step 3: Replace** the two guide pictures with the Linux previews, and commit them.
- [ ] **Step 4: Deploy** with `device.py start`, only after a screenshot shows no unsaved work or Kerem says to discard it. Use a test project and delete it afterwards.
- [ ] **Step 5: Check on the MPC,** from logs and MIDI out:
  - the same clip on a full kit without MIDI FX, and with a neutral RANDOM: same notes;
  - Drum Euclid on the kit while a clip plays, with Stop, mute and clip changes;
  - 16 Levels Tune and Chop slices by hand with Drum Euclid in the slot;
  - ECHO with 8 repeats on a busy clip: mean and highest load, dropouts 0;
  - save, load, undo, freeze.
- [ ] **Step 6: Report** what was checked and what was not (sound by ear is Kerem's).

---

## Order

1, 2, 3, 4 in turn. Task 5 needs none of them and can come at any point before Task 7. Task 6 after Task 4. Tasks 1 and 2 hold most of the risk: each gets its own review before the next starts.
