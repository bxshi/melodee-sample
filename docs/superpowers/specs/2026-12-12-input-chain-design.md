# Effect chain on the mixer's input: design and build plan

2026-12-12. Approved by Kerem the same day, with both recommendations under
[Decisions](#decisions). Built; the checks on the MPC are open.

## Why

A user connected a guitar, turned on **INPUT FX** and **MONITOR**, and looked
for the input's effects. The mixer's Input channel has EQ and COMP but no
chain. Effects on a track do not act on the monitored input, so only the
master's were heard.

Today a plug-in plays on a live input only through a MIDI track's **AUDIO**
page, a Looper track, or the master chain.

## What it does

- The Input channel gets an effect chain: six slots, the same effects and
  plug-ins as a track.
- On the mixer's Input channel, **B1** is **INPUT** and **B1** again is
  **FX**, with two dots, as **SENDS** and **FX** on a track. **FX** has the
  controls it has on every channel: **K1**–**K3**, **−** / **+**, push,
  **MUTE**, **ERASE**.
- **SHIFT** + **KNOB FX** on the Input channel opens the chain's full page.
  **B1** (**MIXER**) comes back. Today it opens Record. Record stays on
  **SHIFT** + **SAMPLE**.
- The order is: gain, Knob FX (when **INPUT FX** is on), the chain, the
  strip, then Monitor into the master.
- It acts on what Monitor plays, so also on an audio track's live input.

### Recording

INPUT's **K3** already chooses. **DRY**: takes record the input before the
chain and the strip. **WET**: after both. It stays **DRY** in a new project.
The header on the Input channel's **FX** shows **REC DRY** or **REC WET**,
so a user who hears an amp knows whether the take has it.

This applies to pad takes, audio track takes, Audio Recall and the input
meter, as it does for the strip now.

### When it runs

The chain runs while Monitor is heard, and all the time with **WET**. With
**DRY** and Monitor off nothing plays its output, so it does not run. When it
stops, Melodee's effects are cleared, so an old reverb tail does not return.

### What it does not do

- With the source **Resample**, the chain does not run. The strip still acts on
  a **WET** take, as now.
- USB-C in on **Direct** goes to the jacks without it, as now.
- MIDI tracks' **AUDIO** and Looper inputs of their own do not use it.
- Its moves are not recorded as Motion, as the strip's are not.
- No sends from the input to the buses.

## Latency

- The chain's latency (plug-ins, a Limiter's lookahead) delays the live input
  and nothing else. It is left out of `plan_compensation()`: delaying every
  track would not make the player hear the guitar sooner.
- A **WET** take is late by the chain's latency. Version 1 does not correct
  this. Most effects add none.

## Approaches

1. **A chain of its own on the input (chosen).** It uses the chain code,
   pages, undo and plug-in rack as they are. One new chain number.
2. **Send the monitored input through a track.** The input would take that
   track's chain, level and sends. The engine mixes Monitor in after the
   tracks, so this moves the input ahead of them and changes compensation.
   MIDI tracks' **AUDIO** already covers it.
3. **Plug-ins in Knob FX.** One effect only, and **K1**–**K3** stay taken on
   every page.

## Decisions

1. **Record's B2.** **INPUT FX** means Knob FX on the input, and would now be
   confused with the Input channel's **FX**. Recommended: rename B2 to
   **KNOB FX**, and when it is turned on while Knob FX is off, turn Knob FX
   on too. The stock profile keeps its own wording. Its LED is lit only while
   Knob FX is heard on the input.
2. **DRY or WET in a new project.** Recommended: keep **DRY**. A dry take can
   get its effects later.

## Build

Commit each step when the host tests pass. No Docker. Steps 1 and 2 are in
`core/`: commit there, then move the gitlink here.

### 1. Model and file (core)

- `model/project.h`: `constexpr unsigned input_chain = chain_count + sub_count`
  (33), after the submixes. `mix_chain_count` becomes 34, and
  `pad_chain_base` follows it. Existing chain numbers do not move.
- `Project::input_fx`, a `Chain`. `chain(n)` returns it for `input_chain`.
  Check it before the fall-through, which returns the master.
- `project_file.cpp`: a section `INFX` (version, then `write_chain`), written
  only when the chain is not empty. Older builds skip it and play the input
  without its chain.
- `FXKY` writes chain 33 with no change. Older builds skip chains they do not
  know.
- `mixer_left_out()` counts a chain that is not empty.

Tests: save and load with effects, a bypass, a key and a plug-in; a project
without `INFX` loads an empty chain; pad chains load as before.

### 2. Engine (core)

- `load_state()`, the Fx commands, the rack and `plugin_used_by()` loop to
  `mix_chain_count`, so they cover it.
- `strip_on_input()`: take the copy for **DRY** when the chain runs or the
  strip is not idle, then `run_chain(input_chain, ...)`, then the strip.
- It runs when `input_wet || !monitor_now.silent()`, so Monitor's fade-out
  still has its effects. On stop, `clear()` each slot once.
- `key_buffers()`: a keyed Compressor or Gate on the input hears its key as
  the master's chain does. `key_sources` must count the chain's keys.
- It runs after the tracks' workers have finished, on the audio thread.

Tests: Monitor on with **DRY** (output changed, take equal to the input);
**WET** (take changed); Monitor off with **DRY** (chain not run); no old tail
after Monitor goes off and on; an empty chain gives the same output as before,
sample for sample; `compensation()` unchanged by a Limiter on the input.

### 3. Shell

- `mixer_channels.h`: `channel_chain(strip_input)` returns `input_chain`;
  `channel_fx()` is true for every channel; `mixer_block_of()` gives the input
  `block_fx` or `block_input` by `mixer_b1`.
- `mixer_page.cpp`: `soft()` switches INPUT and FX on **B1**; its label, dots
  and the **REC DRY** / **REC WET** label.
- `context.cpp` `open_mixer_chain()`: Input opens `PageId::Rack` on
  `input_chain`. The stock profile still opens Input Config.
- `ui_state.h`: `fx_sub` holds a submix, or `fx_sub_input` for the input, so
  every place that clears it clears both. `fx_sub_strip()` gives the channel.
- `shell.cpp` `copy_light()`: both bindings lists and a `put` for `input_fx`.
- Names: `scope_name()` **Input FX**; `plugins_page.cpp`, which now calls
  every chain past the master a loop; `move_screens/page_fx.cpp`.
- Record's B2, as decided.

Tests: `channel_chain(strip_input)` (the test now expects none), B1's two
pages, **SHIFT** + **KNOB FX** and back, undo of add, remove and edit, and the
picker's return to the mixer. Previews: `mixerinputfx`, `fxinput`.

### 4. Guide

`mixer-and-effects.md` (signal flow, the Input row, Effect chains),
`kits-and-sampling.md` (Record's B2), `plug-ins.md` (chains that take
plug-ins) and `CHANGELOG.md`. "Play a guitar through effects" then uses the
Input channel in place of the MIDI track.

### 5. On the MPC

- A guitar on Rear through a reverb, then through a NAM plug-in: CPU, dropouts
  and how late it feels.
- The built-in mic: the speaker still goes quiet.
- A **DRY** and a **WET** take on a pad and on an audio track.

## Risks

- `chain(n)` returns the master for a number it does not know. A missed case
  edits the master's chain. The step 1 test covers it.
- An amp plug-in on the input runs on the audio thread, beside no other work.
  The CPU left for tracks falls by its full cost.
- Purist and Melodee Move use the same core. Build both before the core moves.
