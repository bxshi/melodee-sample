# Record to notes: design

2026-12-15. Waiting for Kerem's approval. Nothing is built.

Screens: https://claude.ai/artifact/PMsnRNVVRwpixzPPr5ycmG (private page, approved by
Kerem 2026-12-15).

## Why

Kerem wants to play a guitar, bass, another instrument or sing, and have it play
a Melodee track as notes: one note at a time or chords, recorded or live.

## Goals

- **SAMPLE RECORD** on a PLUGIN, KEYGROUP or MIDI track records the input and
  writes the notes into a clip of that track.
- Voice, Guitar, Bass and Other (piano, flute and so on); Mono and Poly.
- Guitar bends kept, turned into separate notes, or left out.
- Live: a single line plays the track as it is sung or played.
- Poly gives a draft that is quick to correct. Kerem accepted the measured chord
  accuracy on 2026-12-15 ("Yes, keep Poly").

## Not in this version

- Learning the player's own instrument. Kerem ruled it out. He ruled out trained
  models too, until the test below: on 2026-12-15 he approved one, for Guitar only
  (`docs/superpowers/plans/2026-12-15-guitar-network.md`).
- Live chords.
- Bends on one string while others ring (a track has one pitch bend).
- Converting a sample file directly. An existing recording is played in, with
  **SOURCE** on Track or Resample. The STEMS sheet does not change.
- Kit and audio tracks: **SAMPLE RECORD** does there what it does today.
- The stock profile (sample-purist): no change.
- Ableton Move: its Sampling button keeps opening PRINT on these tracks. The Move
  needs controls and screens of its own for this, as a design of its own.

## What the test showed

A throwaway converter, scored on recordings with known notes. A note is right when
its key is right and it starts within 50 ms. Settings were chosen on three
guitarists and half of the singing clips. The scores are from the others.

| | Found | Right, of those written | Score | Score with note ends |
|---|---|---|---|---|
| Guitar, single lines (GuitarSet, 90 files), Mono | 80 % | 90 % | 0.84 | 0.65 |
| Singing (vocadito, 20 clips) | 73 % | 77 % | 0.74 | 0.63 |
| Guitar, chords (GuitarSet, 90 files) | 73 % | 67 % | 0.68 | 0.41 |

With the guitar network (the plan above), on the same guitar files: chords 0.89, single
lines 0.91 in Mono, with note ends 0.61 and 0.70.

- Two people who marked the same singing clips score 0.72 against each other.
- The score with note ends also needs the end within 50 ms or a fifth of the
  note's length.
- Note shapes computed from theory scored as well as shapes averaged from
  recordings. The product needs no recorded data.
- On the MPC beside Melodee, on one core at the lowest priority, the same
  arithmetic took 2.5 s (chords) and 1.3 s (single notes) for 30 s of audio.

The converter, its settings and the scoring are in the ignored folder
`build/audio-to-notes` (`final.py`, `one.py`, `chord2.py`, `mono.cpp`,
`best3-4096.json`). They are the reference for the port.

Not tested: live, bass, piano, flute, electric guitar, bends, and any acoustic
guitar other than the data set's.

## What it does

### Record on these tracks

**SAMPLE RECORD** opens Record. Today it opens the PRINT sheet there. PRINT moves
to Record's **B3**, as on kits. On a MIDI track B3 is blank: the PRINT sheet refuses to
print those today. **SHIFT** + **SAMPLE** still opens Record.

| Control | Job |
|---|---|
| K1, K2, K3 | SOURCE, REC LENGTH, THRESHOLD; **SHIFT** + K3 GAIN, as today |
| B1, B2, B3 | MONITOR, FX, PRINT (blank on a MIDI track) |
| **SHIFT** + B1 | NOTES: the note settings on K1 to K3 |
| **SHIFT** + B2 | KNOB FX, as today |
| **SHIFT** + B3 | LIVE |
| Push | Start the take; while waiting, start at once; while recording, stop |
| Pads | Play the track. While a take from Track or Resample waits or runs, they play the source, as on kits |
| **SAMPLE RECORD** again | While a take waits or records: end it. Else: leave Record |

A SOURCE that is the track itself is refused ("Same track"), as on kits.

### NOTES

**SHIFT** + B1 turns it on and off.

- **K1 SOUND**: Voice, Guitar, Bass, Other.
- **K2 PLAY**: Mono, Poly. Voice is always Mono; the card is dimmed.
- **K3 BENDS**: Off, Steps, Bend. **SHIFT** + K3 is the range: 2, 3, 4 or 12
  semitones. It has to match the synth's own range. A KEYGROUP's is fixed at 2.

These and SENSITIVITY are kept with the input settings, as SOURCE and REC LENGTH
are. The defaults are Guitar, Mono, Off, range 2.

### The take

1. It starts and ends as a kit's take does: threshold, REC LENGTH, and on Free the
   silence end where Settings has it for that source (by default Track and Resample
   only; a mic or Rear take on Free ends with the push).
   The longest take is 60 s, since the sound stays in memory. A REC LENGTH longer
   than that at the project's tempo is refused: "60 s max".
2. Notes are read from the input before its effects, whatever DRY / WET says.
3. Converting runs in the background. The header shows it as a job.
4. The notes go into the track's clip: the one selected if it is empty, else the
   next empty one. Empty means no notes, Motion, punches or euclids, as for Chop's
   TO PADS. The clip keeps its other settings. With none empty: "No empty clip", and
   the take is refused before it starts.
5. Writing the clip is one undo. A frozen track asks first, as Seq Record does.
6. No notes found: "No notes found", and no clip is written.

**REC LENGTH Seq** takes its length and start from the longest clip playing with the
target clip, as SEQ RECORD does on an empty clip. With none, it is one bar. A new
clip's own length is not used. With SOURCE on Track it is the source's clip, as on kits.

**Timing.** Times become ticks at the project's tempo. With REC LENGTH Seq while
playing, tick 0 is where the loop came round. Otherwise tick 0 is the first note.
Notes are not quantised; Time Correct does that after. The clip is the whole
number of bars that holds the notes; with a REC LENGTH in bars or Seq, that
length.

**Velocity** comes from how loud each note starts, against the loudest in the take.

### After a take

K1 to K3 become **SENSITIVITY**, **PLAY** and **BENDS**. Turning one rewrites the same
clip, still as one undo with the take.

**SHIFT** + B1 steps on from there: NOTES (SOUND, PLAY, BENDS), then SOURCE, REC LENGTH
and THRESHOLD, then SENSITIVITY again. Changing SOUND converts the take again too, so
a vocal taken as Guitar can be put right. **SHIFT** + K3 is the bend range whenever K3 is
BENDS, else GAIN.

This lasts until the next take, or until Record is left or another track is selected.
If the clip was edited by hand in the meantime, the knobs go back to their first
jobs, so no edit is lost.

The picture shows the notes over the take. Notes left out for being faint are
outlines. Turning SENSITIVITY up adds them. The sound is kept in memory for this
and is not saved to the card.

### Bends

- **Off**: a bent note is one plain note, at the pitch it starts on.
- **Steps**: each semitone a bend arrives at and holds is a new note.
- **Bend**: one note, with the bend, slide or vibrato in the clip's pitch bend lane.
  On a MIDI track this is its Bend lane. The lane is back at 0 before the next note.
  A move past the range stays at the range.
- In Poly, Bend writes the lane only while one note sounds alone. Otherwise the note
  is plain.

### Audio Recall

**SHIFT** + **SAMPLE RECORD** on these tracks converts the last phrase in the recall
ring with the same settings, into a clip as above. On kits it stays as it is. The ring
holds the input as kits recall it: with Knob FX on the input or WET, the effects are
in it. A second, clean ring would take 21 MB a minute.

### LIVE

**SHIFT** + B3 turns it on and off. The input plays the track one note at a time.
PLAY is dimmed as Mono. THRESHOLD is the level a note needs to start. BENDS works:
Off and Steps send notes, Bend sends the track's pitch bend too.

- The picture shows the note, how far off pitch it is, and the last few notes.
- **SEQ RECORD** records the notes as it records pads.
- LIVE runs only while Record is in view. Leaving it, a take or another track turns
  it off and ends the note that sounds.
- Expected delay: two periods of the note plus the output's 9 ms. That is about
  25 ms for a guitar's low E and 50 ms for a bass's. It is an estimate.

## Approaches

1. **Signal processing with computed note shapes (chosen).** Measured above. Small,
   quick on the MPC, no data to ship. Chords need correcting by hand.
2. **A trained network per instrument.** Published scores on chords are higher.
   Kerem ruled it out: "there should be a way we can do this without AI LLMs".
3. **Learning the player's instrument note by note first.** Published piano results
   are better with it. Kerem picked built-in sounds only.

Where it lives: a NOTES choice in the STEMS sheet and a page of its own were
proposed. Kerem picked SAMPLE RECORD with Record's settings.

## How it converts

**Guitar, Bass and Other in Poly; Guitar and Bass in Mono:**

1. Find the moments where the sound jumps (strums and plucks).
2. At each, compare the spectrum just after with the one just before.
3. Explain the new sound as a sum of note shapes, each key's computed from theory.
   Do it twice: for what is new, and for everything sounding.
4. Keep keys above a bar that is relative to the strongest, lower for high keys,
   with penalties for octaves and next semitones. At most six keys; one in Mono.

**Voice, and Other in Mono:** a pitch line through the whole take (YIN candidates and
a best path), then cut into notes where the pitch settles or the level rises. The
same line gives the bends of the first method's notes.

**LIVE:** the same pitch finder without looking ahead. It needs its own rules for
starting and ending a note, and its own measurement.

The first accuracy step while building is a "same chord struck again" rule, since
missed and extra re-strikes are a common error. It stays only if the score on the
tuning recordings rises.

## Where the code goes

- The converter is in `core/` (MIT), beside `engine/root_find`: samples in, notes
  out, each with start, end, key, velocity, strength and its pitch line. No UI and
  no threads. It takes the sound's real sample rate.
- SENSITIVITY filters the result by strength. It does not convert again.
- The background job, the clip writing and the pages are in this repo. The job is a
  thread at the lowest priority.
- LIVE's finder runs off the audio thread, on a copy of the input.
- Writing notes follows `slice_pattern()` and the empty clip test of TO PADS: one `Edit`.
- A take needs a tap of the input before Knob FX, the chain and the strip. Today they
  work on the recorder's buffer in place.

## Order of work

1. Converter in `core/`, with the scoring script kept outside the repo.
2. Record on these tracks: the take, the clip, PRINT on B3, the picture, the knobs
   after a take, Audio Recall.
3. Bends.
4. LIVE.

Each can be released alone. LIVE and Bends do not hold up 1 and 2.

## Checks

- The C++ converter scores no more than 0.02 under the table, on the same files. Guitar
  Mono is judged with one key a pluck, as in the table.
- Unit tests use sounds made in the test: single notes, chords, a re-struck chord, a
  bend, vibrato, silence, noise.
- 30 s of chords converts in under 5 s on the MPC while a project plays, with no
  dropouts.
- Bass and Other have no scores. Before they are called done, Kerem plays a few
  known takes of bass, electric guitar with bends, and keys.
- LIVE starts with a throwaway version on the MPC, before its pages are built. Its delay
  and wrong notes are measured, and Kerem plays it. If bass is too slow for him, LIVE
  ships without Bass. If guitar and voice are, it is dropped and the rest stands.
- The guide and `docs/MELODEE.md` say where PRINT went on these tracks.

## Left to the builder

Names of types and files, window sizes, the number of bend points (within the clip's
8192), glyphs for the sounds, and the exact picture layout within the approved
screens.
