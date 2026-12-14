# MIDI FX on kits: design

Status: approved by Kerem on 2026-12-14. Four points were settled while the plan was written; see the end. Nothing is built.
Extends `2026-12-13-midi-fx-design.md` (MIDI FX on plug-in, keygroup and MIDI tracks, released in 0.17.0). What that
document says holds here too, unless this one says otherwise.

## Why

A plug-in can make notes of its own. On a kit that gives a drum sequencer that plays the kit's pads: Euclid patterns,
random fills, beats that change as they run. STRUM, ECHO and RANDOM are useful on drums too: flams, repeats, and
velocity and chance on every hit.

## What the user gets

- A kit's Stage has a **MIDI FX** page, the last one on **B2**: PLAY, COLOUR, FOLLOW, CLOUD, MIDI FX. In Basic it is
  PLAY, MIDI FX. No page moves.
- The same four slots, the same keys and the same plug-in list as on the other tracks.
- The chain is the kit's, not the last pad's. The header shows the kit's name on this page.
- Three built-in effects: **STRUM**, **ECHO** and **RANDOM**. **SCALE** is not in the list.
- A plug-in plays pads **A01 to F12** with notes **36 to 127**: 36 is A01, 37 is A02, 52 is B01.
- The pads play and select as before.

### The built-in effects on a kit

| Effect | K1 | K2 | K3 | With SHIFT |
| --- | --- | --- | --- | --- |
| STRUM | TIME | DIR | TILT | None |
| ECHO | TIME | REPEATS | DECAY | K2 GATE |
| RANDOM | VELOCITY | CHANCE | None | None |

- STRUM spreads pads hit together, in pad order. It plays a flam or a fast run over a chord of pads.
- ECHO's PITCH and RANDOM's OCTAVE and RANGE are hidden, and the engine ignores their values on a kit. A changed key
  would be another pad.
- RANDOM's picture shows no octave dice.

## Rules

1. **A kit without MIDI FX sounds exactly as today.** It takes today's code path. A test compares the output.
2. **A hit keeps what it carries** through STRUM, ECHO and RANDOM: its pad, pitch, cutoff and slice, and its step's
   sound, reverse and pick. ECHO's repeats have all of it.
3. **A plug-in sees pad, velocity and time only.** A note it makes plays the pad as it is set. A note it sends on with
   the same key, on the frame it came in (plus the plug-in's latency), keeps what it carried. So 16 Levels and slices
   still play right through a drum sequencer.
4. **Hits after the chain are ordinary hits.** Choke groups, linked pads, layers, pad mutes, warp, Follow, sends and the
   pad's own effects work on them.
5. **Pads F13 to H16 go past the chain.** MIDI has no notes for them. They play as today, with no effect. With a plug-in
   that has latency they come that much earlier than the kit's other pads.
6. **All playing goes through the chain:** clips, ratchets, pads by hand, NOTE REPEAT, MIDI in, 16 Levels in every type,
   and slices played on Chop. The note preview goes through it, as on the other tracks. The sample browser
   does not.
7. **A pad's hits may overlap.** Today's rule stays: the end of the newest hit of a pad and pitch releases all of them, and the end of
   an earlier one does nothing. A One Shot plays to its end.
8. **SEQ RECORD writes the hits before the chain.** Clips are never changed.

### How a plug-in's note end works

| Pad | What the note's end does |
| --- | --- |
| One Shot | Nothing. It plays to its end |
| One Shot with loop | Nothing. The next hit stops it, as by hand, so each ECHO repeat turns it off or on |
| Note On | Starts the release |
| A pad with an instrument | As its play mode |

A plug-in that never ends a note leaves a Note On pad sounding until Stop, a mute, or the effect's bypass.

## Approaches

**A. The existing chain, with kit hits carried whole (picked).** The chain already sits where clips, ratchets, NOTE
REPEAT and pads meet. Its notes get the kit's full pad note, and kits get their own rule for overlapping hits. One
engine, one page and one plug-in host for all tracks.

**B. Only turn the chain on for kits.** Little work, but wrong: pitch, cutoff and slices are lost, 16 Levels goes past
the chain and can leave a Note On pad sounding, and pads F13 to H16 go silent.

**C. A separate drum sequencer page.** Full control over the result, but a second system beside MIDI FX, and other
people's plug-ins could not play pads.

## Engine

- `NoteEvent` gets one 32-bit field with the pad note as the sampler packs it (pad, semitones, cutoff, slice;
  `pad_note()` in `model/sampler.h`). The 0 to 127 key stays as the chain's and the plug-ins' key. A note a plug-in
  makes gets the plain pad note of its key.
- Notes held by hand are found by the full pad note, not by the key. 16 Levels plays one pad at several pitches.
- `PadNote` (16 Levels, Chop) goes into the chain, and so does its release.
- On a kit the chain does not end a sounding note of the same key before it starts the next. Each note ends by its id,
  and the sampler gets the release when the newest note of that pad and pitch ends. Its MIDI out keeps one note a key.
- Slides on a kit carry the full pad note.
- A plug-in's latency delays the kit and is compensated on the other tracks, as for a note track.
- A hit by hand on a kit with MIDI FX sends its MIDI out up to 3 ms later, as on a MIDI track now.

## Projects

- A kit's chain is written as version 2 of the `MIFX` section. Melodee 0.17.0 skips it and opens the kit without MIDI
  FX. Saving there removes the chain.
- A version 1 chain on a kit is dropped on load. It can only be left over from a track that was changed to a kit, where
  it was never heard.
- **Changed rule:** a track that becomes a kit now loses its chain. Before, the chain stayed unused, and it would now
  start to play. A change of track type has no undo today, so this has none either.
- A kit that becomes another track type keeps its chain.
- The sound of a frozen kit has the MIDI FX in it.
- MIDI file, Live Set and MPC exports have the clips' notes without MIDI FX, as now. Kits export as notes and samples,
  so a plug-in's own beat is not in them. The song's WAV mixdown and stems have it.

## The example plug-in

The Sample Plugin SDK gets a third MIDI FX example, **Drum Euclid** (MIT, CLAP and VST2, with its own screen):

- Three lanes: A01, A02 and A03 at first. K1 STEPS, K2 HITS, K3 TURN; with SHIFT, PAD, VELOCITY and CHANCE. The wheel
  and Minus / Plus pick the lane.
- It follows the transport and plays only while Melodee plays. Its random choices come from the step number and a seed,
  so each pass and each print is the same.
- The screen shows the three lanes as rings with the step that plays lit.
- The SDK's MIDI FX document gets the pad table: 36 is A01, 127 is F12.

It is an example for plug-in makers, and works as a small drum sequencer. Melodee does not ship it.

## Not in this design

- Writing a plug-in's beat into a clip.
- MIDI FX on one pad instead of the kit.
- VST3 and LV2 in the slots.
- Plug-in pad lights on a kit: the pads keep the kit's own lights.

## Tests

- A kit without MIDI FX: sample-identical output before and after, over clips, ratchets, 16 Levels, slices, choke, loops
  and Note On pads.
- Each built-in effect keeps pitch, cutoff, slice and the step's sound.
- Overlapping hits, two hits of one pad on one frame, and several pitches of one pad, on One Shot and Note On pads.
- 16 Levels press and release in every type: no pad left sounding.
- Pads F13 to H16 with a chain on.
- Mute, Stop, clip change, freeze and project load with a plug-in that never ends its notes.
- Projects: version 2 saved and loaded, a version 1 chain on a kit dropped, track type changes.
- On the MPC: processor load with a full kit and a plug-in, dropouts, and playing by hand.

## Size

Eight tasks: kit notes in the chain; the engine's kit paths; the built-in effects; projects and track changes; freeze,
mute and stop; the page and list; the example plug-in; the guide and the MPC check. The first two hold most of the risk.

## Limits to know

- A sampler has 32 voices. ECHO on a busy kit can cut the oldest hits.
- A motion lock is read when a hit sounds. A late ECHO repeat plays with the values of that moment, not of its step.
- Purist shares the engine. It has no MIDI FX page and stays off.

## Settled while planning

1. Notes a plug-in only passes on keep their pitch and slice. As first written, 16 Levels lost its pitches behind any
   plug-in that sends its notes itself.
2. The note preview goes through the chain, as it does on the other tracks.
3. Overlapping hits end with the newest hit. That is what the clip player does now.
4. Changing a track to a kit has no undo today, so the MIDI FX it loses do not come back with undo.
