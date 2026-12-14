# Song position for plug-ins: loop range and swing

Status: approved by Kerem on 2026-12-14 and built the same day. The check on the MPC is open.

## Decision asked

1. **Loop: build it.** Melodee tells plug-ins where the Song loop starts and ends. The SDK's `Steps` and Drum Euclid
   use it, and beat 1 no longer drops out.
2. **Swing: change no code.** Plug-ins already follow the swing. Their steps fall at most 64 frames (1.5 ms) from the
   clip's, at 75 % swing. Only the SDK page gets a sentence about it.

## How it was measured

The real `EngineHost` ran on a Mac with blocks of 128 frames. A test runner in a MIDI FX slot used the SDK's own `Steps`
and Drum Euclid. Fixes were tried on copies outside the repo. Not measured: the MPC, the CLAP and VST2 host code, and
instrument plug-ins. What this page says about those comes from reading the code.

## 1. Song with LOOP on

### Today

- The place comes once a block. When the loop ends inside a block, the plug-in hears of the jump in the next block. It
  has already played the step on the loop's end, and numbered it as the step after the loop.
- No format gets a loop range: the rack sends `setIsLooping(false)`, and the CLAP and VST2 hosts leave the fields at 0.
- **A second fault, in the engine.** If the loop ends exactly where a block starts, the place sent is the loop's *end*,
  not its top. This was so in 12 of 254 turns of a one-bar loop. A range alone does not repair it.

Drum Euclid, one lane, 90, 120, 133.5 and 174 BPM, swing 50 and 66, one minute each. "Wrong" is a pass that differs from
the first one:

| Loop | Lane | Passes | Wrong today | With the range only | With the range and the engine fix |
| --- | --- | --- | --- | --- | --- |
| Bar 1 | STEPS 16, CHANCE 100 | 255 | 0 | 0 | 0 |
| Bar 1 | STEPS 5, CHANCE 100 | 254 to 255 | 212 | 11 | 0 |
| Bar 1 | STEPS 16, CHANCE 50 | 254 to 255 | 212 | 11 | 0 |
| Bars 1 and 2 | STEPS 5, CHANCE 100 | 124 to 125 | 103 | 11 | 0 |

In each wrong pass of this table, beat 1 was missing.

### Approaches

- **A. Send the range, and fix the place on the loop's end (recommended).** It is what CLAP, VST2 and VST3 have fields
  for. A plug-in that does not read the range gains only the engine fix.
- **B. Split the plug-in's block where the loop ends.** Plug-ins would need no change. But MIDI FX run once
  a block for the whole chain, so the engine's MIDI FX pass would change too, and short blocks add processor load. Too
  much for this fault.
- **C. Leave it.** The limit stays in the SDK page, and Drum Euclid loses beat 1.

### What is sent

The range is sent only while the loop will come round: Song mode, LOOP on, the place before the loop's end, and no
mixdown running. Clips that loop send none, as their place runs on and is right today. With a plug-in's TRANSPORT off,
none is sent.

| Format | Fields |
| --- | --- |
| CLAP | `CLAP_TRANSPORT_IS_LOOP_ACTIVE`, `loop_start_beats`, `loop_end_beats`, and the same two in seconds, at the tempo `song_pos_seconds` uses |
| VST2 | `cycleStartPos`, `cycleEndPos` in quarter notes; flags cycle active (`1 << 2`) and cycle position valid (`1 << 12`) |
| VST2, 32-bit | The same, through the bridge's shared memory. Its layout changes, so host and bridge are built together |
| VST3 | JUCE passes it on from the play head: `setIsLooping`, `setLoopPoints` |
| LV2 | Nothing. JUCE's LV2 host does not send a loop |

### Changes in Melodee

- `EffectClock` gets `loop_from` and `loop_to` in quarter notes (equal: no loop). `engine_host.cpp` sets them.
- The same place in `engine_host.cpp`: a place on the loop's end, with its tick due on the block's first frame, is sent
  as the loop's start. Flex Beat reads the same place and gets the loop's top one block sooner in that case.
- `plugin_rack.cpp` puts the range in the play head. An instrument is played in parts of a block, so a part that
  starts past the loop's end is sent as the loop's start plus the rest.
- `host_time.h`, `clap_instance.cpp`, `vst2_abi.h`, `vst2_instance.cpp` and the bridge's two sides pass it on.

### Changes in the SDK

- `Transport` gets `loop_from` and `loop_to`. `formats.cpp` reads them from CLAP and VST2, only with the flags set.
- `Steps` gets `number()`: the step's number as the song counts it. For a step on the loop's end that is the top's.
  `next` and `place()` stay as they are, so timing and note ends do not change.
- Drum Euclid uses `number()` for its ring and for CHANCE. Pulse uses it for the step it lights.
- `docs/midi-fx.md`: "The end of a loop" says what Melodee sends and how to use it. Drum Euclid's comment on its limit
  goes.

`number()` was tried on a copy and gave the last column of the table.

### What existing plug-ins do differently

- A plug-in that reads the range may now act on it: show the loop, or count its steps round it. MIDI FX and instruments
  get the same fields.
- A plug-in that ignores the range plays as before, apart from the engine fix. A sequencer that numbers steps from the
  place alone keeps today's fault until its maker reads the range.
- JUCE's plug-in side gives the range to the plug-in's own code. The `plugin-base` library reads the CLAP fields, and a
  search of the Melodee Poly, PD and Chip sources found nothing that uses them. Other makers' plug-ins were not tried.

## 2. Swing

### Today

The place is made from the swung ticks, so it moves slower than the tempo in the first 1/16 of each pair and faster in
the second. A plug-in's steps therefore swing with the clip. What is left is inside one block: the plug-in counts on
from the block's start at the plain tempo. The part of a tick left at the block's start is also counted at the plain
length.

Plug-in step against clip note, 1/16 and 1/32, at 60, 90, 120, 174 and 200 BPM, in frames at 44.1 kHz. The last
column is a place that ignores swing, worked out and not run:

| Swing | Earliest | Latest | Worst mean | If plug-ins did not follow swing |
| --- | --- | --- | --- | --- |
| 50 | 0 | 1 | 0.1 | 0 |
| 54 | -10 | 11 | 5.3 | 265 to 882 |
| 58 | -20 | 21 | 10.2 | 529 to 1764 |
| 62 | -31 | 31 | 15.3 | 794 to 2646 |
| 66 | -41 | 41 | 21.1 | 1058 to 3528 |
| 75 | -64 | 64 | 34.3 | 1654 to 5512 |

- The limit is the block times (swing - 50) / 50. It hardly depends on the tempo, and it does not add up over time.
- At 48 kHz the result is the same within 3 frames.
- No step was left out, played twice or misnumbered.

### Should plug-ins follow swing?

Yes, as now. Without it, a plug-in's second 1/16 at 120 BPM and 62 % would be 1323 frames (30 ms) before the clip's.

### Approaches

- **A. Leave it, and say the limit in the SDK page (recommended).**
- **B. Count the part of a tick at its swung length.** Alone this is worse: the worst mean goes from 34 to 37 frames at
  44.1 kHz, as the two errors partly cancel.
- **C. B, and send the swung tempo.** Exact to 1 frame. But at 120 BPM and 75 % the tempo sent would change between 80
  and 240 on every 1/16. Synced delays and LFOs in plug-ins would jump with it.
- **D. A place without swing.** The last column of the table. Plug-ins and clips would play apart.

## Tests

- Core: the place and the range at a loop's end inside a block and on a block's start, at a loop that starts past bar 1,
  with LOOP off, from past the loop's end, in the mixdown, and with clips.
- Melodee: what a CLAP and a VST2 plug-in get, the 32-bit bridge, and an instrument's parts after the loop's end.
- SDK: Drum Euclid with STEPS 5 and with CHANCE 50 in loops of 1 and 2 bars, with and without a range, in both formats.
- On the MPC: Drum Euclid, STEPS 5, in a one-bar Song loop. Beat 1 on each pass.

## Cost

- About 40 lines in the core and Melodee, 20 in the SDK, and the tests. One session.
- No change to projects, pages or keys, and no processor load to speak of.
- Commits in three repos: core, SDK, Melodee. The SDK's version stays: it counts the screen
  interface, which does not change.
- Risk: a plug-in that reads the range and handles it badly. It would do so in any host that sends one.
