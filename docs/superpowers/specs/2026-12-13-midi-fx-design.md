# MIDI FX: design

2026-12-13. Approved by Kerem the same day. Nothing is built.

Decided by Kerem: MIDI FX change clip notes and live pads, the chain has a
plug-in slot, it works on a whole audio block (approach A), and it never
changes a clip: remove the effect and everything it did is gone. A plug-in in the
slot can play notes of its own, on its own track only. Plug-ins follow the
standard way of their format; Melodee adds no call of its own.

## Why

Melodee can change notes with **ARP**, **CHORD** and **NOTE REPEAT** while
pads are held, and with a clip's own edits. Nothing changes how a track's
notes are played as they play, whatever plays them. MIDI FX do that, and their
plug-in slot lets other developers add more.

## Goals

- A chain of up to four MIDI FX on a track, between its notes and its sound.
- The same result for a clip and for the same notes played by hand.
- Four built-in effects: **STRUM**, **ECHO**, **SCALE**, **RANDOM**.
- Plug-ins in the same slots, in any order with the built-in effects.
- A plug-in can play notes of its own, with no note coming in: a sequencer or a
  generator, not only an arp.
- Nothing destructive. Clips keep the notes as played. Removing or bypassing an
  effect brings back what was there before it, always.

## Not in this version

- Writing the result into a clip. No key or menu does it.
- Kits. Their keys are pads, not pitches.
- MIDI FX parameters in Motion.
- Controllers, pitch bend or program changes made by a plug-in. Its notes and
  key pressure are played; the rest is ignored.
- Loading Ableton devices or presets.
- A plug-in playing other tracks than its own. Adding it to a track's MIDI FX is
  how it plays that track. No MIDI channels are involved.
- Notes a plug-in sends through a MIDI port it opens itself (see
  [Notes of its own](#notes-of-its-own)).
- ARP and CHORD as chain effects. They stay where they are, before the chain.

## It fails if

- a note hangs, in any order of editing, stopping, muting and launching;
- a track with no MIDI FX sounds different, or plays later, than today;
- a clip's notes are ever changed by an effect, or recorded with it in them.

## What the user gets

### Where it is

A **MIDI FX** page on Stage's **B2**, last after **ARP** and **CHORD**, on
plug-in, keygroup and MIDI tracks (a keygroup's **B2** starts with **PLAY**).
The light on the page's key is lit while an effect in the chain is on.

```
┌──────────────────────────────────────────┐
│ MIDI FX                        Track 3   │
│ [ STRUM ]  [ ECHO ]  [ SCALE ]  [ + ]    │
│   the selected effect's picture          │
│ TIME 18 ms    DIR Up         TILT -20    │
│ SOUND         MIDI FX        FX          │
└──────────────────────────────────────────┘
```

The sketch shows content, not the look. Rendered mocks of the effects' own
screens are picked before the page is built.

| Control | Action |
| --- | --- |
| **K1**-**K3** | The selected effect's values. **SHIFT** for its second row. |
| **−** / **+** | The effect before or after, and the **+** |
| Encoder turn | A plug-in's rows |
| Encoder push on **+** | The picker: **Built-in**, **Plug-ins** |
| Encoder push on an effect | Its full page. **SHIFT** + push: its sheet |
| **MUTE** tap | Effect off or on |
| **ERASE** tap | Remove. **SHIFT** + **ERASE** copies it. |

These are the keys of Stage's **FX** page. The sheet has **CHANGE**,
**BYPASS**, **MOVE** and **REMOVE**; a plug-in's also has
**PRESETS** and **TRANSPORT**.

### Every effect draws its own screen

Decided by Kerem, 2026-12-13: custom screens matter more than one shared layout,
and all MIDI FX have one, made with the Sample Plugin SDK's screen interface
(`sample_screen.h`).

- Melodee draws the keys, the header and the row of slots. Everything under the
  slots, knob cards included, is the effect's own strip (320 x 144).
- Pushing the encoder on an effect's slot opens its full page under **B1**-**B3**
  (320 x 218), where the wheel, **−** / **+** and the knobs are the effect's.
  **SHIFT** + push opens the sheet.
- The four built-in effects draw through the same interface as a plug-in. They
  get no drawing call a plug-in does not have.
- A plug-in without a screen gets Melodee's plain page: its name and knob cards.
- The interface tells a plug-in nothing about notes. It does not need to: a
  plug-in has its notes from its own processing. The built-in effects get theirs
  from the chain.

Each edit is one undo step. The chain is saved with the project and goes with
the track when it is copied or moved.

### The effects

| Effect | K1 | K2 | K3 | SHIFT |
| --- | --- | --- | --- | --- |
| **STRUM** | **TIME** 0-120 ms between notes (18) | **DIR** Up, Down, Alternate (Up) | **TILT** -100 to 100 % velocity from first to last (0) | |
| **ECHO** | **TIME** 1/32 to 1/1, with triplets and dotted (1/8) | **REPEATS** 1-8 (3) | **DECAY** 0-100 % velocity lost each repeat (30) | **K1 PITCH** -12 to 12 semitones each repeat (0). **K2 GATE** 10-100 % of TIME (80) |
| **SCALE** | **MODE** Steps, Convert, Nearest, Up, Down, Drop (see below) | **KEY** Project, C to B (Project) | **SCALE** Project, or one from the list (Project) | **K1 MOVE** -14 to 14 steps of the scale, after MODE (0). **K2 HOME** octave -1 to 7, the key that plays the root in Steps (the octave of the track's pads) |
| **RANDOM** | **VELOCITY** 0-100 (20) | **CHANCE** 0-100 % that a note plays (100) | **OCTAVE** 0-100 % that a note moves (0) | **K1 RANGE** 1-3 octaves, up or down (1) |

Defaults are in brackets.

- **STRUM.** Notes on one frame are one chord, put in order by pitch. A note
  up to 30 ms after the chord's first joins it, after the notes already there.
  The first note is never delayed. Each note ends as late as it started, so
  its length is kept.
- **ECHO.** Repeats start TIME after the note, whether or not it is still held.
  A repeat lasts as long as the note did, at most GATE. A repeat with velocity
  under 1 or a key outside 0-127 is not played. **PITCH** before **SCALE**
  gives repeats in the key.
- **SCALE.** (Changed 2026-12-14: moving each key to the nearest note gave two
  keys the same note.) KEY and SCALE are the key the notes come out in.
  - **Steps.** Each key plays the next note of the scale, as 16 Levels does.
    The project's root in the HOME octave plays KEY's root nearest to it. The
    key n semitones from there plays the note n steps of the scale from there,
    down as well as up. No two keys play the same note.
  - **Convert.** For notes already in the project's key and scale. A note
    plays the same degree of KEY and SCALE, in the octave it was in, the whole
    moved by the nearest way from the project's root to KEY (-5 to 6). A note
    off the project's scale keeps its distance from the degree below it. If
    the two scales do not have the same number of notes, the moved note goes
    to the nearest one, as in Nearest.
  - **Nearest, Up, Down** move a note off the scale to one on it. Nearest goes
    down on a tie. **Drop** leaves it out.
  - **MOVE** then goes that many steps along the scale, so 2 is a third above
    in a scale of seven notes. A note off the scale (Convert) keeps its
    distance here too.
  - A new SCALE starts in Steps if the project's scale is Chromatic, else in
    Convert: there the pads already play the project's scale, and Steps would
    skip notes. HOME starts at the octave of the track's pads and, in
    Steps, MOVE at minus the track's transpose, so pad 1 plays the root. They
    do not follow a later change of octave or transpose: that would change
    notes already in clips.
  - It does nothing on the Drums layout.
- **RANDOM.** Each note of a chord is drawn apart. For clip notes the draw
  depends on the track, effect slot, note position, key and pass, so the same
  song plays the same way each time from the top. Notes by hand are drawn
  freely.

### Recording and export

- **SEQ RECORD** writes the notes before the chain. ARP and NOTE REPEAT are
  before it too and are written as today.
- MIDI file, Live Set and MPC exports write notes without MIDI FX. A plug-in
  track's prints in a Live Set or MPC export have the sound with MIDI FX. The
  guide says so.
- The auto sampler leaves the chain out: it needs the key it asks for.

## Approaches

1. **A. Whole block (picked).** Collect a track's notes for the audio block,
   run them through the slots, then play the result. Plug-ins and built-in
   effects work alike, in any order, and add no delay to the sound. It
   changes more of the engine.
2. **B. Note by note.** Each note goes through as it happens. Simpler, but
   each plug-in's notes come a block late, and the slot would need this part
   done again.
3. **Write the result into the clip.** Live pads would not hear it, and it
   changes the clip. Ruled out.

## How it works

### The path

```
pads ── CHORD ── ARP / NOTE REPEAT ─┐
MIDI in ────────────────────────────┼─ note list ─ slot 1 ─ … ─ slot 4 ─┬─ engine calls
clip (feel, trigs, ratchets) ───────┘                                   └─ MIDI out
```

Today a note leaves `EngineHost` in two ways: `engine_note_on()` and
`midi_note()`. Both are called from `apply()`, `play_event()`, `run_hits()`,
`repeat_step()` and `arp_note()`.

Releases come from more places, and all must reach the list. Engine releases:
`run_offs()`, a `NoteOff` command, `engine_slide()`, `stop_track()`, a pattern
change and the song's end. MIDI releases are kept apart, in `midi_offs`, and
sent by `midi_offs_due()`, `midi_note_off()` and `midi_all_off()`; a tie makes
them later with `midi_hold()`. The two can differ by part of a block. In the
list a note has one off, on its exact frame. MIDI out keeps today's overlap at
a slide: the old note ends a sixteenth after the new one starts.

On a track with an active chain, those places add to the track's **note list**
instead, once for the two ways. An active chain has at least one effect that
is not bypassed, on a plug-in, keygroup or MIDI track. Every other track keeps
today's path with no change.

`render()` runs the chains once the sequencing pass is over (after the `while`
loop, before `midi_offs_due()` and the track jobs), on the audio thread. The
result goes into the track's engine calls at each note's frame, merged by
frame with the calls already there, and out as MIDI. The track jobs then play
them as now.

Two details of today's code matter:

- `keep_call()` plays a call at the block's first frame at once, and commands
  at the start of a block arrive before `deferring` is set. A note for an
  active chain is always kept, whatever the frame.
- With `set_one_dispatch(false)` the engines render inside the pass, so the
  chain would come too late. That mode plays without MIDI FX.

### A note in the list

Fixed size, no allocation:

- time in frames, and on, off, slide or key pressure;
- an id. An off names the id of its on, not only its key;
- key, velocity, accent gain, a keygroup step's own sound (`StepSound`);
- whether it sounds here, goes out as MIDI, was played by hand, and where in
  the clip it came from (for RANDOM).

At one frame offs go before ons. Controllers, bend, wheel and parameters do
not enter the list. They reach the engine at their frame, before the notes.

### No hanging notes

- A slot that starts a note owes its off. It keeps which notes each source
  note started.
- After the last slot, a table per track holds which id sounds on each key. A
  second on for a sounding key ends the first. An off whose id no longer
  sounds is ignored. So an echo on a held key restarts it, and the sound ends
  with the last repeat.
- A change of effect, order, bypass or plug-in ends what the chain has
  sounding and drops what is waiting.
- Stop, All Notes Off, a track's engine change and a project load do the same.
  A pattern launch and a loop do not: repeats ring on.
- Waiting notes: 256 a track. When full, a new repeat or strummed note is left
  out together with its off.
- A muted track starts nothing at the chain's end, by the same checks as
  today (`mutes_notes()`, `heard()`).

Delays in note values become frames at the tempo when the note is played.
With the transport stopped, the project's tempo counts.

### Slides and ties

A slide or tie stays one event through the built-in effects. **SCALE** moves
both keys. **RANDOM** changes its velocity only. **STRUM** lets it through.
**ECHO** lets it through and repeats it as a plain note. Into a plug-in it is
two overlapping notes, which a mono synth plays legato. The glide and
`StepSound` do not survive a plug-in slot; accent goes in as velocity.

### Freeze

The chain is part of the sound, so a print has it, and changing the chain
makes the print out of date. On a frozen track the chain still runs for MIDI
out, and for notes played by hand. Its sequenced notes do not reach the engine
(`sound` is false, as in `play_event()` now).

A plug-in cannot say which input note an output note came from. So on a frozen
track that sends its clip as MIDI, notes by hand pass over plug-in slots, and
only clip notes go through them. On one that does not, only notes by hand run
through the chain, plug-ins included.

On a deep-frozen track pads play nothing, as today. Its clip still goes out as
MIDI, so its MIDI FX plug-ins stay loaded while the track has a MIDI output.
Without one they are let go with the rest (`plugin/plugin_sleep.h`).

### MIDI out

- Pad MIDI Out and MIDI tracks send the chain's result. A note from MIDI in
  that is not sent on today is not sent on after the chain either. After a
  plug-in slot: nothing goes out while such a note is held or was the last one
  in. This can leave out a clip's note, but it cannot make a MIDI loop.
- A MIDI track with a negative **DELAY** reads its clip ahead
  (`play_ahead()`), with times before or after the current block. Its chain
  works on MIDI time: each block it takes the notes due in
  `[now − X, now − X + frames)`, where X is the smaller of DELAY's advance and
  the output latency less one block, and keeps later ones. The block kept back
  gives the MIDI thread each clip note in time. A clip note then goes out at the
  same time as today. A note by hand is put at the same place in this window as
  it has in its block, so it does not wait X.
- Hand-played notes now go out through `hand_midi()` before their block. On a
  track with an active chain they go out when their block is rendered: up to
  about a block later (128 frames, 2.9 ms at 44.1 kHz). They are still sent at
  once, not held for the output latency. The sound is not delayed.

### Project and model

- `Track::note_fx`: four slots of kind, bypass and six values. A plug-in slot
  keeps its entry of `Project::plugins` in the first value, as
  `EffectSlot` does. MIDI FX share the 32 plug-in entries.
- File section `MIFX`, with a version, written only for a chain that is not
  empty. Older builds skip it and play without MIDI FX.
- Code that looks for a track's plug-ins in `Track::fx` must look here too:
  `plugin_used_by()`, `model/print.cpp`, `shell/plugin_jobs.cpp`,
  `shell/print_jobs.cpp` and `plugin/plugin_sleep.h`. A missed place loses a
  plug-in's state or plays a stale print.
- A track that becomes a kit keeps its chain unused.

Built-in effects live in `core/src/melodee/engine/note_fx.h` and `.cpp`,
without `EngineHost`, so tests run them with plain lists.

## The plug-in slot

### What a plug-in gets

`PluginRunner` gets one new call for a MIDI FX block: notes in with their
frames, notes out with their frames, and the block's length. Its default
passes notes through. The existing `midi()` puts everything at frame 0, so it
is not enough.

- Notes and key pressure come only from the plug-in's output. If it sends
  nothing, nothing plays. That is correct for a filter or a chord gate.
- CC, bend and pressure of the whole channel go to the plug-in too, and to the
  instrument directly.
- Its audio input is silence and its audio output is ignored. A plug-in with
  no audio outputs must load.
- It runs at the device's rate, with no rate converter.
- Tempo, position and **TRANSPORT** work as for plug-in effects.
- An output note counts as played by hand while a note by hand is held into the
  slot, else as a clip's note.
- It does not sleep while it is not bypassed. It may be about to play a note with
  nothing to show for it yet.
- Its output is limited to 512 events a block. Offs are kept first. Frames
  outside the block are moved to its nearest end.
- Latency it reports counts with the track's instrument in
  `plan_compensation()`. On a MIDI track it is not corrected.
- A missing or loading plug-in lets notes through, and the slot shows its
  name and state.

### Notes of its own

A plug-in may send a note at any time, with no note in, an empty clip, or the
transport stopped. Melodee plays it on the plug-in's track, through the slots
after it.

- The chain runs every block while it has a plug-in that is not bypassed, even
  with an empty note list.
- Notes into the slot are heard only if the plug-in passes them on.
- Its notes are never written into a clip, **SEQ RECORD** included.
- Both CLAP note events and raw MIDI notes count, on any channel. The slot decides
  the track, not the channel.
- Stop ends the notes that sound. A plug-in that ignores the transport may start
  new ones. **BYPASS**, the track's mute and removing it silence it.
- A print has what it played in that pass. On a frozen track its notes sound only
  while a note by hand is held, so it does not play over its own print.
- On a MIDI track its notes go out to the external instrument.

**What a plug-in does to fit (the standard CLAP way):**

- It has a descriptor with the `note-effect` feature, and a note output port.
- It sends `CLAP_EVENT_NOTE_ON` and `CLAP_EVENT_NOTE_OFF` in `out_events`, each at
  its frame, and an off for every on.
- It passes on the notes it does not use.
- It needs no audio ports.
- A plug-in that also has a sound puts two descriptors in its bundle: an
  instrument and a note effect. The picker then shows each where it belongs, and
  no output switch is needed.

**Rotomatic** (github.com/m-brudi/rotomatic-mpc), a CLAP plug-in made for
Melodee, is the first to adapt to this. Pushing the encoder on its slot opens its
full page, where the wheel, **−** / **+**, pads and pad lights are the plug-in's,
as on **PANEL**.

MPC sequencer plug-ins made for the stock app often do not send notes to the
host, because the stock app ignores them. They open a MIDI port of their own
(open-mpc's `docs/PORTING.md` tells authors to). Those notes do not reach the
slot. Such a plug-in needs a build that also sends notes to the host. The SDK
page says how.

### Formats

| Step | Format | Work |
| --- | --- | --- |
| 2 | CLAP | `ClapInstance::pushOut()` keeps note and MIDI events, not only parameter values |
| 2 | VST2, 64-bit | `hostCallback()` takes `processEvents`. The host already says it can receive MIDI. |
| 3 | VST3, LV2 | JUCE should return notes in the MIDI buffer after `processBlock()`. Not tested. |
| Later | VST2, 32-bit | Notes must cross the bridge process. The picker shows these as not available. |

### The picker

**Plug-ins** lists those that say they are MIDI FX: CLAP's `note-effect`, and
for VST2 one that answers yes to `sendVstMidiEvent` and is not a synth. Not all
say so. The last row, **ALL PLUG-INS**, lists every plug-in. One picked there
is remembered on the card as a MIDI FX and is listed from then on.

### For developers

The Sample Plugin SDK gets two small examples, CLAP and VST2 from one source:
one changes notes, one plays its own. It also gets a page on what the host gives
and expects.

## Build order

Each step works alone and can be released.

1. **The chain, the four effects, the page**, the file and freeze.
2. **The plug-in slot**: CLAP and 64-bit VST2, the picker and the SDK example.
3. **VST3 and LV2**, after a test with one real plug-in of each.

`core/` is committed first, then its gitlink here. Purist and Melodee Move use
the same core: both must build, and neither shows the page in this version.

## Tests

Host tests, no Docker:

- Each effect with plain lists: order, velocity, length, limits, key range.
- An empty or fully bypassed chain: output equal to today's, sample for sample,
  and the same MIDI events.
- The same chord from a clip and from pads gives the same notes and spacing.
- Every on has one off: random edits, stops, mutes, launches, engine changes
  and a full waiting list, with a fixed seed.
- Notes at frame 0, 127 and across the block's end; blocks shorter than 128.
- A MIDI track at DELAY -50, 0 and 50 ms: clip times equal to today's with a
  chain that changes nothing, and notes by hand at most a block later.
- A plug-in that plays with no note in: transport running and stopped, an empty
  clip, bypass, mute, removal, and after ten seconds of silence.
- Frozen and deep-frozen tracks, with and without a MIDI output, with a plug-in
  slot. A note from MIDI in through a plug-in slot does not go back out.
- A print equals the live track. A changed chain makes it out of date.
- After playing, recording, saving and removing every effect, the clips hold the
  notes as played, and the track sounds as it did before the chain.
- Save and load; a file without `MIFX`; a project from this build without its
  section.
- The CLAP and VST2 test plug-ins get a note-sending mode: frames kept, no
  audio outputs, too many events, notes never ended.

On the MPC:

- Sixteen tracks with four effects each: dropouts and load.
- STRUM and ECHO from pads, by ear, against a clip.
- A hand-played MIDI track, timed with and without a chain.
- Rotomatic's adapted build in a slot: on a plug-in, a keygroup and a MIDI track, with
  its Sync on and off, the transport running and stopped.

## Risks

- **MIDI out timing.** The read-ahead window is the part most likely to be
  wrong. It is built and tested before the page.
- **CPU.** MIDI FX plug-ins run one after another on the audio thread, before
  the track jobs. A heavy one takes time from everything. The track's load
  shows it. Running chains in the track jobs is possible later, once MIDI out
  can be sent from there.
- **Plug-in supply.** Few MIDI FX exist for ARM Linux, so the built-in effects
  and the SDK example carry the first releases.

## Left to the builder

- Names of types and functions, and sizes of fixed lists not given here.
- Pictures for the four effects, within the picked mock.
- Whether **CHORD**'s notes reach the engine on one frame. If not, they must be
  made to, or STRUM Down gets the order wrong.
- How plug-ins marked by hand are kept in the plug-in index on the card.
