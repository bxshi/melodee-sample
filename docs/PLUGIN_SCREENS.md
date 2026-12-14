# Plug-in screens

A plug-in can draw its own page on the MPC Sample's screen in Melodee, with
its own code. It is an extension the plug-in offers, not a special build: the
same plug-in file works in every other host. Melodee needs no change for a
new plug-in.

The format, its reference, Screen Example and a preview tool are in the
Sample Plugin SDK (MIT), which other hosts on the MPC Sample can take too. In
this repository it is the submodule `sdk/sample-plugin-sdk`.

- Reference: [Plug-in screens](https://github.com/keremimo/sample-plugin-sdk/blob/main/docs/screens.md)
- The header: [include/sample_screen.h](https://github.com/keremimo/sample-plugin-sdk/blob/main/include/sample_screen.h)
- The example: [examples/screen-example](https://github.com/keremimo/sample-plugin-sdk/blob/main/examples/screen-example)
- MIDI FX, with three examples that draw their screens: [MIDI FX](https://github.com/keremimo/sample-plugin-sdk/blob/main/docs/midi-fx.md)

A plug-in that writes no code can still change how it looks in Melodee with
a page file and a skin: [Plug-in page files](PLUGIN_PAGES.md).

## In Melodee

| Where | What the plug-in draws |
|-------|------------------------|
| Stage, B1 **PANEL** (B1's first page, before PRESETS and EDIT) on a PLUGIN track | its page: everything under B1-B3, 320 × 218 |
| An effect in a track, bus or master chain | its strip: everything under the chain's slots, 320 × 144 |
| Push on that effect | its page |

- Stage's **EDIT** is always Melodee's pages of its parameters.
- Settings > SCREEN > **Plug-in screens** off: Melodee's own pages for every
  plug-in.
- 32-bit ARM VST2 plug-ins run in Melodee's bridge and need nothing
  different; the bridge does not pass `keys` or `pads` on yet.
- Pad lights (SDK 0.2.0): an instrument's `pads()` colours light the 16 pads
  while its track is selected, on its play pages. Melodee's own jobs (MUTE
  held, Pad FX, the Shift pads, 16 Levels) keep their lights, and a held or
  sounding pad flares over the colour. On a Drums layout `bank` says A-D.
- Melodee answers the SDK's IDs (`sample.screen/1`, `sample.screen-host/1`
  and `/2`, `sampleScreen`, `sampleScreenKeys`, `sampleScreenPads`) and
  those of its own first version of the format (`melodee.screen/1`,
  `melodee.screen-host/1` and `/2`, `melodeeScreen`, `melodeeScreenKeys`),
  whose header is kept in [sdk/melodee-screen](../sdk/melodee-screen/). The
  tables are the same under both names.

## Melodee's own preview

Melodee's binary opens a plug-in as Edit shows it and writes the screen, with
Melodee's soft keys over it, as PNGs into a folder: `0.png`, then one after
each step.

```sh
melodee --melodee-plugin-screen screen-example.clap out wheel:10 plus push k1:64 shift
```

Steps: `wheel:N`, `push`, `minus`, `plus`, `mute`, `erase`, `shift`
(held until `shift` again), `k1:V`, `k2:V`, `k3:V` (a pot to V, 0-127,
driving its parameter from then), `play`, `stop`, `wait:MS`. A CLAP
library's first plug-in, or a 64-bit VST2 `.so`. The SDK's
`sample-preview` does the same on a Mac or a Linux computer.
