# Record to Notes Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** SAMPLE RECORD on a PLUGIN, KEYGROUP or MIDI track records the input and writes what was played as notes into a clip.

**Architecture:** A converter in `core/` turns mono sound into notes with a strength each, and a pitch line. The take recorder gets a clean tap of the input. A low-priority thread in the app converts the take, and `Context` writes the clip as one undo, which the knobs after a take rewrite.

**Tech Stack:** C++17, `core/` (ellic-core) with its own `engine/fft.h`, JUCE drawing. No new dependency.

**Spec:** `docs/superpowers/specs/2026-12-15-record-to-notes-design.md`

**Not in this plan:** LIVE. The spec starts it with a throwaway trial that Kerem plays. It gets its own plan after that. **SHIFT** + B3 stays blank until then.

## Global Constraints

- Work in this checkout on `main`. No worktree, no push, no GitHub writes. No Docker without Kerem's yes, asked once (Task 9).
- Commit subject line only: no body, no trailers, no attribution. Stage files by name. Core first: `git -C core fetch origin` and be on `origin/main`; commit in `core/`, then the gitlink here.
- New files start with their neighbours' SPDX line (MIT in `core/`, AGPL-3.0-only in `src/`) and `// Copyright (C) 2026 Kerem Kilic (Ellic Studio)`.
- Audio thread: no allocation, no lock, no file access.
- No trained model. Nothing from GuitarSet or vocadito is committed, in tests either.
- Kit and audio tracks, the stock profile and Ableton Move behave as before. All must build.
- The converter takes the sound's real sample rate. No fixed 44.1 kHz.
- User text says clip and scene. No text under 11 px. `UiState` gets plain bytes only.
- Defaults: Guitar, Mono, Off, range 2, SENSITIVITY 50. Longest take 60 s.

Tests, from the repository's top folder (`build/` is ignored; both runners are there):

```bash
python3 build/midi-fx/core.py "$PWD" build/midi-fx/core
```

Ends with `core ok`.

```bash
python3 build/midi-fx/host.py "$PWD" build/midi-fx/host
```

Ends with `melodee ok`. It has the model, the engine and `bindings.cpp`, but not `Context` or the pages. `Context` is tested on a real `Shell`, as `--melodee-move-jobs` does, by a new check (Task 5) in the tool built on the Mac:

```bash
python3 build/rename-guard/app/app.py && bash build/rename-guard/app/link.sh
(ulimit -s 65520; build/rename-guard/app/tool --melodee-record-notes)
```

Ends with `record notes ok`, exit 0. Called **the shell check** below. The builds pick up new `.cpp` files by themselves; those the host tests need also go into `SOURCES` in `tests/test_melodee.py`.

The reference for Tasks 1 and 2 is the ignored folder `build/audio-to-notes`: `strum.py`, `chord.py`, `chord2.py`, `mono.cpp`, settings in `best3-4096.json`.

## Review Focus

- The track, project or clip changes while the take converts: the notes go to the clip the take was made for, or nowhere, never to another track (Task 5).
- The clip is edited or undone, then an after-take knob turns: the edit stays (Task 6).
- A take of silence or of hum: "No notes found", no clip, no undo step (Task 5).
- Takes at 48 and 96 kHz: same keys and times as at 44.1 kHz (Tasks 1 and 2).
- Re-strikes left out by SENSITIVITY: the earlier note of that key rings on, with no hole (Task 3).

## Files

| File | Job |
| --- | --- |
| `core/src/melodee/model/note_take.h` (new) | The note settings: sound, play, bends, range, sensitivity |
| `core/src/melodee/engine/audio_notes.h`, `.cpp` (new) | Sound to notes: strums and note shapes |
| `core/src/melodee/engine/pitch_line.h`, `.cpp` (new) | The pitch line and its notes |
| `core/src/melodee/shell/note_pattern.h`, `.cpp` (new) | Notes to a `Pattern`, bends included |
| `core/src/melodee/engine/take_recorder.h`, `engine_host.*` | Note takes, read before the effects |
| `src/melodee/shell/note_job.h`, `.cpp` (new) | The converting thread and the take it keeps |
| `src/melodee/shell/note_take.cpp` (new) | `Context`: arm, write, rewrite, recall |
| `src/melodee/pages/record_page.cpp` | Keys and picture on these tracks |
| `src/melodee/record_notes_check.cpp` (new) | The shell check, run by `build.sh` too |

---

### Task 1: Strums and note shapes (core)

**Files:**
- Create: `core/src/melodee/model/note_take.h`, `core/src/melodee/engine/audio_notes.h`, `core/src/melodee/engine/audio_notes.cpp`
- Test: `core/tests/core_tests.cpp`, new `audio_notes()`; `build/audio-to-notes/port.cpp`, `port.py` (not committed)

**Interfaces, produced:**

```cpp
// model/note_take.h
enum class NoteSound : uint8_t { Voice, Guitar, Bass, Other, Count }; // kept in settings: add at the end
enum class NoteBends : uint8_t { Off, Steps, Bend, Count };
constexpr std::array<uint8_t, 4> note_ranges {2, 3, 4, 12};           // semitones
struct NoteTake {
    NoteSound sound = NoteSound::Guitar; bool poly = false; NoteBends bends = NoteBends::Off;
    uint8_t range = 0;        // index into note_ranges
    uint8_t sensitivity = 50; // 0..100
    bool chords() const { return poly && sound != NoteSound::Voice; }
    void clamp();
};
// engine/audio_notes.h
struct HeardNote { uint32_t start = 0, end = 0; uint8_t key = 60, velocity = 100; float strength = 1; }; // frames at the sound's own rate
struct HeardNotes {
    std::vector<HeardNote> notes;  // by start, then key; down to strength 0.5
    std::vector<float> line;       // MIDI pitch each `line_step` frames, NaN where none
    uint32_t line_step = 0, frames = 0; float rate = 0;
};
struct HearStatus { std::atomic<bool> stop {false}; std::atomic<float> done {0}; };
HeardNotes hear_notes(const float* mono, uint32_t frames, float rate, NoteSound sound, bool poly, HearStatus* status = nullptr); // stopped: no notes
```

Strength is the score of `decide()` divided by its bar, so 1 is exactly what the test kept. Velocity is `clamp(127 + 1.5 * dB under the take's loudest start, 20, 127)`.

- [ ] **Step 1: Write the failing test** `audio_notes()`. `pluck(keys, at, seconds)` in the test sums eight partials at `1/h`, decaying `exp(-4t)`. All at strength >= 1, starts within 50 ms:
  - Guitar Mono, keys 40, 45, 52, 64 half a second apart: those four keys.
  - Guitar Poly, {40, 47, 52, 56} at 0 and {45, 52, 57, 60} at 1 s: exactly those eight.
  - The first chord struck again at 0.5 s: eight notes, each key twice.
  - The same three takes at 48000 and 96000: same keys, starts within 5 ms of the 44100 ones.
  - A second note 12 dB quieter: lower velocity.
  - Silence, white noise at -40 dBFS and an empty take: no notes of strength >= 1. `status.stop` set: no notes.
- [ ] **Step 2: Run the core tests.** Expected: does not compile, `engine/audio_notes.h` not found.
- [ ] **Step 3: Implement** by porting `strum.py`, `chord.py` and `chord2.py`.
  - The sound is resampled to 22050 Hz first, with a low-pass; results go back to its own rate.
  - Settings: Poly from `comp` (partials `h^-1.6`), Mono from `solo` (`h^-1.0`) with one key a strum.
  - Keys: Guitar 38..84 as in the test, Bass 26..67, Other 28..96.
  - Other in Mono and Voice return nothing until Task 2. `line` stays empty.
- [ ] **Step 4: Run the core tests.** Expected: `core ok`.
- [ ] **Step 5: Score the port.** `port.cpp` reads raw floats and a rate, and prints notes of strength >= 1. `port.py` runs it on the files of `final.py` and `one.py`. Expected: chords F at least 0.66, single lines F at least 0.82.
- [ ] **Step 6: Try the "same chord struck again" rule** on `TUNE[::3]` only: a key found in both neighbouring strums within one second, and sounding between them, gets a lower bar. Keep it only if chords F rises there. Then run Step 5 again and report both numbers in chat.
- [ ] **Step 7: Commit** in `core/`: `feat(engine): notes heard in a recording, chords too`

### Task 2: The pitch line, Voice and Other in Mono (core)

**Files:**
- Create: `core/src/melodee/engine/pitch_line.h`, `core/src/melodee/engine/pitch_line.cpp`
- Modify: `core/src/melodee/engine/audio_notes.cpp`
- Test: `core/tests/core_tests.cpp`, `pitch_line_notes()`

**Interfaces, produced:**

```cpp
struct PitchLine { std::vector<float> midi; std::vector<float> db; uint32_t step = 256; }; // at 22050 Hz
PitchLine pitch_line(const std::vector<float>& at_22050, float lowest_hz, float highest_hz, HearStatus* status);
std::vector<HeardNote> line_notes(const PitchLine&);                                        // frames at 22050 Hz
```

Strength here is `2^((dB under the loudest + 40) / 15)`, clamped to 0.5..4: the test's gate, 40 dB down, is 1.

- [ ] **Step 1: Write the failing test** `pitch_line_notes()`:
  - Voice, eight partials gliding 57 to 60 over 40 ms, each held 0.5 s: two notes, 57 and 60.
  - Voice, key 60 with 5 Hz vibrato of 50 cents for 1 s: one note, 60.
  - Other Mono, keys 72, 74, 76 with a 60 ms fade in: three notes.
  - Guitar Mono, one pluck of key 60: `line` within 10 cents of 60 over its middle half. Guitar Poly, a two-note chord then one note alone: `line` is NaN over the chord and near the key over the single note.
  - Voice at 96000: the same keys as at 44100.
- [ ] **Step 2: Run the core tests.** Expected: `pitch_line.h` not found.
- [ ] **Step 3: Implement** by porting `mono.cpp` with the settings in `picture.py` (`B`). Ranges: Voice 70..1100 Hz, Guitar 75..1400, Bass 28..420, Other 60..2200. The window is 768 at 70 Hz and above, and 2.5 periods of the lowest note below that. Voice and Other in Mono take their notes from it; the others take only `line`.
- [ ] **Step 4: Run the core tests**, then score Voice on the unused vocadito clips with `port.py`. Expected: `core ok`, F at least 0.72.
- [ ] **Step 5: Commit** in `core/`: `feat(engine): a pitch line and the notes sung along it`

### Task 3: Notes to a clip (core)

**Files:**
- Create: `core/src/melodee/shell/note_pattern.h`, `core/src/melodee/shell/note_pattern.cpp`
- Test: `core/tests/core_tests.cpp`, `notes_to_pattern()`

**Interfaces, produced:**

```cpp
struct NoteLay {
    double ticks_per_frame = 0;  // at the take's own rate
    uint32_t bar_ticks = 0, length = 0, most = 0; // length 0: the whole bars that hold the notes
    bool from_first = true;      // tick 0 is the first note; false: the take's start
    unsigned semitones = 2;      // the bend range
    int bend_lane = -1;          // the Motion param bends go to, -1 none
    int bend_low = -64, bend_high = 63, bend_centre = 0;
};
float sensitivity_bar(unsigned sensitivity);  // 2^((50 - s) / 50)
bool lay_notes(const HeardNotes&, const NoteTake&, const NoteLay&, Pattern& out); // false: no note; sets length, events, free = false
```

- [ ] **Step 1: Write the failing test** `notes_to_pattern()`, at 120 BPM, 44100 Hz, 4/4 (3840 ticks a bar):
  - `sensitivity_bar(0) == 2`, `(50) == 1`, `(100) == 0.5`.
  - Notes at 0.25 s and 0.75 s: ticks 0 and 960 with `from_first`, 480 and 1440 without. Not quantised: 0.76 s gives 979 with `from_first`.
  - Without `from_first`, the last note ending at 2.1 s: length 7680. `length` 3840 set: 3840, notes from its end on left out, none longer than to its end.
  - Strengths 0.7 and 1.2: one event at 50, two at 100.
  - Key 60 at 0 to 0.5 s (strength 2) and 0.5 to 1 s (strength 0.7): at 50 one event 1920 ticks long.
  - No note over the bar: false, `out` unchanged.
- [ ] **Step 2: Run the core tests.** Expected: `note_pattern.h` not found.
- [ ] **Step 3: Implement.** Ticks round to the nearest. A left-out note that starts within 30 ms of the end of a kept one of the same key extends it. The bend fields are not read yet.
- [ ] **Step 4: Run the core tests.** Expected: `core ok`.
- [ ] **Step 5: Commit** in `core/`: `feat(shell): heard notes laid into a pattern`

### Task 4: A take before the effects (core)

**Files:**
- Modify: `core/src/melodee/engine/take_recorder.h`, `core/src/melodee/engine/engine_host.h`, `core/src/melodee/engine/engine_host.cpp` (`take_input`, `take.process`, `RecordArm`)
- Test: `core/tests/core_tests.cpp`, `note_take_is_dry()`

**Interfaces, produced:** `static constexpr unsigned TakeRecorder::note_slot = 0xfffe;`. A take armed with it records the input after its gain and before Knob FX, the chain and the strip, and ends at 60 s. `RecordArm` is unchanged: on Seq its `position` already names the track whose clip gives the length and the cue.

- [ ] **Step 1: Write the failing test** `note_take_is_dry()`: WET on with an input chain of a Drive, Knob FX on the input, a sine in. Armed with `note_slot`, the take equals the sine times the gain, sample for sample. Armed with slot 3, it does not. A Free note take with nobody draining it is Done at 60 s. Armed on Seq with `position` 2 and a 4-bar clip playing there: cued, length 4 bars.
- [ ] **Step 2: Run the core tests.** Expected: does not compile, `note_slot` missing.
- [ ] **Step 3: Implement.** Copy `record_l` / `record_r` to `clean_l` / `clean_r` right after `select_input()` while a note take waits or runs; `take.process()` gets those then. Both buffers are members sized as `wet_l`.
- [ ] **Step 4: Run the core tests.** Expected: `core ok`.
- [ ] **Step 5: Commit** in `core/`: `feat(engine): a take of notes is read before the input's effects`, then here the gitlink: `chore(core): record to notes`

### Task 5: SAMPLE RECORD makes a clip

**Files:**
- Create: `src/melodee/shell/note_job.h`, `src/melodee/shell/note_job.cpp`, `src/melodee/shell/note_take.cpp`, `src/melodee/record_notes_check.cpp`
- Modify: `shell/app_profile.h`, `shell/settings.h` (beside `rec_gain`), `shell/shell.cpp:656-667`, `shell/context.h`, `shell/sample_record.cpp`, `shell/sample_library.cpp` (`take_service`), `shell/job_pill.cpp`, `shell/button_jobs.cpp:37`, `shell/ui_state.h`, `pages/record_page.cpp`, the Move layer's start, `src/melodee/tools.cpp` (the argument), `build.sh:20`
- Test: `record_notes_check.cpp`, `takes()`; settings in `tests/melodee.cpp`, `note_settings()`

**Interfaces, produced:**

```cpp
bool note_take_track(const Track&);            // Plugin, Keygroup, Midi; false where app_profile().record_notes is
// AppProfile: bool record_notes = true;       // the stock profile and the Move layer set false
// InputConfig: NoteTake notes;                // settings: note_sound, note_poly, note_bends, note_range, note_sensitivity
class NoteJob {                                // one thread, nice 19, started by the first take
public:
    void start(std::vector<float> mono, float rate, const NoteTake&); // keeps the sound; a running job stops
    void again(const NoteTake&);               // the kept sound, another SOUND or PLAY
    bool take(std::shared_ptr<const HeardNotes>& out); // once, when done
    bool busy() const; float progress() const; bool held() const; void clear();
};
// Context
void note_take_press();                        // the push: arm, at once, stop
void note_take_tick();                         // each frame: a finished job becomes a clip
bool write_notes(const HeardNotes&);
struct NoteTarget { bool on = false; uint8_t track = 0, pattern = 0; uint32_t length = 0; bool from_first = true; unsigned tempo = 0; };
NoteTarget note_target;
// UiState: uint8_t note_state (0 none, 1 taking, 2 converting, 3 written)
```

Words: "No empty clip", "No notes found", "60 s max", "Same track", pill "Finding notes 40%", undo "Record notes".

- [ ] **Step 1: Write the failing tests.** `note_settings()` has the last line below, `takes()` the rest. `takes()` feeds sound by calling `EngineHost::render()` with an input block, and waits on `NoteJob::busy()`:
  - SAMPLE RECORD on a Plugin, Keygroup and Midi track opens Record. With `record_notes` false it opens Print. Kit and audio tracks as before.
  - On Record there, SAMPLE RECORD ends a waiting or running take, and otherwise goes back. B3 opens Print on Plugin and Keygroup and is blank on Midi.
  - The push arms with `TakeRecorder::note_slot`; again it starts at once; again it stops.
  - Refused, with no arm sent: all clips full; SOURCE Track on itself; 32 bars at 110 BPM; a frozen track (it asks).
  - A clip holding only Motion is not taken as empty.
  - REC LENGTH Seq, the target clip empty, a 4-bar clip playing on track 2: armed on Seq with `position` 2 (`column_fit()`'s track). None: armed with one bar. SOURCE Track: `position` is the source.
  - `write_notes()` with two notes: the clip has them, `feel` and `follow` as before, one undo empties it and goes back to the clip picked before.
  - The selected track changes while converting: the notes are on the first track. Its clip is filled meanwhile, the track's engine changes or another project loads: nothing is written.
  - A take of silence: "No notes found", no edit kept.
  - Pads play the track; with SOURCE Track during a take they play the source.
  - Settings text keeps all five values and clamps ones out of range.
- [ ] **Step 2: Run the host tests and the shell check.** Expected: neither compiles.
- [ ] **Step 3: Implement.**
  - Empty clip: no notes, Motion, punches or euclids; the selected one first, then `next_empty_pattern()`.
  - `take_service()` opens no file for `note_slot`. When Done it hands the two sides' mean to `NoteJob` and releases the recorder.
  - The take's tempo is the one at its start. `record_keys()` takes these tracks too.
  - Leaving Record lets a running conversion finish. Loading a project clears the job and the target.
- [ ] **Step 4: Run the host tests, the shell check and `--melodee-move-jobs`.** Expected: `melodee ok`, `record notes ok`, and the Move check as before the change.
- [ ] **Step 5: Commit:** `feat(record): a take on a plug-in, keygroup or MIDI track becomes notes`

### Task 6: NOTES, the picture and the knobs after a take

**Files:**
- Modify: `shell/bindings.h`, `shell/bindings.cpp` (Record's two cases), `shell/context.cpp` (the `Rec*` cases), `shell/undo_scope.cpp:116`, `shell/note_take.cpp`, `shell/ui_state.h`, `pages/common.cpp` (cards), `pages/record_page.cpp`, the snapshot
- Modify: `src/melodee/tools.cpp`: previews `record_notes_ready`, `record_notes_settings`, `record_notes_poly`
- Test: cards in `tests/melodee.cpp`, `note_cards()`; the rest in `record_notes_check.cpp`, `knobs()`

**Interfaces, produced:** `Binding::Kind::{NoteSound, NotePlay, NoteBends, NoteRange, NoteSensitivity}`; `UiState::note_knobs` (0 the input's, 1 NOTES, 2 after a take); `void Context::note_set(Binding::Kind, int)`; `std::shared_ptr<const HeardNotes>` in `Context` and the snapshot.

- [ ] **Step 1: Write the failing tests.** The first two lines in `note_cards()`, the rest in `knobs()`:
  - NOTES off: RecSource, RecLength, RecThreshold, **SHIFT** + K3 RecGain. **SHIFT** + B1: NoteSound, NotePlay, NoteBends. **SHIFT** + K3 is NoteRange whenever K3 is NoteBends; on a Keygroup there is no card and the range is 2.
  - Voice: NotePlay is dimmed and shows Mono.
  - A clip written: NoteSensitivity, NotePlay, NoteBends. **SHIFT** + B1 steps after-take, NOTES, input, after-take.
  - SENSITIVITY 50 to 100 rewrites the clip with the faint note, the job does not run, and one undo still empties the clip.
  - PLAY or SOUND calls `again()`; the clip is rewritten when it is done, and it is still one undo. With no notes found, the clip keeps what it had.
  - A note moved by hand, or undo pressed, then K1 turned: the clip is not touched and the knobs are the input's.
  - Another track, leaving Record or a new take: the knobs are the input's, and the job's sound is let go.
- [ ] **Step 2: Run the host tests and the shell check.** Expected: neither compiles.
- [ ] **Step 3: Implement.** A rewrite replaces `pattern_after` of the last `Edit`, and only if that edit is the take's and the clip still equals it. Draw the approved screens 1 to 5: the sockets before a take, `draw_take` during it, and after it a roll over the take with left-out notes as outlines. The roll spans the notes' keys plus two either side, so no outline is cut off.
- [ ] **Step 4: Run the host tests and the shell check, then draw the three previews** (`tool --melodee-preview DIR NAME...`) and compare with the screens on the artifact page. Expected: `melodee ok`, `record notes ok`, 0 text issues, 0 control breaks.
- [ ] **Step 5: Commit:** `feat(record): note settings, the notes drawn, and knobs that change them after a take`

### Task 7: Audio Recall

**Files:**
- Modify: `shell/sample_record.cpp` (`audio_recall`), `shell/note_take.cpp`, `shell/sample_library.*` (the recall job), `shell/button_jobs.cpp:85`
- Test: `record_notes_check.cpp`, `recall()`

- [ ] **Step 1: Write the failing test** `recall()`: a phrase in the ring, then **SHIFT** + SAMPLE RECORD on a Plugin track: its notes in the next empty clip, tick 0 at the first one, no pad and no sample slot used, no file written. Empty ring: "Nothing to recall". No empty clip: "No empty clip". A 4-minute ring in which the last phrase is longer than 60 s: its last 60 s. On a kit: as before. Move and the stock profile: "Kit tracks only", as before.
- [ ] **Step 2: Run the shell check.** Expected: FAIL, "Kit tracks only" on the Plugin track.
- [ ] **Step 3: Implement.** The same grab and trim options as kits; the sound goes to `NoteJob::start()` in place of a slot. Record opens on the result, so the knobs after a take work.
- [ ] **Step 4: Run the shell check.** Expected: `record notes ok`.
- [ ] **Step 5: Commit:** `feat(record): Audio Recall turns the last phrase into notes`

### Task 8: Steps and Bend

**Files:**
- Modify: `core/src/melodee/shell/note_pattern.cpp`, `src/melodee/shell/note_take.cpp` (the lane a track has), `pages/record_page.cpp` (the curve over the note)
- Test: `core/tests/core_tests.cpp`, `notes_with_bends()`; `record_notes_check.cpp`, `bend_lanes()`

- [ ] **Step 1: Write the failing tests.** `notes_with_bends()`, a note of key 64 whose line goes to 66 over 200 ms, holds 300 ms and returns:
  - Off: one event, key 64, no Motion.
  - Steps: 64, 66, 64, end to start with no gap. A 50-cent vibrato: one event.
  - Bend, range 2: one event. The lane reaches 63 during the hold and is 0 at the note's end. Range 12: it reaches 11 (`round(2 / 12 * 64)`).
  - A line 3 semitones up with range 2 stays at 63.
  - A MIDI lane (0..127, centre 64): it reaches 127 and returns to 64.
  - Two notes sounding together: no Motion under them.
  - 60 s of vibrato: no more than 8192 points, and the last is the centre.

  `bend_lanes()`: Plugin and Keygroup use `motion_bend`, Midi `midi_track::Bend`. A Keygroup's range is 2 whatever the setting. BENDS back to Off removes the lane. An undo removes notes and lane together.
- [ ] **Step 2: Run the core tests and the shell check.** Expected: FAIL on Steps, one event instead of three.
- [ ] **Step 3: Implement.** The line is smoothed over three values and read against the note's key, so a singer 20 cents flat gets a steady lane at 0: the offset is taken from the note's first 60 ms. Steps needs a new semitone held for 80 ms. Bend writes a point when the value changed, at most one each 10 ms, as steps and not ramps; over 8192 points the spacing doubles. Other Motion in the clip is kept.
- [ ] **Step 4: Run both again and draw screens 6 to 8.** Expected: `core ok`, `record notes ok`.
- [ ] **Step 5: Commit** in `core/`: `feat(shell): bends as steps or a lane`; here: `feat(record): guitar bends as notes or a bend lane`

### Task 9: On the MPC, and the docs

**Files:**
- Modify: `docs/MELODEE.md` (lines 145, 1273, 2179, 2209), `docs/guide/` (`shortcut-tables.md:24`, `tracks.md:129`, `coming-from-the-stock-mpc-sample.md:66`, `instrument-and-midi-tracks.md`, `settings.md:77`), `CHANGELOG.md`

- [ ] **Step 1: Ask Kerem for the Docker build**, then run it and the whole test run, the Move build too. Expected: all pass.
- [ ] **Step 2: Deploy with `device.py start`**, the app left running. Through the remote, with SOURCE Track playing a known clip on another track: each of Plugin, Keygroup and Midi gets a clip with those notes. Delete the test project after.
- [ ] **Step 3: Time it.** 30 s in Poly while a full project plays. Expected: under 5 s, no dropout in the status counters.
- [ ] **Step 4: Takes from Kerem:** bass, electric guitar with bends, keys, one minute each. Score them by ear and against what he says he played. Report per SOUND. If Bass or Other is poor, say so and ask whether it ships.
- [ ] **Step 5: Write the docs and the changelog**: what it does, PRINT's new place on these tracks, the bend range that must match the synth, and that chords are a draft to correct.
- [ ] **Step 6: Commit:** `docs: record to notes`
