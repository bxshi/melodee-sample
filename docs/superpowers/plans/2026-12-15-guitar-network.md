# Guitar Network Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Status:** waiting for Kerem's approval. Nothing is built.

**Goal:** Record to notes with SOUND on Guitar finds note starts with a trained network, in Mono and Poly.

**Architecture:** A program of its own, `melodee-notes`, runs the network beside Melodee, as `melodee-stems` does for STEMS. It returns note starts. The converter in `core/` gives them their ends, velocity and bends, as it does for the starts it finds itself. Without the program, or without the memory for it, the converter finds the starts as today.

**Tech Stack:** C++17, ONNX Runtime (MIT), an 8-bit version of `guitar-fl.pth` (xavriley/midi-transcription-models, tagged MIT).

**Spec:** `docs/superpowers/specs/2026-12-15-record-to-notes-design.md`. This plan changes one rule in it: "Trained models of any kind" are out. Kerem asked for this plan on 2026-12-15. Task 5 changes the spec's text.

## What was measured

GuitarSet, 180 recordings not used for tuning. A note is right when its key is right and it starts within 50 ms.

| | Melodee now | Network, 8-bit, 5 s sections |
|---|---|---|
| Chords | 0.683 | 0.891 |
| Single lines | 0.844 | 0.919 |

These are averages. 38 of 90 chord recordings and 27 of 90 single lines are under 0.90. The lowest is 0.23. The network does not reach Kerem's 0.90 for every recording.

On the MPC at idle priority, Melodee open and not playing, 5 s sections:

| | Three cores | One core |
|---|---|---|
| A section | 3.2 s | 6.1 s |
| 10 s take (3 sections) | 10 s | 18 s |
| 30 s take (8 sections) | 26 s | 49 s |
| 60 s take, the longest (15 sections) | 48 s | 92 s |

The section times are measured. The take times are worked out from them.

- Memory: 320 MB. With 3 s sections 216 MB, chords 0.888, and 12 to 19 % more time.
- Download: about 37 MB more on a 96 MB zip, with Microsoft's ready-made library.
- Singing scores 0.35. The network is for Guitar only.

Not measured: running while a project plays, electric guitar, bends, distortion, note ends from the network's starts.

## What the player sees

- SOUND Guitar: the header's job shows the percentage done. The clip is written when it ends, also if Record was left. This is already so today; only the wait is longer.
- PLAY, BENDS and SENSITIVITY work as now. Changing PLAY uses the network's result again and does not run it again.
- Not enough free memory, or no program on the card: the notes come from the present method, with the notice "Basic notes".
- No new setting, key or page. Voice, Bass and Other do not change.

## Global Constraints

- Work in this checkout on `main`. No worktree, no push, no GitHub writes. No Docker without Kerem's yes.
- Commit subject line only. Stage files by name. Core first, then the gitlink here.
- New files start with their neighbours' SPDX line and `// Copyright (C) 2026 Kerem Kilic (Ellic Studio)`.
- No data-set recordings in the repository. The model file is not committed either.
- The program opens no network connection. ONNX Runtime is built without telemetry, or has it switched off.
- The program runs under `SCHED_IDLE`. Audio comes first: one dropout in Task 4 means one core, and one at one core means converting only while stopped.
- Memory: at most 350 MB for the program. It starts only with that plus 192 MB free, the margin STEMS keeps.
- The take's real sample rate is used. The program gets 16 kHz from the converter's own resampler.
- The stock profile and Ableton Move stay as they are.

## Review Focus

1. The take is dropped or another starts while the program runs: it is ended at once, and no old result is written.
2. The program crashes, hangs or prints rubbish: the present method takes over, and the app stays responsive.
3. A take shorter than one section, or one of silence or hum: no invented notes, "No notes found" as now.
4. A note on the border of two sections: written once.
5. A 48 kHz or 96 kHz take: the same notes at the same times as at 44.1 kHz.

## Files

| File | Job |
|---|---|
| `core/src/melodee/engine/audio_notes.{h,cpp}` | Takes note starts from outside |
| `core/src/melodee/engine/note_sections.{h,cpp}` (new) | Spectrum for the network, sections, peaks: plain arithmetic, no ONNX |
| `tools/notes/notes_engine.cpp` (new) | The program: reads 16 kHz sound, runs the network, prints starts |
| `tools/notes/convert_model.py`, `tools/notes/build.py` (new) | The 8-bit model; program, library, licences |
| `src/melodee/shell/note_program.{h,cpp}` (new) | Finds, starts, ends and reads the program |
| `src/melodee/shell/note_job.{h,cpp}` | Asks the program first when SOUND is Guitar |
| `src/melodee/dependencies.py`, `Makefile`, `tools/make_release.py`, `THIRD_PARTY.md` | Pinned sources, build, packing, credit |

---

### Task 1: The converter takes starts from outside

**Files:** `core/src/melodee/engine/audio_notes.{h,cpp}`; test in `core/tests/core_tests.cpp`.

**Produces:**
```cpp
struct NoteStart { double seconds = 0; uint8_t key = 60; float strength = 1; };
HeardNotes hear_notes(const float* mono, uint32_t frames, float rate, NoteSound sound, bool poly,
                      const std::vector<NoteStart>& starts, HearStatus* status = nullptr);
```

- [ ] **Step 1: Failing test `notes_from_starts`.** A made-up E minor chord at 0.5 s, struck again at 1.5 s, with its starts given. Asserts: as many notes as starts; each within 1 ms of its start; a struck-again note ends by 1.5 s; velocity 1..127; strength is the one given; Mono keeps the strongest key of starts under 50 ms apart; no starts gives no notes; hum alone gives none whatever the starts say.
- [ ] **Step 2: Run** `python3 build/midi-fx/core.py "$PWD" build/midi-fx/core`. Expected: does not compile, no such overload.
- [ ] **Step 3: Implement.** Split `strummed_notes()` in two: finding the starts, and giving starts their ends and velocity. Both `hear_notes()` use the second half, then `follow_bends()`.
- [ ] **Step 4: Run it again.** Expected: `core ok`, the old tests unchanged.
- [ ] **Step 5: Score.** The present method must still give 0.683 and 0.844, since the split changes nothing in it. With the network's starts: starts no more than 0.01 under 0.891 / 0.919, and note ends no lower than the present method's.
- [ ] **Step 6: Commit** in `core/`: `feat(notes): starts from outside`.

### Task 2: Spectrum, sections and peaks

**Files:** create `core/src/melodee/engine/note_sections.{h,cpp}`; test in `core/tests/core_tests.cpp`.

**Produces:**
```cpp
constexpr unsigned section_frames = 501, section_edge = 50, section_bands = 229; // 10 ms a frame
std::vector<float> note_spectrum(const std::vector<float>& sound16k);            // frames x 229, log mel
std::vector<unsigned> section_starts(unsigned frames);                           // each 400 after the last
std::vector<NoteStart> start_peaks(const std::vector<float>& onsets);            // frames x 88
```
Peaks: a frame not under its neighbours, at least 0.15. Strength is its height / 0.3, so 0.3 is a note and 0.15 the faintest SENSITIVITY can bring in.

- [ ] **Step 1: Failing tests.** `spectrum_matches`: 20 values for a made-up tone, written out from the Python reference, within 0.01. `sections_cover`: for 1, 501, 502, 3000 and 6000 frames every frame comes from exactly one section (1, 1, 2, 8 and 15 sections). `peaks_once`: a peak on a border is one start; 0.29 has a strength under 1; 0.14 is none.
- [ ] **Step 2: Run the core tests.** Expected: does not compile.
- [ ] **Step 3: Implement** with `engine/fft.h`.
- [ ] **Step 4: Run.** Expected: `core ok`.
- [ ] **Step 5: Commit** in `core/`: `feat(notes): spectrum and peaks for a note network`.

### Task 3: The program and its model

**Files:** create `tools/notes/{notes_engine.cpp,convert_model.py,build.py}`; modify `src/melodee/dependencies.py`, `Makefile`, `tools/make_release.py`, `THIRD_PARTY.md`; tests in `tests/test_release.py` and a new `tests/test_notes_engine.py`.

**Produces:** `melodee-notes MODEL SOUND.f32 CORES`. It prints `progress N`, then one `start SECONDS KEY STRENGTH` a line, then `done`. Exit 0. Anything wrong: one line on stderr, exit 1. The zip has `autorun/melodee/notes/` with the program, its library, `guitar.onnx` and the licence texts.

- [ ] **Step 1: Failing tests.** The release test asks for the folder's files and licences. The engine test: a made-up two-chord sound gives its keys, 2 s of silence gives only `done`, a missing model gives exit 1.
- [ ] **Step 2: Run** `python3 -m unittest tests.test_release tests.test_notes_engine`. Expected: both fail on missing files.
- [ ] **Step 3: Implement.** Build ONNX Runtime from its pinned source with only this model's operations and no telemetry. If that is slower than the ready-made library, or does not build, ship the ready-made one with telemetry switched off.
- [ ] **Step 4: Run.** Expected: both pass. The C++ program's starts on all 180 recordings score within 0.005 of 0.891 / 0.919.
- [ ] **Step 5: Commit:** `feat(record): a guitar note network as a program of its own`.

Converting the model needs PyTorch and sample recordings, which the release build has not. So `convert_model.py` is run once and its 29 MB result is kept as a download on Melodee's GitHub, checked against a pinned SHA-256. **Putting it there needs Kerem's yes when the time comes.** Until then the build reads it from `build/deps/`.

### Task 4: Melodee uses it

**Files:** create `src/melodee/shell/note_program.{h,cpp}`; modify `src/melodee/shell/note_job.{h,cpp}`, `note_take.cpp`; test in `src/melodee/record_notes_check.cpp` with a stand-in program, as `tests/stems.cpp` does.

**Consumes:** Task 1's `hear_notes()` with starts, Task 3's output lines, STEMS' way of finding and starting its program (`shell/stems_find.h`, `core/src/melodee/shell/stems.cpp`: copied to memory, since the card cannot run programs, and started with `posix_spawn`).

**Produces:**
```cpp
enum class NoteProgramEnd { Done, Stopped, NotThere, NoMemory, Failed };
NoteProgramEnd run_note_program(const std::vector<float>& sound16k, std::vector<NoteStart>& out, HearStatus* status);
```

- [ ] **Step 1: Failing checks** in `--melodee-record-notes`: Guitar uses the stand-in's starts; Voice, Bass and Other never start it; PLAY changed after the take does not start it again; a stand-in that crashes, that prints rubbish, that is missing, and too little memory each give the present method's notes and "Basic notes"; one that prints nothing for 30 s is ended; Push during the work ends it, and the old result is not written; its work folder is gone afterwards.
- [ ] **Step 2: Build and run** `(ulimit -s 65520; build/rename-guard/app/tool --melodee-record-notes)`. Expected: fails on the first.
- [ ] **Step 3: Implement.** `NoteJob` keeps the starts beside the sound, for PLAY and SENSITIVITY.
- [ ] **Step 4: Run all:** `record notes ok`, `core ok`, `melodee ok`, `--melodee-move-jobs` and `--melodee-monkey 1 8 5000` with `failed=0`, previews with no issues.
- [ ] **Step 5: Commit:** `feat(record): guitar takes use the note network`.

### Task 5: On the MPC, and the words

- [ ] **Step 1: Ask Kerem** for the Docker build. Put the result on the MPC with `device.py`.
- [ ] **Step 2: Measure with a full project playing**: a 60 s take on three cores, dropouts counted, then one core if there are any. Pass: no dropouts, at most 350 MB, and no more than 60 s on three cores or 110 s on one.
- [ ] **Step 3: Kerem's takes**: clean and distorted electric guitar, acoustic, bends. The network and the present method, side by side. If the network is worse on electric guitar, stop and ask him.
- [ ] **Step 4: Change the words**: the spec's rule and table, `docs/MELODEE.md`, the guide, `CHANGELOG.md` (the wait, and that Guitar uses a network that runs on the MPC itself).
- [ ] **Step 5: Commit:** `docs: the guitar note network`.
- [ ] **Step 6: One fresh review** of all commits, one round of fixes, then the list of rulings for Kerem.

## Before a release

The model's page is tagged MIT, and so is the project's README. Its repository has no licence file. Kerem decides whether to ask the author first. Nothing is posted for him.
