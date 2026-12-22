# Melodee on the MPC Sample

Melodee is a groovebox app on sample-base: sixteen tracks, one per pad,
each a kit of samples, a synth or a MIDI track, sequenced in clips and a
song, mixed and effected on the MPC. Its synths are plug-ins of their own
(below, "Synths"): Melodee Poly, PD and Chip, played on PLUGIN tracks. Every printed button
keeps its MPC meaning; Melodee's own pages sit where the MPC leaves room.
Start it with `python3 device.py start`; `./release.sh` packages it for an SD card.

Everything is written for sample-base: interface, sequencer and engines.
Nothing from the FM-1 firmware is compiled or emulated. How each
MPC job came to be built, and what is still open, is in
[MELODEE_PARITY.md](MELODEE_PARITY.md); this file says what Melodee does
now.

## Source layout

Everything lives in `src/melodee/`, with `src/main.cpp` wiring it to the
sample-base runtime in the `base/` submodule. Layering follows
[APPS.md](../base/docs/APPS.md).

| Folder | Responsibility |
| --- | --- |
| `melodee_app.*` | The `App`: hands each runtime hook to its owner below. Thin. |
| `model/` | The project: tracks, clips (event lists), song, mix, motion, kits, limits (`limits.h`). Plain data, no threads. |
| `engine/` | Audio: DSP pieces, the sampler, PLUGIN tracks' engine and MIDI's silent one, effects and punches, the Looper (`looper.*`), the engine host (16 tracks and L1–L4, mixer, sequencer clock, MIDI out timing) and the command queue that feeds it. |
| `plugin/` | Plug-ins (below, "Plug-ins"): the rack that loads them on its own thread, JUCE's headless VST3 and LV2 hosts, Melodee's own CLAP host (`clap_instance.*`) and VST2 host with its 32-bit bridge (`bridge32/`), the GUI-library stubs and bridge runtime carried in the binary. Only `plugin_runner.h` reaches the engine host. |
| `schwung/` | Schwung's modules (below, "Schwung modules"): the module host, shared with melodee-move; on the MPC, its device (`mpc_device.*`), the view, the catalog's manager and installer. |
| `store/` | Ellic Studio's plug-in list (below, "Ellic Studio's plug-in list"): the list and its signature, the store's thread, the installer on the card. |
| `net/` | The internet: a computer's over the cable (`usb_lease.*`), a USB Ethernet adapter's (`adapter.*`), an iPhone's (`iphone_tether.*`); and HTTPS through the MPC's libcurl (`https.*`), for the manager. |
| `ui/` | The design system: tokens, the Rubik typeface, the components every page is built from. |
| `pages/` | One file per page: what it draws from a snapshot and what its pads, pots, wheel and soft keys do. |
| `shell/` | The control grammar and everything around the pages: printed buttons and their Shift jobs, Shift + pad (`shift_pad_jobs`), Pad Bank, mute mode, Note Repeat, the Seq layer (`seq_layer`), undo, the fader, takeover, lights, MIDI in and out, the card (`project_store`, `sample_library`, `card_access`), audio input and renders, and the snapshot handed to the screen. |
| `tools.*` | `--melodee-preview DIR [PAGE]`: draws named pages to PNG on a host. |

The design boards (`.local/melodee-design/`, not in git) are the reference
for every page; halve their sizes for device pixels. `ControlMap.dc.html`
there shows the panel as this file describes it.

## Threads and data

Each runtime hook runs on one thread ([APPS.md](../base/docs/APPS.md)); Melodee keeps
one owner per piece of state.

- **MIDI thread** owns the project and the interface state. Pads, buttons,
  pots, the wheel, the fader and external MIDI change them there. Every
  change that affects sound becomes a small `Command` pushed onto one
  single-producer queue to the audio thread. It runs at `SCHED_FIFO` 15
  (the base's, under the audio thread's 30), so a pad is read as it
  arrives. A note played by hand or by MIDI in carries its receive stamp
  (`Context::hit_ns`): it plays a block after the frame it came in at, at
  that frame (`EngineHost::send_at`), so two hits keep their spacing;
  status `melodee_timed` counts those on their frame, those that came
  after it, and the latest by (frames).
- **Audio thread** owns the engines and copies of the clips. Each block
  drains the queue (a timed note waits for its frame and splits the block
  there; what was sent after it waits behind it, and inside a block only
  notes and values are applied), advances the clock, plays the engines, mixes and
  effects the tracks, and decides which MIDI goes out at which frame. It
  never allocates, locks or waits: clips, samples, projects and track
  copies arrive whole by pointer and go back to be freed elsewhere.
- **Render workers** (`engine/render_pool.*`, three on the MPC's four
  cores, `$MELODEE_RENDER_THREADS` to choose) share the audio thread's
  block at its real-time priority. The audio thread first scenes the
  whole block (ticks, notes by hand at their frames, ratchets, Motion):
  what each track's engine is told past the block's first frame is kept
  with its frame. Then one run: a job a track, its engine over the whole
  block with those calls made at their frames, then its level, pan and
  chain (where plug-in effects sit), the heaviest of the last block first,
  and the Looper's four loops and their chains as one more job (they play
  what came in the block before). The audio thread sums the tracks and
  loops into the buses and master in order; a second run takes each bus's
  chain and Knob FX's apart; the master's follows here. A block sounds the
  same with workers or without, and as it did when every track was cut at
  every tick (tests check both sample for sample). The workers
  are woken as a block starts, wait awake only while it is sequenced and
  between its two runs, and sleep between blocks. Below 150 µs of track
  work a block they sleep throughout, as they do while one plug-in
  instance plays in two places at once. Kit tracks reach the stream pager
  under a short spin lock. A single plug-in still gets one core's share of
  a block: a 16 ms block from one cannot be split.
  `$MELODEE_RENDER_THREADS=pinned` keeps the audio thread on core 1, two
  workers on cores 2 and 3 and the rest of Melodee on core 0; by default
  every thread floats over the four (measured faster on the MPC).
  `--melodee-dsp-bench` plays a busy project as the audio thread would and
  prints block times and CPU, for comparing on the MPC.
- **Overload guard**: a block that took 85 % of its time or more makes the
  next lighter before one runs late: the busiest track (its engine and
  chain, last block) gives up its oldest voice, faded in tens of ms, and
  every engine's released voices end their tails as fast (a kit's pads
  let go are choked). Until the blocks come back under 70 % the tails stay
  short and no more voices go. Plug-ins have none to give.
- **Idle plug-ins sleep** (`plugin/idle_gate.h`): an instrument with no key
  held, the sustain pedal up and the song stopped (or its TRANSPORT off)
  is not run once its output has stayed under -100 dB for half a second;
  an effect sleeps once its input and output have, whether the song plays
  or not. Any MIDI for it, or sound into an effect, runs it again from that
  block. A Schwung module that plays a stream of its own (a source: Radio
  Garden) never sleeps while it is open. An effect stays awake after its last
  sound for the tail it reports, however long. One that cannot say its tail
  gets 2 minutes, so a loop or a delay feeding itself goes on with nothing
  played in, as long as it sounds at least that often: a VST2 that answers 0 (1 is no tail), a CLAP
  without the tail extension, every LV2 and every Schwung audio effect. One
  whose tail has no end (CLAP, VST3, or a VST2 that says 2147483647) never
  sleeps once it has had sound. A VST3's 0 is no tail. A sleeping plug-in's
  load shows 0.
- **Stop ends every plug-in tail**: Stop with the transport stopped, NOTES
  OFF there and MIDI Panic (also while the song plays) call
  `PluginRack::stop_tails()`. Whatever tail it reports, endless too, each
  plug-in effect fades out in its next block, is cleared of its loop, echoes
  or reverb, and sleeps until something comes in. The rack's thread does the
  clearing (a CLAP's own `reset()` runs on the audio thread, as CLAP has it),
  and what comes in meanwhile goes past the effect. A Schwung audio effect
  has no call to clear it: it falls silent and sleeps, and what it held goes
  on when sound next wakes it.
- **Screen thread** copies a `Snapshot` under a short lock shared with the
  MIDI thread, then draws without it.
- **Rack thread** (`plugin/plugin_rack.*`) opens and frees plug-ins: it
  copies one into RAM, opens it, and offers it to the audio thread by
  pointer, as samples go; the one it replaces comes back to be freed there.
  VST3 plug-ins are made on a JUCE message thread of the rack's own, and
  LV2 plug-ins too.
  CLAP plug-ins take every main-thread call (open, state, parameter
  text) from the rack's threads, one at a time, and their audio calls
  from whichever thread runs their block (`plugin/clap_instance.h`).
- **Service thread** does every file on the card (projects, sounds,
  settings, samples, takes, renders), the input routes and the speaker,
  the power key, and SD card access. It leaves the card alone while the
  card is mounted on a computer.

Wheel Push belongs to Melodee (`App::claims_wheel_push()`); the Exit sheet
(a short press of Power) saves and returns to the stock app through
`App::finished()`, or saves and asks systemd to power the MPC off (the
recovery script sees the system stopping and leaves the stock app off).
Crash, remote stop and the recovery service are the runtime's.

## The panel

Left column top to bottom, then right, as on the device (pad 1 is bottom
left). "Shift" is the job printed under the button; while Shift is held
the buttons with a Shift job glow and the knob strip shows the Shift + K
cards.

| Control | Press | With Shift |
| --- | --- | --- |
| Main volume | Master level, at once | |
| Sample | The SOUND hub (docs/HUBS_PLAN.md): Stage from any page; on Stage, B1's first page; it opens no other page. Held: after 0.3 s the track's pads (Pads on a kit, Keys otherwise) over the page, K1-K3 theirs, B1-B3 Stage's sections; on Step Edit and Roll the editor stays and the header names the held sound. Held + pad: that kit pad becomes the last pad, unheard. A hold released after 0.3 s with nothing used opens nothing | Input Config: Record, its inputs (R8-A; the stock profile its own page) |
| Seq | The SEQ hub (docs/HUBS_PLAN.md). Tap: the hub page last open on the track (Clips, Roll or Motion; Clips until another is opened) from anywhere; on a hub page home, Clips; on Step Edit back to the page under it. B1-B3 CLIPS, ROLL, MOTION on all three. Held, on any page: the Seq layer (Sequencing, below); after 0.3 s the Seq sheet | Step Edit, over the page in view; again back to it |
| Pad FX | Pad FX (the punches). Acts on its release: with Knob FX, in either order, the mixer (shell/mix_hub.h), and neither's own job | Flex Beat (at once) |
| Knob FX | Knob FX mode on (lit, its page) or off, on its release; with Pad FX, the mixer | FX Select: the effect chains, Track → Bus → Master (on the mixer, the channel in hand's; at once) |
| Shift | The second layer, held | |
| Pad Bank | Next bank of the kit, A–H round. Held: the pads are the tracks, a pad picks one (the screen stays the page's; Pad FX + Knob FX shows the tracks); −/+ or the wheel jump banks; B2 MOVE moves a track to another pad (one there trades places with it), B3 COPY (or Shift + Erase) copies one, B1 steps back; Erase + pad clears that track, asked first (sound, kit, clips; its mix strip stays; one undo). One job a tap, on release: no double tap. On Roll with a synth or MIDI track: the pads an octave up | Previous bank; on Roll the octave down |
| Fader | The pot turned last on the track (PIN keeps it) or a target the Fader page's wheel picks (and pins, issue 57), or the page's own job (Fader below); its light follows the value | |
| Erase | Held + pad, pot, step or fader: clear it (below). A tap on its own erases the page's selection (below); on Song, the clip under the cursor | Copy of what the page holds (below). With Pad Bank held, Erase + pad clears a track |
| Note Repeat | A tap latches, a hold lasts. Every pad held repeats together on each step; the arp is separate (Stage's ARP, Shift + K2). On Song, repeats the clip to the next marker | |
| Chop | Chop on the last pad's region; again back to Stage's TRIM. On Song, splits the clip at the cursor | Note On (the last pad plays while held), or One shot |
| Mute | Mute mode: a tap latches, a hold lasts | Unmute everything |
| Loop | On release, the last kit pad's loop on or off, lit while it loops (on Song, the clip's bars as the song loop). Held: the pads are the loop grid on any page while it is down (lit at once; half a second or a grid pad makes it a hold, and its release does nothing). With 16 Levels, pressed together in either order: the Looper from any page, and neither does its own job. No double tap | Reverse the last pad (on Chop, the slice in hand); held half a second: the Looper on or off (off asks first while a loop holds audio) |
| 16 Levels | A tap: the last pad (or a synth's last note) on all sixteen pads, again off; the page stays. Held: K1–K3 are its settings on any page (the type, then the two ends or the key's root and scale) and − / + its octave or Zones' page; let go after a hold, nothing. Of type Loop, the Looper. With Loop, pressed together in either order: the Looper, and no toggle | The type: Velocity, Filter (kits), Tune, Scale, Zones (an instrument's pad), Loop |
| Sample Select | Samples (the browser) on a kit, the plug-in picker on a PLUGIN track, Sounds elsewhere | Kit: Save Sample (asks for a name); on Samples, Save Bank. MIDI: Save sound. On Sounds: star |
| Tap Tempo | Tap the tempo; held half a second, the Tempo page | Metronome Off → On → Rec |
| Wheel | Moves the cursor or the value; turned while a pot was touched last with Shift, fine edit (on Roll: marks notes; the wheel alone walks each chord's notes, then a quarter step on or the next note between) | |
| Push | Opens or confirms | Back along the page stack (16 deep; on Song a marker, on Project up a folder) |
| − / + | Lists move as the wheel does; on play pages the octave (16 Levels held: its octave or Zones' page; on Roll the pitch: the chord at the cursor, then a semitone); Settings and Tempo the value; Song markers; Clips the track; sampler pages and Punch the bank | Undo / redo, on every page; Shift + − undoes as it is let go, and held 0.4 s opens the undo list |
| Sample Record | Record on a kit (there it ends the take and opens Stage's TRIM on the pad; B3 PRINT the PRINT sheet); on a PLUGIN, KEYGROUP or MIDI track Record too, the take becoming notes in a clip (Record to notes, below); with Seq held, the clip pads freeze or thaw | Audio Recall: the ring's last stretch (Recall length) onto the next empty pad; on a PLUGIN, KEYGROUP or MIDI track as notes into a clip |
| Seq Record | Stopped: arms (flashing), Play starts; playing: records at once; recording: stops recording, playback goes on | Recall (Capture): what every track played last into the clip it plays when empty, else its next empty clip, no page |
| Stop | Stop (on Record, ends the take) | All notes off |
| Play | Play from the start (on Song from the cursor); held while playing, Fill (FILL trig conditions play) | Continue from where it stopped or the wheel put it |
| B1–B3 | The page's soft keys, named above them; with Note Repeat on, its rate (on Stage only while Note Repeat is held; not on Song or the Looper) | Page jobs (Stage's TRIM on a kit, Chop) |
| K1–K3 | The cards above them; Knob FX mode takes them for its effect | The card's second parameter (cards with the Shift icon) |
| Pads | The page's job (most pages play the selected track) | The jobs printed under the pads |

### Shift + pads

As printed, on every page but the sample browser (where Shift + pad loads
the file under the cursor onto the next empty pad). `shell/shift_pad_jobs.cpp`
holds the table the dispatch and the lights share.

| Pad | Job | Pad | Job |
| --- | --- | --- | --- |
| 1 | Full Level (every hit at 127; again back) | 9 | Fader page |
| 2 | Half Seq | 10 | Rec Quantize: on / off (onto the clip's Q) |
| 3 | Double Seq | 11 | Resample (then a pad; on a plug-in or MIDI track AUTO SAMPLE) |
| 4 | Count-In on / off | 12 | Song |
| 5 | Compressor | 13 | Trim Sample |
| 6 | Half Speed | 14 | Time Correct |
| 7 | Double Speed | 15 | Warp: Time stretch or Pitch for the kit |
| 8 | Settings (seven doors; MIDI Config one of them) | 16 | Project |

Toggles (1, 4, 10) are kept in the settings file. While Shift is held the
pads light white, the panel's own: a toggle that is on Full, a job Dim, and
dark where the job would only answer with a notice (Half and Double Seq,
Half and Double Speed and Time Correct with no notes in the clip;
Resample off a kit, a plug-in or a MIDI track, Trim Sample and Warp off a kit or
on an instrument). The screen draws no
Shift layer, since the jobs are printed on the MPC: the page stays, and
the knob strip shows only the Shift + K cards.

### Lights

As on the stock MPC: a button is bright while in use (its page, Play while
playing, Seq Record recording, mute mode, Note Repeat on, Erase while
copying), faint where it does something on the page in view, dark where it
would do nothing (Chop needs a kit pad with a sample, Loop and Sample Record
a kit track, Erase something to clear). On the Name sheet only Erase, Play
and Stop glow; on the Exit sheet none; during SD card access only Play and
Stop. The bank lights show the kit's bank; the fader light shows its value
(brightest at the middle for pan and tune). The meters right of the screen
show the mix, left and right, before main volume; on Record and Input
Config, and while a take waits or runs, the input source instead (as on
the MPC), so Main Volume never starves them. They work as the stock MPC
Sample's: the five LEDs light past −24.1, −12.1, −6.1 and −3.1 dBFS
(yellow) and red only past −0.1 dBFS, the same for the mix and the input;
a level rises at once and falls 60 dB a second, and the LEDs read it every
50 ms. No LED is held.
`melodee_meter_db=` in `status` gives the levels shown.
`shell/button_jobs.cpp`, `shell/lights.cpp`, `shell/meter_lights.h`.

### Pad lights

The pads light as what a press does there: `pad_context()`
(`shell/pad_context.h`) picks the context in the order `Shell::hit()`
dispatches presses, and both switch on it, so a layer cannot get a job
without a light. `shell/pad_lights.cpp` has a function a context, in one
grammar (`shell/pad_light.h`):

- **Colour** says whose pad it is: the track's colour (a loop's on the
  Looper; a kit pad's own colour where it has one, Stage's COLOUR or its MPC
  kit's), white for the panel's own jobs and the pad in your hand, red for
  a loss or a recording (muted, about to be erased, the take). The
  sixteen track colours, the loops' and the submixes' are screen colours:
  they reach the LEDs with each channel squared, as a level is, and the
  brightest raised to full (`pad_light::led()`), so a pad lights as vivid
  as the screen draws it (Coral drives FF3A21, not a pale FF7A5C). An MPC
  kit's colours go to the LEDs as they came. A track's colour is its
  place's (track n the nth of the sixteen) until one is picked for it
  (issue 69: `Track::colour`, 1-16, saved in TCOL; the mixer's MENU
  TRACK COLOUR, shell/track_colours.h: the pads light the sixteen, a pad or
  the wheel picks, B1 BACK, B2 DEFAULT, B3 DONE or Push keeps it, one undo
  step). `ui::track_slot()` maps a track to its colour for the screen
  (`track_colour`, `knob_shade`), the LEDs (`pad_light::track`) and the Live
  Set export; a scene's colour and the MENU's groups are the sixteen
  themselves (`slot_colour`, `pad_light::colour_slot`). The same sheet
  (`ui.colour_seq`) sets the scene in hand's colour from Scenes'
  MENU COLOUR or Clips' SCENE COLOUR: B2 NONE, DONE one undo step
  (`Context::scene_colour_kept`). Moved, copied or
  cleared, a track keeps its colour.
- **Brightness** has five rungs: Off, Faint 0.25, Dim 0.4, Mid 0.65 and
  Full. The LEDs square a level before the 0–127 drive, so below about 0.2
  a colour falls apart; Faint is the lowest rung at which all sixteen track
  colours keep their hue.
- **Motion** is timing: a blink waits for a boundary (a clip or a track's
  next clip for the bar), a flare is a sound fading (a kit's voices, the
  clip at the playhead for synths and MIDI, a pad let go; a sound that
  stops, as a one-shot's end, fades as a pad let go does, over Settings'
  Pad fade), the
  Count-In pulses every pad white on its beats, the bar's first brighter.

| Context | The pads |
| --- | --- |
| A kit (play pages, the sample pages, the browser) | The selected pad Full (an empty one too), a sample Dim, empty dark, a muted pad Faint red; each flares as it sounds; held white, red while Seq Record writes it |
| A synth or MIDI track | The key's roots in the track's colour (Mid), its other notes white Dim, out of the key (chromatic) white Faint; a held chord's notes white Full. The key is the track's: the project's moved by its transpose. Record with a synth as the source shows its keys the same way |
| 16 Levels | Soft to loud (Velocity, Filter) Faint to Full; Scale the key's roots in the track's colour (Mid) from pad 1, its other notes white Dim; Tune the same, out of the key white Faint (a kit's sample as recorded counts as the root; a synth's pads by the note they play); Zones a pad holding a key in the track's colour Full, the rest dark; the pad hit last white as its sound fades |
| Tracks, Pad Bank held | Picked Full, heard Dim rising with the meter, muted Faint red, a clip change blinking for the bar; a solo white, the tracks it silences Faint; a track copy's source white, where it lands Faint (red where it replaces); a move's in their own colour, Dim where a track trades places |
| Mute mode | Muted Dim red, heard Mid (kit pads flaring), soloed white, silenced by a solo Faint |
| Song | The lane picked Full, a clip under the cursor Mid, clips elsewhere Dim, not in the song Faint |
| Seq held | The clip playing Full, queued blinking, with notes Dim, frozen white (Dim; playing Full); + Shift a column, white by how many tracks hold notes there; + Erase red; a copy's source white, where it lands Faint (red where it replaces); + Sample Record the clips to freeze white |
| PRINT sheet | Clips lit for printing Full, others with notes Faint; printing: done white, the one printing blinking white, waiting Dim |
| A deep-frozen track | Its own pads dark: they play nothing |
| Clips | As the Seq held pads: the selected track's clips of the bank in view as the cells show them |
| Step Edit, STEPS mode | The bar's steps by velocity (accent Full, 90 and up Mid, softer Dim, empty Faint), past the clip's end Faint while a step there would make it longer (else dark), the playhead white (red while recording); on a kit the last pad's lane |
| Step Edit, PLAY mode | The step's events by velocity, the chosen one white |
| Roll | The note in focus white, the cursor's step Full. A kit: its pads Dim in their own colours, an empty pad dark, a muted one red (issue 215). Else notes elsewhere Dim, none Faint |
| Motion on a kit | Pads with recorded motion Full, other pads Dim, the lane in hand's pad white |
| Chop | The slices, the one in hand Full, flaring as they play; Manual armed: pad 1 flashing red; cutting: the slices so far (the newest Full) and the next slice's pad flashing red, in its bank; + Erase the slices that would go Faint red |
| Record, Resample | The take's pad red (flashing while it waits), cuts white; Resample's empty pads pulse |
| Punch | A held punch white as deep as it is pressed, latched Full, waiting blinking; Erase held: the punches the clip keeps Dim red, the rest dark |
| Knob FX, Flex Beat, sidechain | On or playing Full, the rest Dim or Faint, empty dark |
| Shift held | The jobs white (above) |
| Erase held on a kit | Stopped: the pads that would empty Faint red; playing: the pads with notes Dim red, flaring as they play |
| Pad Bank + Erase held | The tracks Erase + pad would clear Faint red (a sound, or notes in its clips), empty ones dark |
| Shift + Erase on a kit | The pads that can be copied Dim; then the source white, where it lands Faint (red where it replaces) |
| Erase held on a synth's keys | The keys with notes in the clip Dim red, flaring as they play |
| Key or step copy | The keys (or Step Edit's steps in STEPS mode) with notes Dim; then the source white, where it lands Faint (red where it replaces) |
| Name sheet | Keys white Dim, delete red, 123 full while on, the key just typed bright for 0.6 s; pads 4 and 8 dark |
| A question, Exit | The pad the question is about flashing red, the rest dark; Exit all dark |

Pad colours at Vivid (issue 145, `pad_light.h` `vivid`) takes the white out of the track, loop and
submix colours; Grey and an MPC kit's own colours stay.
The Pad lights setting (Colour, White, Off) comes last. `status` reports each
lit pad's hue and rung (`melodee_pads=2:t4,9:r1`: pad 2 the track's colour
Full, pad 9 red Faint; hues t track, l loop, w white, r red, o orange).

### Light show

Sample + Mute turns the light show on or off (`shell/light_show.h`); while
it is on, Sample + Minus / Plus picks the style. The pads, buttons and pages
work as usual. SD card access still shows its own lights. The show is off
at startup.

Every style keeps time with the tempo (stopped: at the tempo, half as
bright) and changes colour every four bars. A pad press flashes that pad
white; a sound starting on a pad of the selected track's bank in view (the
scene, Note Repeat) flashes it more softly. Playing, the bank lights A-H
step through the bar in eighths, Play is lit and Tap Tempo flashes on the
beat; the meters show the mix.

| Style | Lights |
| --- | --- |
| Pulse | The whole panel on the beat, harder on beat 1; white / red buttons red on beat 1 |
| Sweep | A bar of light across the panel, left to right and back, one beat each way |
| Chase | One pad a sixteenth, pad 1 to 16 through the bar; the buttons round the panel in eighths |
| Ripple | Rings from each pad pressed, and from the middle on beat 1, across pads, buttons, fader and bank lights |
| Levels | Pads as a meter of the mix, scaled between the quietest and loudest of the last few seconds: columns 2 and 3 the left and right sides, 1 and 4 the same a moment later; a peak dot on each column; buttons up each side, bank lights as a bar |

## Pages

### Playing

- **Stage** (Sample): the selected track's quick pages. Every track gives
  **B1–B3** the same jobs (docs/HUBS_PLAN.md): B1 the source, B2 how it
  plays, B3 where it goes. Each holds a cycle of up to five pages (a MIDI
  track's B3 none: it does nothing): the lit one again
  steps to the next, another jumps to its first; the soft keys name each
  button's page, with a dot a page under a cycle, the one in view
  wider. Each track keeps its own button and page. The pads play the track (a kit's pad played is the pad
  edited), the **wheel** fine-edits the card touched last (ringed), **Push**
  moves to the next card (PRESETS: the whole list), Shift +
  Push is Back, −/+ the octave (a kit's bank; EDIT: the rows).
  - **A synth** (a PLUGIN track: Melodee Poly, PD and Chip are plug-ins,
    below, "Synths"): B1 **PRESETS → EDIT** (**PANEL → PRESETS → EDIT** for a plug-in that draws its own screen:
    its page first, docs/PLUGIN_SCREENS.md), B2 **ARP → CHORD → MIDI FX**, B3 **FX**. PRESETS: the plug-in's presets as a poster, the one
    playing large with the plug-in and its format under it and the ones
    before and after small in the corners, the header n / count; the wheel
    walks them, the one turned to loading 250 ms after the last turn
    (amber till then), Push opens the whole list (PRESETS, B1 back). K1–K3
    are the same three knobs on every plug-in, run on what it plays
    (`engine/macros.h`): **FILTER** (left low pass, right high pass, off in
    the middle, its resonance rising as it goes), **ECHO** (how much goes into
    a dotted-eighth echo on the song's tempo) and **SPACE** (how much goes into
    a reverb); the echo's repeats and the reverb's tail ring on when their knob
    is turned back. They are saved with the track and record as motion; Erase
    + pot sets one back to off. A plug-in with no presets: B1 says
    **PLUG-IN**, its face (name, format, the share of each block it takes).
    EDIT: its own values as a list (the wheel and −/+ the rows); picking a plug-in opens EDIT, then PANEL once it is
    open when it draws its own screen. On these three B1 pages Shift + B1-B3 are PLUG-INS, PRESETS and TRANSPORT. (MIX and
    SENDS are passed over since the mixer, docs/MIXER_PLAN.md step 6: the track's
    level, pan and sends are the mixer's.) ARP: mode (Up,
    Down, Up-down, Random, Order), rate 1/4 .. 1/32T, octaves, Shift + K1
    gate, Shift + K2 on or off, Shift + K3 hold; the header says whether it
    is on (Note Repeat is separate and does not turn it on); its picture is a keyboard along the foot with the keys
    held filled and the notes to come hanging over their keys, the next one
    white, joined in the order they play. CHORD: one pad a chord from the
    scale, K1 type (Triad, Dia 7, Sus2, Sus4, Power, Dia 9), K2 voicing
    (Close, Open, Drop 2, Spread), K3 inversion, Shift + K1 chords on or
    off, Shift + K3 hold; the chord the last pad played drawn with its notes
    on two octaves of keys. MIDI FX: a chain of up to four effects on the
    track's notes (Strum, Echo, Scale, Random, or a CLAP or 64-bit VST2
    plug-in), each with its own screen under the slots; clips are never
    changed. FX: the slot of the track's chain the cards edit
    (Push the next one; with none yet, Push opens the effect picker; Shift +
    Knob FX adds effects), all six slots drawn with their family glyphs.
  - **A kit**: Akai's pages on the last pad hit, B1 **TRIM →
    LAYERS → TUNE → AMP ENV** (LAYERS the pad's samples; on a pad holding an instrument **ZONES → TUNE → AMP ENV**), B2 **PLAY → COLOUR → FOLLOW → CLOUD → MIDI FX** (the whole kit's chain, on pads A01 to F12; no SCALE, no PITCH on ECHO, no OCTAVE and RANGE on RANDOM; a plug-in's notes 36 to 127 are those pads), B3 **MIX → SENDS → FX → FILTER →
    FILT ENV** (F4-B, 2026-12-09; SENDS the last pad's own four, K1 its send, no Shift row (the kit's own sends are the mixer's); the pads light by
    their send into the bus shown; FX the last pad's own chain, the PadFx page's (`stage_fx_chain()`), Push on + opening
    its picker there; the sampler pages keep their groups, without SENDS and FX): the pad's
    waveform with its volume on the left and pan on the right, chips for
    how it plays; TRIM draws its handles (Shift + K1–K3 zoom at each; Shift
    + B1 Loop Lock, Shift + B2 Normalize), the envelopes and the filter lie
    over the region. MIX: volume, kit volume, pan; Shift + K2 on AMP ENV and
    FILT ENV decay from start or end, Shift + K3 on TUNE # Beats, Shift + K2
    on PLAY Pad Link, Shift + K3 on PLAY the loop's seam crossfade. FOLLOW: on, mode (Beats, Tones, Tape), pitch; the
    project's beats drawn over the pad's region in amber (the bar's first
    brighter), as many as # Beats says or its length at the tempo, and the
    sample's own hits as dots above, each joined to the beat it is moved
    onto; Follow on or off is an LED in the header. COLOUR: the bank's pads as
    they sit, each filled with the colour it lights in, the last pad ringed; K1 and the wheel walk that pad's colour
    (`PadSound::colour`, `shell/pad_colour.h`): Track (0, the track's), the sixteen track colours by name, then Kit, the
    colour the pad's MPC kit brought, there to go back to after another is picked (`PadSound::kit_colour`). The Pads page draws each pad in its
    colour too; names, the header and the cards keep the track's. A colour is one undo step on the pad and is not heard, so a frozen track keeps its
    print. CLOUD
    (the selected pad as a grain cloud, each pad its own): K1 position, K2 grain size, K3
    density, Shift + K1 scan, Shift + K2 spread, Shift + K3 Cloud on or off,
    the place and grains drawn on the wave. FILTER: K1-K3 the pad's cutoff, resonance, type; Shift + K1-K3 (Full,
    not the stock app's Sample mode: `stage_kit_filter()`) the one filter after every pad, CUTOFF, RESO and TYPE
    LPF2 / BPF2 / HPF2 (KIT FILT before; values and sound unchanged), the header's pill KIT while Shift is held;
    the band draws both curves, the one the pots set solid, the other dashed. While the pad sounds each of its
    voices draws a head on the waveform (the four newest; the newest with
    its wake, older ones at half), a voice cut by Mono or a mute group fading
    out over 60 ms, and PLAY counts them ("3 VOICES"). PLAY (Full, not the stock app's Sample mode) gives the
    waveform two thirds of the picture and draws its three cards under it: VOICES one head (Mono) or four (Poly),
    MUTE GROUP the bank's pads as a 4 x 4 grid with the group's lit and the pad in hand white, OFFSET a sixteenth's
    ruler with its quarters and the offset marked. FOLLOW and CLOUD light B2's LED while on (no header pill; the
    stock app's Sample mode keeps the pills). Reversed, the head runs
    right to left; looping, a ghost stays a moment at the place it left, the
    loop flag lights as it goes round, and TRIM counts the passes. On CLOUD
    each grain of a held pad's cloud is a short pill in K2's shade from where
    it began to where it reads, at its window's strength, leaving a faint
    mark for 150 ms; the bars a grain covers lighten, and with Scan moving
    the cloud travels and GRAINS AROUND follows it (K1's line stays).
  - **A MIDI track**: B1 **DEVICE → PROGRAM → CC**, B2 **ARP → CHORD → MIDI FX**, B3 nothing (no audio). DEVICE
    (and Edit's DEVICE alike): the route, alive. The track, its port (the
    MIDI Out jack, a computer over USB-C, every USB device; amber when
    nothing is there) and the instrument as glyphs on one line, notes
    travelling along it as they go out, the instrument's name (the track's)
    under it, and the last four seconds of notes sent as a roll underneath;
    K1 port and K2 channel on the cards. PROGRAM:
    bank MSB, bank LSB and program (each Off until set), sent on a change
    and when the track loads; the picture is the 128 programs, sixteen a row, every eighth a shade up, the one
    sent lit in the track's colour (none lit for Off); the numbers are the cards'. CC: three controllers on K1–K3,
    each over its card as its General MIDI name (74 Brightness, 71 Resonance, 1 Mod wheel at first) and a fader of
    its level; the numbers are the cards'.
    Shift + K picks a controller's number; they go out on a turn and record
    as Motion. ARP and CHORD light B2's LED while on (no ✓ ON / OFF pill; the stock app's controls keep it).
  - **An empty track**: a carousel in two steps as on the MPC
    (`shell/new_track.h`), animated as the wheel moves: the types Drum,
    Keygroup, Plugin, MIDI; Push on Drum or MIDI opens its sources, B1 BACK
    goes back. Keygroup (Samples; B1 CANCEL at its top leaves the track
    empty) and Plugin (the plug-in picker on Melodee/Plugins; the track
    turns PLUGIN only once one is picked) are made at once. Drum: Card
    (Samples), Empty, Input (Sample Record). MIDI: Out jack / USB-C (first) /
    All USB. Making one is one undo step. No knob cards. Until the track is
    made the other buttons wait (Play, Stop, Tap Tempo, Pad Bank + pad and
    the MENU still work); B1 CANCEL on the types selects the nearest used
    track (none in a new project).
    Picked with a pad (the mixer, Pad Bank held, Song's lanes), the track goes
    back to that page once made.
- **Mixer** (Pad FX + Knob FX together; the MENU's MIXER; docs/MIXER_PLAN.md, pages/mixer_page.cpp): it opens on
  the strips, every channel of the row side by side from the left (16 tracks 20 px apart, the second row 22; number,
  stereo meter, level, M / S), the one in hand lit. + held: the card view, one channel at a time; − held: the strips
  again (kept until a restart; a tap of − / + acts as it is let go). Between them the strips slide and the one in
  hand grows into the card, its contents fading in (180 ms, eased out). The channel in hand is a card in the middle (its name on its colour, M and S, a stereo meter, its fader,
  its pan and one block), its neighbours narrow strips either side (number, meter, level). Pad Bank steps between two
  rows (shell/mixer_channels.h): the sixteen tracks, and the submixes S1-S8 (pads 1-8), buses A-D (9-12), the input
  (15) and the master (16); Basic has no submixes. Blocks: B1 **SENDS** (K1-K3 A-C; second row PAN, OUTPUT (master or
  a submix), SEND D), B1 again **FX** (the channel's chain in the card, the lit effect on K1-K3 as its FX page's
  cursor; Push edits it on its FX page, Push on the plus the picker and back, a Mute tap bypasses it, Erase removes
  it, Shift + Erase copies it), B2 **EQ** (nine bands as a curve over what the channel plays, three on K1-K3, B2
  again or + the next three), B3 **COMP** (amount, ratio, speed; key, mix, gain). A bus and the master: B1 FX alone;
  the input: B1 **INPUT** (trim, Input Config's monitor, takes dry or wet); the master: B3 the printed Compressor.
  The fader is the channel's level (a bus's return, the input's gain, the master's trim). The wheel and the pads pick
  the channel; −/+ move through the lit block (a row, a group of bands, an effect); Shift + Push names a track; Mute +
  pad mutes (Shift: solos) the row's channels; Erase + pad clears a track. Pads light in the channel's colour by its
  meter. Shift + Knob FX opens the channel's full FX page; B1 MIXER comes back to it.
- **Track speed** (Clips, Shift + K3): ×1/64, ×1/32, ×1/16, ×1/8, ×¼, ×½, ×¾, ×1, ×1½, ×2, ×4: the track's
  clips play that much faster or slower against the tempo, their notes and motion as written, ×1½ turning
  sixteenths into sixteenth triplets; Clips' header and track list name it; kept in TSP2 (and TSPD, the five older
  builds read). CPU and the selected track's share are on the MENU's header.
- **Track direction** (Clips, Shift + Loop): FWD, REV or RND, the steps of Q played forward, backward or shuffled
  each pass (every step once, the same orders from the top); notes keep their place in their step; Motion follows;
  kept in TDIR (core model/step_order.h).
- **Step SOUND** (Step Edit's B1 SOUND on a kit or keygroup; Elektron's sample lock): K1 any sample on a kit or
  keygroup pad of the project played through the step's pad, K2 SLICE (PAD, a slice, RND), K3 PLAY (PAD, FWD, REV,
  RND); Erase + knob back to PAD; Sample Select with a step held puts the sounds on the pads (−/+ the track, Pad Bank
  the bank, the wheel the next sound, B1 CLEAR, B2 SLICES). Kept in ESMP (the sample), SLCE (255: RND) and the
  note's flags (bits 4-5: PLAY).
- **Keys** (Sample held on a synth): the sixteen pads fill the
  picture, each its note large and its degree in the scale small, the roots
  filled in the track's colour, the pad played white; the key and scale are
  the header's chip, the octave beside it. K1 root, K2 scale, K3 layout;
  octave on −/+; Shift + K3 transposes the pads −12..+12 (kept with the
  track). Push opens Edit. The layout is each track's own; the key is the
  project's.
- **Prog** (K3's last layout, model/progression.h): each pad plays one chord
  of the track's progression, an MPC 3 `.progression` file (JSON; read and
  written by shell/progression_file.cpp), 48 chords at most on banks A–C
  (Pad Bank, bank lights). Pads show the chord's short name (C#m9; a slash
  bass on a second line), the file's Root chord in the track's colour, a pad
  with no chord dark. The encoder walks the card's progressions
  (Melodee/Progressions, Progressions, Melodee/Samples/Expansions, Samples/Expansions, each with its
  subfolders four deep, issue 65) and shows the
  name large for 1.5 s; 16 Levels FILE shows them a folder at a time
  (shell/progression_tree.h): the folder's folders first, then its files;
  B3 OPEN or Push opens a folder, B1 BACK goes up one (at the top it
  closes), B3 PICK or Push puts a file on the track; Melodee/Progressions'
  own files and folders sit at the top, beside Progressions and Expansions; K1 KEY moves every chord (−6..+5 semitones, names
  follow), K2 VOICING File / Close / Open / Spread, −/+ the octave (OCT 2
  plays the file's notes). A chord holds up to eight notes
  (`notes_per_step`). Storing: on Scale, Chromatic or Chords with pads held,
  B2 STORE takes the held keys, turns the layout to Prog and the next pad
  takes them (B1 BACK cancels); the progression is saved as
  Melodee/Progressions/<file>.progression (a new one Mine N). The project
  keeps each track's progression, key and voicing (PROG section).
- **Drums** (K3's last layout): a drum plug-in's or MIDI drum machine's pads
  play as a kit's, notes 36 up whatever the key, octave or transpose: pad 1
  of bank A is 36 (the MPC's and Ableton's drum-rack notes), pad n of the
  bank in view 36 + 16 × bank + n, banks A–D (to 99) on Pad Bank or −/+, lit
  on the bank lights. The chip says DRUMS, the pill the bank; each pad
  names the plug-in's voice there (else its note), a pad with no voice
  dark, the drum hit last in the track's colour, and the pads light the
  same. Step Edit's STEPS mode works one drum's lane at a time as on a kit (the drum hit
  last); Roll draws pad lanes; chords play the pad's note alone; 16 Levels
  is Velocity alone (another pitch would be another drum); the variations
  that move octaves are left out, as on a kit.
- **Pads** (Sample held on a kit): the bank as the pads sit, each
  pad drawing its own waveform from start to end, so a kit is known by its
  shapes; a pad that sounds lights and a head runs through it, the pad in
  hand (filled) and the bank are named in the header; K1 pitch, K2 level, K3 pan;
  Shift held, the header's BANK pill names the project's key instead (D3: no Shift row; the key is set on Keys
  and 16 Levels SCALE); Push opens the map of the
  sample pages.
- **Sounds** (Sample Select on a MIDI track): the factory sounds and one's
  own for the engine, names in Title Case, the loaded one with a check at
  its right edge; K1 jumps (as on every list), the wheel walks, Push loads;
  as the sample browser's list, it leads with STARRED (Shift + Sample Select
  stars) and RECENT, which Push opens and B1 BACK leaves (no soft-key
  filters; simplify (b) step 8). A synth's sounds are
  its plug-in's own presets (Stage's PRESETS, below, "Plug-ins").
- **Edit** (a MIDI track's Stage B3 EDIT; a PLUGIN track's parameters are Stage's B1 EDIT): the engine's pages: a MIDI track's DEVICE and
  PROGRAM. No title
  row: the page is the header's chip, and its curve fills the picture with
  every parameter named at the point it moves, in its knob's colour while
  on the row the pots hold, dim otherwise; the rest are listed small at the
  top left. B1 and B3 name the pages either side with chevrons (with two
  pages, a MIDI track's, B3 alone goes to the other); **B2 MAP**
  (its dots the page in view) opens the page map (wheel, Push jumps, B2 or
  Shift + Push closes).
- **16 Levels**: on a kit the last pad on all sixteen pads, on a synth its
  last note. It has no page: a tap turns it on or off where you are (the
  notice names the type), and while it is held K1–K3 show its cards over
  the page (`levels_held_cards()`, shell/sample_mode.h) and − / + move its
  octave or Zones' page; a hold, a pot or − / + leaves the release doing
  nothing. Melodee's Scale first (a new track's type), Tune (semitones),
  Zones (a kit pad holding an instrument), Velocity, Filter (kit pads: the
  cutoff). **K1** (LEVELS) the type. **Zones**: the keys the instrument's zones
  sound on when pressed (a release sample's not), lowest on pad 1, each pad
  one key at its real pitch, its velocity layers and round robins by the
  hit; pads past the last key are dark and silent; more than 16 keys make
  pages (up to six), − / + walk them, the picture a block a pad holding a
  key with the page's first and last key under it and the page number; no
  K2 / K3 (`levels_of()`, `SampleRef::keys`). On an instrument whose zones
  each sit on a key of their own (two keys or more: a drum or percussion
  layout, `SampleRef::one_key_zones`), 16 Levels opens in Zones where the
  track had Scale or Tune, which would play its hits from other keys
  (`levels_opening()`); Velocity and Filter stay. **Scale**:
  **K2** the root, **K3** the scale (the project's key, as on Keys), pad 1
  the root and each pad the next note of the scale up, no repeats: a synth
  plays those notes in the track's octave; a kit's sample counts as its
  note (`SampleRef::root`; a C when it has none), moved the nearest way to
  the root (Shift + K1, the pad's own pitch, tunes it further). The others: **K2** pad 1's end, **K3** pad
  16's, the pads between evenly from one to the other, kept for each type
  with the track (sixteen levels between 40 and 127, a filter sweep over an
  octave; at first Velocity 8–127, Tune −3 to +12 with the original on pad
  4, Filter 0–100). The pad's own pitch, volume and pan are on Pads.
  Seq Record keeps a Filter pad's cutoff with each note it writes (roadmap
  P3, the file's `LVCF`), so the clip plays that note at that cutoff
  (the pad's filter, Classic where it has none), as it was heard.
  Shift + 16 Levels goes round the types too. The pad lights show the
  levels, and so does Pads while 16 Levels is on (not the stock app's 16 Levels, not Zones or Chords): Velocity
  and Filter cells a ramp fill with the value, Tune the signed semitones (+3 st), Scale the note name (from the
  sample root), the cell last hit lit. − / + (16 Levels held) move Scale an octave (a synth's pads with
  the track; a kit three down to five up, kept with the track), and a
  kit's Tune too.
  On a kit pad (no arp), a MIDI keyboard plays that pad on every key
  (`levels_key()`, shell/midi_route.h), whatever the type: key 60 a sample
  as a C (one with a note: each key that note), the pad's Semi kept; an
  instrument key 60 the pad as its pads play it, its Semi kept too (issue
  43), and under Zones at its real pitch, its Semi undone, as Zones' pads.
  The keyboard's velocity plays as it comes.
- **Note Repeat** stays on the page: while on, B1–B3 are 1/8, 1/16, 1/32
  (Shift: their triplets); the lit B1 again is 1/4, the lit B3 again 1/64
  (dots under them), and back; straight rates swing with the project. It is
  the track's arp; a kit repeats the held pad. The repeats play as hard as
  the pad is pressed (its pressure, once it reports one; with Full Level at
  127), as on the MPC; under Seq Record each repeat is written as a note
  where it fell, as long as the arp held it (the press itself is not, as it
  is not heard).
- **Tempo** (hold Tap Tempo): K1 tempo, K2 swing, K3 click level, the project's key in the header (D3:
  set on Keys and 16 Levels SCALE, no Shift row here; a long key and project name: the name gives way); B1 halves,
  B3 doubles, B2 CLICK the metronome Off / On / Rec (its LED green on,
  amber on Rec); the wheel by 0.1, −/+ by 1. A tempo change is one undo
  step: K1's or the wheel's turns until a press or two seconds still, each
  press of B1, B3, −/+ or Tap Tempo, Push's BPM per clip. With BPM per clip a
  tap says the clip and its BPM (issue 214). The picture is a ring that
  beats: sixteen marks for the sixteenths, the swung ones off their places,
  an arc sweeping the bar as it plays, the tempo in the middle.

### Looper

Four tempo-synced audio loops on tracks of their own, **L1–L4**, there while
the Looper is on ([LOOPER.md](LOOPER.md) has the design). Each loop track has
a mix strip (level, pan, mute, solo, send and bus) and a chain of six.

- **Looper** (Loop and 16 Levels pressed together, in
  either order, from any page, or the MENU's pad 12): off, it asks first
  (B3 or Push turns it on: 45 MB a loop, made in the background). **B1 LOOPS**:
  four rings, a loop each: its waveform bent round from twelve o'clock, a
  hand sweeping where it plays (in sync, the hands point the same way); red
  while recording (what is recorded so far), amber overdubbing, its colour
  playing, grey stopped, a broken amber ring while armed. Under each its
  state as a word (ARM, REC, DUB, PLAY, STOP, FIT; a change waiting blinks)
  and its length (a loop at another tempo shows the tempo it was recorded
  at, amber); K1 the loop,
  K2 its length (Free, 1, 2, 4, 8, 16, 32, 64, 128 bars; before a take), K3 its level;
  Shift + K1 feedback, Shift + K2 Quantize (Bar, Beat, Off), Shift + K3 After
  take (Play, Overdub, Stop). **B2 MIX**: L1–L4 as strips; K1 level, K2 pan,
  K3 send, Shift + K3 the bus. **B3 MORE**: the loop's sheet, one screen,
  no list: three panels as the keys sit, under B1 the loop itself (its ring,
  state and length), under B2 and B3 their jobs. **B1** BACK, **B2** COMMIT
  (the loop onto the kit's next empty pad, or on an audio track into the
  clip in hand as its take; the panel names it), **B3**
  PLAY or STOP on the next boundary (a change waiting: CANCEL); with Shift
  held **B1** CLEAR (asks), **B2** + NOTE (commit and a note at bar 1, the
  loop stopped), **B3** STOP at once (a take closes on its whole bars) or
  PLAY at once. A key that would do nothing is dim. **K1** SOURCE (Input,
  the tracks there are, the other loops, Mix, the hardware inputs that do
  not clash; between takes), **K2** length, **K3** level; Shift + K1–K3 as
  on LOOPS. It stays open after its jobs. Undo / redo of the last overdub is
  pads 5–8, Looper off Shift + Loop held. The wheel and −/+ pick the loop,
  on the sheet too. **Push**: record → close → overdub ⇄ play, the sheet
  open or not; on a loop at another tempo it first fits it (Push again
  cancels), then overdubs. Shift + Knob FX opens the loop track's chain
  (B1 back to the Looper).
- **Pads** on the Looper: a column a loop. 13–16 record / overdub / play (as
  Push), 9–12 play or stop on the next boundary (again cancels; Shift: at
  once), 5–8 undo then redo, 1–4 held 0.6 s clear. Lights: red recording
  (blinking armed), orange overdubbing; the loop's colour playing, brighter
  on the beat, white on the bar; white for undo, dim for redo; red filling
  while a clear is held. Mute mode: a column mutes its loop track, Shift solos.
- **Sources**: Input (Input Config's source after its gain), a track after
  its chain, another loop's track, or Mix (as Resample hears it: overdubbing
  from Mix replaces, a bounce). Each arrives a block late, Input a converter
  round trip more (`melodee-looper latency`); the loop writes it that far
  behind its play head.
- **Transport**: Play lines every loop up with bar 1 and starts armed takes
  on its downbeat (with Count-In, after the count); Stop closes takes, ends
  overdubs and holds the loops silent. The metronome's Rec setting clicks
  while a loop records. `melodee-looper transport free` keeps time while
  stopped.
- **Tempo**: a loop keeps its pitch and stays on the beat at any tempo (a
  WSOLA stretch on the audio thread); Fit renders it at the tempo now on the
  service thread.
- **Kept**: with the project, as `<project> Loops/Loop N.wav` beside its
  file (hidden on Project, and moved, renamed, duplicated and deleted with
  it); a loop saved stopped comes back stopped. **Commit to pad** (a kit
  track selected): `Melodee/Samples/Looper/L<n> Loop m.wav` onto the kit's next empty
  pad, one undo; + note writes a note at bar 1 as long as the loop (the
  clip made long enough) and stops the loop. **Commit to a take** (an
  audio track selected, the project saved): the loop as the track's next
  `Take NNN.wav` into the clip in hand, one undo; the clip takes the
  loop's whole bars, WARP off, BPM the loop's tempo; the loop plays on.

### Sequencing

The clock runs at 960 ticks a quarter, as on the MPC. Projects saved at
96 ticks a quarter load with every tick ten times. A clip is a list of note events
(tick, length, key, velocity, chance, accent / slide / tie, a ratchet) up
to 128 bars of the project's time signature; its **Q** (1/4 .. 1/64 with
triplets) is only the grid. Swing (50–75 %) stretches the first sixteenth
of each eighth.

**Free length** (shell/free_length.h): an empty clip is Free until a
take or a length set by hand (K1 or Shift + K1, Half / Double Seq, a launch
that gives it the playing clip's length, an MPC or MIDI file import).
K1 shows Free below 1 bar. A Seq Record take on a Free clip with no
notes on another track in its scene grows it a bar at a time: the bar
playing and the next are always in it, and the audio thread counts it from
the bar the take began in (Rebase). The take ends at the end of the bar
playing; in the first eighth of a bar after the first, at that bar line,
with what was played since moved to the top. With notes on another track in
its scene, the take gets the longest of those lengths and counts with
that track; with Free picked by hand on it (K1 below 1 bar,
`Pattern::free_alone`, issue 204) it grows as on its own, and a launch
leaves it Free. Nothing taken: Free again. Not while the song plays; 128 bars
at most. An audio track's take on an empty Free clip (D13-B) grows it the
same way, counted from the clip's top where the take begins; Seq Record
off or Stop closes it by the same rule, and the engine ends the take where
the clip goes back to its top (a take closed in a bar's first eighth
plays to that bar line; the rest stays in its file). A clip with a
length set or a take records one pass. Files leave out an empty Free clip of a 4/4 bar, as before, and
mark any other with FREE after its EVNT (and FALN, picked by hand); an EVNT without FREE loads fixed.

A **ratchet** plays a note as 1–8 hits spread evenly over its length, each
on its own frame and held as a note of that length would be; the chance is
rolled once for all of them, an accent lifts every one. Its **ramp**
(−100..100 %) sets the last hit's velocity against the note's, the hits
between going evenly; on a kit pad a **pitch ramp** (−24..24 semitones)
does the same to its tune. Slide and Tie wait for a note of one hit. The
editors' TRIG row holds them: B1's TRIG set on Step Edit (ROLL again on
Roll, or TRIG CARDS on its MENU HERE; B2 then reads TRIG) turns the cards
to K1 the hits, K2 the ramp, Shift + K2 the pitch ramp (a kit); again, back. Files keep them in RTCH.

A **trig condition** (the TRIG row's K3, beside the chance on K3 of the
main row) picks the passes a note plays on: ALWAYS, n:m (the n-th of every
m passes, 1:2 .. 8:8), FILL / NOT FILL (Play held while playing is Fill),
FIRST / NOT FIRST (the first pass since the clip began: launched, Play,
or its clip), PRE / NOT PRE (the last note weighed before it on its lane
played, or not: a kit's pad, else the track), NEI / NOT NEI (the same of
the lane before: a kit's pad below, else the track before; nothing weighed
there yet counts as played). A note is weighed when it has a condition of
its own (not PRE or NEI) or a chance; the chance is rolled after the
condition. Step Edit rings a step's foot and Roll a note's end when it has
one; files keep them in COND. `status`: `melodee_trigs` (let through /
held back), `melodee_fill`, `melodee_hits` (ratchets' hits after their
first).

Seq has three levels and a layer (`shell/seq_layer.h`): **tap to look,
hold to steer, Shift + Seq to zoom in**.

- A **tap** of Seq opens the selected track's hub page from any page: the
  one last open on that track (Clips, Roll or Motion), Clips until
  another is opened. On a hub page it goes home, Clips; on Step Edit
  back to the page under it. B1–B3 on all three are CLIPS, ROLL,
  MOTION, each with a dot a page (`shell/key_marks.h`
  `seq_row()`); B2 reads TRIG while Roll is left on its TRIG cards
  (`UiState::trig_cards`). Song is Shift + Pad 12, as printed; again on
  Song closes it (Song keeps its own keys).
- **Seq held**, on any page, is the Seq layer. A track has 128
  clips, eight banks of sixteen (A–H, as the MPC's 128 sequences). The
  pads light at once as the track's clips in the bank in view (playing
  bright, queued blinking, with notes faint, empty dark) and the bank
  lights show that bank; after 0.3 s the **Seq sheet** shows them as the
  pads sit and beside them the tempo: the cells say what plays (lit), what
  waits (blinking) and a chain's order (each chained pad carries its place);
  under the tempo only what the cells cannot say, NOW OFF for a track off in
  the scene in hand and OWN for a track on a clip of its own. Let go within 0.3 s with
  nothing touched: a tap. While held:
  - a pad launches that clip of the selected track (on its bar, Launch;
    stopped, at once); an empty one starts as long as the one playing. More pads
    tapped in the same hold make a **clip chain** (up to eight): each
    clip plays once through and the next starts at its end, round
    again, a song for one track without Song (kept in the project, CHAN). A
    single tap, or a clip launched any other way, ends it. Shift + pad
    launches that **scene** on every used track, with the scene's
    tempo; while Shift is held the pads and the sheet show the scenes,
    and Shift + pads after the first chain the scenes. Hold a pad
    and tap another to copy. Erase + pad asks,
    then clears that clip, its notes and its Motion (one undo). Shift + Erase starts a clip
    copy: the clip, then where (on this or another track; the pads stay
    clips until it ends).
  - Pad Bank the next bank of clips (Shift: the previous); the pads,
    the sheet and Clips show it. It
    follows the selected track's clip again whenever that changes. Hold
    a pad, step the bank, tap a pad: a copy across banks.
  - −/+ the previous / next clip, across the banks; the wheel the tempo (Push: whole BPM
    or tenths); K1–K3 the clip's length, Q and swing (Shift: the length
    in sixteenths 1–64, time signature, metronome level), over Knob FX's.
  - B1–B3 open Scenes, Roll and Motion (the sheet stays away until Seq is
    let go); Seq Record starts a new take in the next empty clip, armed
    (playing: recording at once). Other buttons keep their jobs.
- **Clips** (B1 again on Scenes, Seq's home): the selected
  track's sixteen clips of the bank in view, drawn as the pads sit (pad
  1 bottom left, pad 13 top left), so a cell is the pad that launches it.
  Each cell: the clip number, ▶ while it plays, NEXT (a blinking ring)
  while it waits for its bar, tinted when it has notes, an arrow for a
  follow action, a dot for a scene with a tempo of its own, and a
  small dot for each other track in view (a ring: that track has notes in
  this clip; filled: it plays it). Right: the eight tracks in view, each
  with ▶ and the clip it plays and a progress bar (– when nothing
  plays). The pads light as the cells. A pad launches the selected track's
  clip (on its bar, Launch; stopped, at once); hold a pad and tap another to
  copy; Erase + pad asks, then clears it; Shift + pad keeps the printed
  Shift jobs. Pad Bank steps the bank A–H (the bank lights show it), as
  Seq held + Pad Bank. Minus / Plus move the track. K1 length (Free, 1 ..
  16 bars, 24, 32, 48, 64, 96, 128, issue 52; Shift: any count), K2 Q (Shift: time signature, 1/4 .. 15/16),
  K3 swing (Shift: metronome level). The wheel selects the track; the
  selected track's clip is the scene in view (cell n is also scene n),
  and Push launches it.
  Shift + wheel moves the playhead by Q; stopped, that is where Shift +
  Play continues (the selected track's place in its clip, at its own
  speed too). The header chip shows SCENE <n> and the scene's name, then
  Rec Quantize when there is room. BPM per clip (each
  clip number its own tempo, the one launched last leading) or one for
  the project: Push on the Tempo page. Shift + B1 SCENE and Shift + B2
  FOLLOW turn the cards to the scene and the follow action; again (or B1
  CLIPS) back to the clip cards. Shift + B3 VARY opens the
  variation sheet: Thinner (the weakest notes by where they fall in the
  bar and how hard), Busier (a kit: softer hits beside a lane's; a line:
  passing notes in the project's key), Humanised, Reversed, Octave up and
  down (not on a kit), as a card sheet with the knob strip kept in view and
  its title the clip it makes (Into A3); the wheel picks, K1 the amount of the first three,
  B3 DO IT or Push makes it into the next empty clip, which plays from
  the next bar (one undo); B1 BACK.
- **Scenes setting** (Settings > SEQ > Scenes, `Settings::sequences`, key `sequences`, Off by default): Off is
  clips only. `sequences_on()` (shell/sequences.h; always on for the stock sequencer) gates Context::keep and
  keep_mute (nothing kept), launch_scene (a notice), pad_launches_sequence (Shift + pad in the Seq hold is a
  clip), own_pattern (no ≠), seq_home() (Clips; Context::open turns Scenes into Clips), and on Clips the
  SCENE n chip, the S1 S2 cell marks, B1's two-page dots, Shift + B1 SCENE and Push's relaunch. The SEQL links stay
  in the file. The Scenes lesson turns it On.
- **Scenes** (roadmap P5, scene links): a scene keeps a clip, or off, for each track
  (Track::in_scene, model/scene_links.h), with a name and a tempo of its own. A clip launched by
  hand (Clips, Seq held, Recall, VARY, TO PADS, a Remote clip CC) is kept in the scene in
  hand (Project::scene, the one launched last); on the first pick in a scene that keeps nothing,
  every used track keeps what it is on (off when stopped). Launching a scene queues each track's
  kept clip for its bar (Launch; stopped, at once), stops a track kept off, and leaves a track it
  keeps nothing for playing; follow actions, chains, Song and Program Change keep nothing. Seq +
  Stop keeps the selected track off. Push on Clips launches the scene in hand again; its
  tempo takes over on that bar, or with its clips when Stop comes first (with BPM per clip
  on, a clip's own still leads). Shift + B1 SCENE: K1 sets the scene's tempo (below 30
  BPM: None), Push names it (the ready names are the markers'). Files keep scenes in SCNE and
  the links, the tracks off and the scene in hand in SEQL; a file without SEQL keeps clip n
  on every used track in each scene with notes, a name, tempo or colour.
- **Follow actions** (Clips' Shift + B2 FOLLOW cards): what the selected track's clip
  does once it has played a while, as melodee-ios's clips. K1 FOLLOW Next,
  Previous (round the track's clips with notes, and its empty clips that
  have a follow action of their own: silent for their time), Any (another
  of those at random), Again (from its top), Stop (the track silent until a launch or
  Play); K2 AFTER 1-64 bars or 1-64 plays of itself (at its track's
  speed); K3 CHANCE, the first action's odds; Shift + K1 OR, the second,
  on the odds the first leaves (with none, the clip plays on another
  stretch and the dice roll again). The audio thread brings it on the tick
  it is due, so a clip of 1.5 bars followed after a play changes there,
  not on a bar line. A launch waiting for its bar comes first; in the song
  none come. A track playing a **clip chain** plays the chain: its
  clips' follow actions wait while it is chained (the chain is the
  order asked for). Push puts the follow action on every track's
  clip with notes in its column, and on the empty ones the scene in hand
  keeps (one undo); each turn is one undo of
  the clip. Files keep them in FOLW. `status`: `melodee_follows`,
  `melodee_stopped`.
- **Seq Record**: arm and Play, or record at once; again stops recording.
  **Count-In** plays a bar of clicks first. Notes keep the tick and length
  they were heard at (the pad's stamp less the output latency, to the
  nearest tick, not where the playhead has got to by the time the MIDI
  thread sees it); with **Rec Quantize** on they land on the clip's Q (a note
  moved ahead of the playhead is not played twice). A pad hit in the
  count-in's last sixteenth goes on the take's first tick. Shift + Pad 10
  turns Rec Quantize on or off in one press, as on the MPC (also Settings'
  SEQ door, Rec quantize), kept with Melodee's settings; on, notes land on
  the clip's Q, as the MPC's Rec Quantize uses its Q. Clips' header
  shows it (a magnet, ON or OFF). Overdub. A take is one undo.
  While the song plays, a clip launched is placed in the song.
- **Step Edit** (Shift + Seq, over the page in view): the step editor. A
  caret stands on a step of Q (shared with Roll); the wheel moves it
  through every bar. The screen draws the caret's bar as a drum machine
  draws a bar: sixteen columns in four beats, each stacking its notes by
  pitch, taller for harder hits (a ratchet as its hits side by side, each
  as tall as it plays), a dot over it for an accent, an arc under it for a
  tie, a slide sign, a square for a lock, a ring for a condition, the
  playhead tick, the caret's column amber with its mark, the clip's bars
  as blocks at the foot, and a panel with the pads held (else what the step
  holds) and the step the caret goes to. Header chip STEP n · BAR b. Shift
  + B1 PADS switches the pads between two modes (its LED lit: STEPS).
  - **PLAY** (the default, step entry): play a pad or a chord and it is
    written at the caret, heard as it goes in, and when the pads let go
    the caret moves on; B2 REST moves it on without writing, B3 ERASE
    steps back and takes that step out. K1–K3 are what a pad writes: its
    length in steps, velocity (Played: as hit) and chance. A chord on a
    step is one undo. Erase + pad asks, then erases that pad's events.
  - **STEPS**: the pads are the sixteen steps of the caret's bar for one
    sound (header chip STEPS · the sound): on a kit or Drums track the last
    pad (Sample held + pad picks another), the lane's notes alone (Roll
    edits the whole kit); on a synth the last note. A tap sets or clears
    the step; the pads light the bar's steps. K1–K3 the step's length,
    velocity and chance; on a kit Shift + K1 is the lane's own **length**
    (LANE: 1 step to the clip's, All): a shorter lane loops on its own
    from where the clip began, polymeter inside the kit, and counts its
    own passes for trig conditions; the bar darkens what lies past it, its
    playhead goes round with it and the header names it (LANE 6). Seq
    Record and Note Repeat write a lane's notes where the lane plays
    them, Time Correct moves them round the lane's own length, and a
    note past the lane's end stays unheard with a feel on too. Files
    keep lanes in LANE. **Held, a step is locked**: while a pad is down
    the cards are three lanes (`lock_lanes()`: those holding motion, a kit's
    the last pad's, then its tune, level and pan or the favourites), each showing its lock on
    that step (else the track's own value), and a turn writes a lock
    there, for as long as the step's longest note on its lane (a step at
    least); a locked step has a square at its top; Erase + that pot takes
    the lane's lock out, the notes kept ("<lane> lock" with the bin, in the
    hold's undo step; "No <lane> lock" where none). The wheel changes a
    held step's pitch (a kit: moves the note to the next pad, the lane with
    it). Erase + pad clears the step.
  B1 steps through the card sets: NOTE, LOCK (the Motion lanes locked on
  the caret's step; Erase + pot takes one out), TRIG (ratchet, ramp, condition; Shift + K2 a kit
  pad's pitch ramp), and on a kit or Drums lane EUCLID: K1 hits, K2 steps
  (1–64), K3 rotation, Shift + K1 the lane length; each turn lays that
  rhythm on the lane at once as notes a step of Q each (its old notes go,
  one undo), the lane looping over its steps on its own; the header names
  it (E(5,8)) and EUCL keeps it with the clip. Shift + B2 TIE ties the
  caret's notes into the next step (again: untie). Shift + B3 INSERT puts
  an empty step at the caret and moves the rest later (the last step's
  notes fall off the end). Otherwise Shift + K1 the clip's length,
  Shift + K2 Q, Shift + K3 the time signature; −/+ the octave (a kit's
  bank). Push, Seq or Shift + Seq go back to the page under it.
  Spare steps (shell/spare_bar.h): past the last step the caret walks on
  into the rest of the last 16-step page, or the next page when that one is
  full (UiState::spare_step; step_cursor stays on the last step, so every
  reader of it sees a real step). They draw as outlines, the header says
  NEW BAR, and a + over an arrow at the right edge (amber in them) shows
  while the caret is on the last page and the clip can grow. A step
  written there (a pad in either mode, MIDI in) makes the clip long
  enough to hold it, to the end of its bar (128 bars at most), in the same
  undo; Free ends. Empty, nothing changes; past them the caret goes to step
  1. There the selection, TIE, INSERT, Erase and the step's cards see no
  step.
- **Roll** (B2): the clip's notes, each at its own tick for its own length, over bar
  lines, any number to a step. The cursor is a place and a pitch: the
  wheel goes through the notes starting there one by one, then on to the
  next place, a quarter of a step of Q on or where a note starts in
  between (low to high going on, high to low going back; a place without
  notes is one detent and keeps the pitch; turned fast, a detent crosses
  several places without notes and halts on the first with one; the
  cursor's quarter is drawn brighter in its step's column), −/+ walk the chord there and then a
  semitone; Shift + wheel marks notes one by one along the same walk
  (header n SEL, marked notes outlined). With Shift let go the marked notes
  take the controls: the wheel moves them a step of Q (hopping over notes
  in the way), Shift + wheel moves them a row, Erase deletes them, Mute
  mutes them (drawn hollow; kept but not played or exported; Mute again
  plays them), Note Repeat steps their ratchet 2, 3, 4, 6, 8, off, and
  K1 and K3 set length and chance on all of them, K2 moves their
  velocities together by as much (the card their lowest to highest, held
  so none passes 1 or 127; 60, 85, 100 up 10: 70, 95, 110), Shift + K1
  NUDGE moves them all by the same ticks (the card reads the note in focus
  when it is marked, else the first marked; nothing moves when one would
  leave the clip or land on a note of its row: No room here), Shift + K2 their
  velocity ramp (VEL RAMP, the last note this far off the first), Erase +
  wheel pulls them a quarter of the way to the grid each detent, − / + move
  them an octave, and Shift + Erase copies them (header COPY: Push pastes
  them at the cursor, the copies marked; Erase leaves). A Shift tap clears
  the marks. Pads held, then Shift (issue 110): every note of those pads
  in the clip is marked, added to the marks there; the same again
  unmarks them, and the note the press wrote at the cursor goes back out.
  A chopped pad whose note in focus plays a slice marks that slice's
  notes first, then (again) all its notes, then none. Not with 16 Levels
  on a kit (its pads are pitches). Two Shift taps within 400 ms turn
  SELECT on (header SELECT; the marks the first tap cleared come back):
  the wheel and −/+ walk as with no marks, Push marks or unmarks the note
  in focus (No note here; 128 notes max), Shift + wheel still marks along
  the walk. A Shift tap leaves SELECT with the marks kept; so does leaving
  Roll. On Roll and Step Edit the printed buttons act on the
  marked notes, else the note in hand: Chop splits each note at the grid
  line nearest its middle, Shift + Chop holds each note until the next
  starts (legato; on a kit, until that pad's next hit), Shift + Loop reverses
  them (with none marked, the notes in view), Shift + Note Repeat writes the
  track's arp (Stage's ARP mode, rate, octaves and gate) over each chord as
  notes (with none marked, the chord in the cursor's step; keys only), and a
  Loop tap plays only the bars in view (the marked notes' bars) over and
  over, Loop lit and header LOOP, until Loop again or the editor, track or
  clip changes (the same bars on a track at another speed; a project
  loaded after it plays whole);
  the view scrolls a step at a time. It is 16 steps of Q across until
  Shift + K3 ZOOM sets its width: 1 or 2 beats, 1, 2, 4 or 8 bars, or ALL
  (the whole clip), each track its own, not saved with the project.
  Zoomed, the ruler names steps, beats or bars as room allows, grid lines
  too close together are left out, zoomed in the wheel's quarter stops are
  drawn, and the cursor stays an eighth of the view from either edge; Q
  still sets the wheel's stops and the note lengths. Notes too narrow for
  their marks show them in the header for the note in focus, as thin rows
  do. Its rows reach from the clip's
  lowest note to its highest (and the cursor's pitch), a row spare each
  side: 12 rows at least, thinner rows as the notes spread, down to 4 px
  (31 rows, about two and a half octaves). Under 7 px the notes are plain
  bars, a muted one dim, and the note in focus shows its accent, Motion
  lock, condition and mute as icons in the header; fewer rows are named so
  the names keep their size. Past 31 rows the view follows the cursor's
  pitch, dots on its edges mark notes above and below and a bar on the
  right shows where it sits. It opens on the clip's notes: when none
  lies in the rows it would show, the cursor's pitch goes to the note
  nearest its step. The note at the cursor is in focus, drawn white and named in
  the header; K1 its length, K2 velocity, K3 chance, Shift + K1 NUDGE (how
  many ticks it sits early or late of its nearest grid line; the cursor
  follows it), Shift + K3 ZOOM (ROLL again: its ratchet, drawn as its hits along the note). A pad held on the note in
  focus turns the cards to locks on it (Erase + pot: that lock out), as a step held on Step Edit's STEPS mode (header
  LOCK; a locked note has a square at its start). A pad or a MIDI key
  writes its note at the cursor's place (one step of Q long) only with Seq Record
  armed (stopped, its light flashing; `roll_play()`); with it off, stopped or
  playing, it sounds and the cursor goes to its row, and the first on an empty
  place since Roll opened says "Arm to write". A note already there is focused either way; Pad Bank
  is the pads' octave (Shift: down). Erase tapped alone deletes the note in
  focus; Erase + pad asks, then erases that key's notes. Push opens its
  sheet: accent, slide, tie, delete as cards (`ui::card_sheet`), accent
  lit; the wheel moves, Push does the card (the switches stay open to see
  them change), B1 back; a pad or a pot closes it too. Accent plays the note about 4 dB louder (and 24
  velocity harder); Tie holds it until the next note, which goes on from it
  without a new attack (the same key: one long note); Slide does the same
  and glides the pitch there in about 60 ms (the GLIDE knob's rate when it
  is up). A synth (a PLUGIN track) is told: the key it goes on from as CC 84
  (portamento control) just before the next note, a tie with the legato
  pedal (CC 68) held over it, as Melodee Poly, PD and Chip take them; the
  accent as a velocity 1.6 times as hard. The sampler plays the next note and
  releases the held one; MIDI out overlaps them, which a mono synth plays legato. With Seq Record on while playing, pads play in
  live. On a kit the rows are its pads, a lane
  each, the kit's bank in view and numbered as the pads are (every other
  lane, the cursor's always); it opens on the last pad's lane.
- **Launch** (Settings > SEQ > Launch, `Settings::launch_at_end`, Clip end by
  default; shell/launch_at.cpp): while playing clips, a launch by hand waits for
  the bar line at or after the end of the pass playing (`pass_end_bar()`,
  engine/command.h): a clip for the one its track plays, a scene for the longest
  clip playing on any track (all its tracks, its tempo and mutes and its offs on
  that one bar line), an off by hand (Seq + Stop) for its track's. Next bar: the
  next bar, as before. Command::Clip, SceneTempo and SceneMutes carry `LaunchAt`
  in `pattern`; the engine works the tick out as the command comes
  (`EngineHost::launch_tick()`, kept in `Slot::launch_at`, `scene_at`), again from
  the new place after a Locate, and `bar_start()` and the MIDI read-ahead wait for
  it (`launch_due()`; the stock app's per-track rule, `use_stock_launch()`, is
  unchanged and now also in the read-ahead). The shell works out the same tick from
  `EngineHost::start_of()` for the first scene of a
  chain, the jam marker, and Seq Record into the song (`song_launch_bar()`: the
  launch's clip waits in `record_wait_bar` while the clip playing grows on).
  Chains, VARY, Recall capture, Seq Record's new take, undo, slices to a clip
  and a clip opened on Song stay on the next bar. Other users of the core send 0,
  NextBar.
- **Quantized mutes** (issue 40; Settings > SEQ > Mute quantize, On by
  first, `Settings::mute_quantize`): with it on and the transport
  running, a track's mute or solo and a kit pad's mute (mute mode, Shift +
  Mute's unmute all, the mixer) wait for the next step of the track's
  clip Q: `Context::mute_grid()` puts that step's ticks (as the track
  plays them) in the command's position, and the engine sets it on that
  tick before its notes (`EngineHost::mutes_due`); pressed back first,
  nothing waits; Stop sets what waits; the model and the pads say the new
  state at once, the pad blinks until heard (`mutes_waiting()`,
  `pad_mutes_waiting()`). With Seq Record on, a pad's mute point is written
  on that step. Mute quantize off: at once. Rec quantize does not touch it;
  a settings file from before the row takes Rec quantize's value (mutes
  followed Rec quantize until then).
- **Mute** (Settings > SEQ, issue 27; `Settings::note_mutes`, Command
  MuteMode): Audio (first) silences a muted track or kit pad at once;
  Notes stops its new notes (clip, pads, MIDI in, arp, Note Repeat, MIDI
  out) and lets what it plays ring: the mix keeps it, a kit pad's voices
  play on, a MIDI track's Note Offs go when due (no All Notes Off). AUDIO
  tracks and frozen tracks play audio: muted, they are silent either way.
  Back to Audio, what muted tracks and pads still play goes.
- **Seq + pad** (Settings > SEQ, issue 50; `Settings::seq_pads_sequences`,
  shell/sequences.h `pad_launches_sequence`): Clips (first), Seq held's
  pads launch the selected track's clips and Shift + pad a scene;
  Scenes turns the two round for live play: Seq + pad a scene (a
  chain of them in one hold), Seq + Shift + pad a clip, and a clip
  copy is Seq + Shift + held pad + pad. The pads, the sheet and the pads
  chip follow. The Clips page's pads without Seq are as they are.
- **Note preview** (Settings > SEQ, On by first; `Settings::note_preview`,
  shell/note_preview.h): a note written or moved on Step Edit or Roll
  without a pad or key playing it is heard once on the track, as long as the
  sequencer holds it (60 ms to 1 s at the tempo), with its accent, 16 Levels
  pitch and cutoff: a step set on the pads in STEPS, a held step's pitch
  (the wheel; a kit lane: the pad it moved to), and on Roll the marked notes
  moved up or down (Shift + wheel, Minus / Plus an octave) or pasted (Push).
  Of several notes, those in the cursor's step, else the earliest; muted
  ones are left out. A move with the wheel is heard once the wheel rests
  150 ms, so a fast turn plays one note. The last preview stops when the
  next is asked for. Pads and MIDI keys sound as they play, either way.
- **Motion** (B3): the lanes of recorded pot moves (Seq Record + a pot
  writes at the playing tick, and takes the place of the older points it
  passes while it moves, shell/motion_sweep.h, issue 123; a kit pad's level, tune, pan, envelopes,
  filter and more are lanes of that pad, and so is its mute, issue 32:
  Seq Record + Mute + pad writes the pad's MUTE lane, 1 or 0 with no glide,
  `motion_pad_mute`, and a track's own mute the TRACK MUTE lane of the clip
  that track plays, `motion_track_mute`, issue 179; the clip's start and Stop put the mutes back
  as set, and in mute mode the pads light the mute heard now). Layout B
  (picked 2026-11-29): every lane holding points is listed, nothing picked
  for the player (`motion_lane_list()`, shell/bindings.h), in one fixed
  order: the track's own lanes by parameter (engine, effects, mix, strip,
  CC, bend, wheel), then the kit pads' lanes pad by pad; a lane whose
  parameter is gone (an emptied effect slot) is listed by its place,
  "FX 2 PARAM 1", over 0..127 from its first point. One row a lane: its
  name on the left, its line across the clip on the right, each lock a
  short raised bar at its value for as long as it holds. Seven rows show;
  more scroll with the lane in hand, "↓ n" under them counting the rest.
  The header holds the lane count (the point cursor's chip in its place).
  The lane in hand (UiState::motion_hand, and its place motion_hand_at,
  which holds once the lane is gone) has the tall row; K1-K3 are its row of
  three (lanes 1-3, 4-6, ...; `motion_lanes()`), each with a tab in its
  knob's shade, the rest grey. Their cards are Binding::Kind::MotionLane:
  the lane's own card under its name (a kit pad's lane of any pad: turned,
  it selects that pad first); a lane with nothing to turn reads Empty.
  Minus / Plus step the lane in hand through the list, the next row coming
  onto K1-K3 past either end; a K turn takes its card's lane; a kit pad hit
  plays and takes its pad's first lane. The wheel walks the points of the
  lane in hand, a lock's too (shell/motion_cursor.h; the cursor is a lane
  and a tick, UiState::motion_lane / motion_tick): the one under it is
  white with a line down its row, its place (bar.beat.step) and value in
  the header, LOCK before a lock's. Erase on its own takes the point out
  (one undo, "Erase A05 MUTE point") and the cursor goes on to the next,
  past the last to the one before. Erase + pot clears that card's lane at
  once (one undo, no question). Erase held while playing takes the lane in
  hand's points out as the playhead passes them (Context::live_motion_erase_press,
  as Erase + pad does notes; one undo when it is let go), the stretch drawn
  red; an Erase + pot meanwhile puts back what the pass took first. On a
  kit the pads holding motion are lit Full, the lane in hand's pad white.
  An empty clip shows "No motion" and no cards. Motion is each clip's own
  (up to 8192 points, at tick resolution): it goes with the clip when it
  is copied, doubled, halved or sped up, and a lock's lane goes back to what
  it holds as recorded (else the track's value) when the lock ends.
  **Points by hand** (shell/motion_points.h), in draw mode (Shift + B3,
  `UiState::motion_draw`; DRAW's LED, seen with Shift held, lit while on, DRAW
  and the cursor's place in the header; no Seq Record needed): points go on the
  lane in hand. The list then also holds the lane a first point begins on
  (`motion_draw_lane()`: the parameter turned last on the track, on any
  page, MOD's learned lane; on a clip without motion the first lock
  lane), as an empty row in its place in the order, and Shift + B3 puts it
  in hand when it holds no points yet. The wheel moves the cursor
  (`motion_tick`, a place on the clip whatever the lane) a step of Q at
  a time, stopping on each point of the lane in hand on the way, up to the
  clip's end itself (a point there, `tick` == length, is never played:
  the line before it ends there; doubling keeps it at both ends, another
  speed keeps it the end). Push adds a point there, at the value the lane
  has there, that goes in a straight line to the lane's next point (a
  ramp, `MotionPoint::ramp`; the engine moves the lane a little each tick,
  locks aside; the last point holds to the end, and a lane whose first
  point is one holds its value from the clip's start; a pad's MUTE
  lane holds). Push on a point makes it go in a line or hold (recorded
  points hold); on a lock's tick it leaves the lock. Erase tapped takes the
  point under the cursor out, as with draw mode off, the cursor staying
  where it is. Shift + wheel moves it a step of Q (past the lane's other
  points), and with Seq Record off a K card on its lane shows and sets the
  point's value (`motion_point_take()` in Context::apply), and so does the
  fader driving that card. Up to 64 lanes of a clip go in a line at once
  (`motion_ramps_at_once`); an edit past that is taken back ("Too many
  lines at once"). The ramps are planned off the audio thread
  (`played_pattern()`, `RampPlan`). Each edit is one undo. The lane in
  hand's points are drawn as dots, filled for a line, ringed for a hold;
  the line between ramp points is drawn straight. Draw mode off, the
  cursor goes back to walking the points, from the point it was on.
- **MOD: modulators and macros** (roadmap P4): MOTION again on Motion
  (lit) opens MOD. B1 MOD: eight modulators, each an LFO (Sine, Tri, Saw,
  Ramp, Square, S&H, Drift; free from 0.02 to 20 Hz, or on the song's
  clock from 1/16 to 8 bars, its cycle locked to the bars) or a follower
  of how loud a track or bus is after its chain (rise 1–200 ms, fall
  10 ms–2 s), each moving up to four lanes of any track: an engine
  parameter, an effect of its chain, a kit pad's own value, its level,
  pan or sends, the master's chain or a return. K1 which, K2 rate (a
  follower's rise), K3 the target in hand's depth (±100 % of the lane's
  range: an LFO swings half each way, a follower pushes it one way);
  Shift + K1 Off / LFO / Follow, Shift + K2 the shape or the source,
  Shift + K3 Free / Sync or the fall. B3 ADD puts the lane a pot turned
  last (anywhere) on it; the wheel picks the target in hand, Push takes it
  off. A modulator swings a lane around where it stands, as set or where
  Motion has it, every block; Off, the lane goes back there. B2 MACRO:
  eight macros, each one knob (K2) turning up to eight lanes, each from
  its low (Shift + K3) to its high (K3); ADD takes the lane learned last
  from where it stands to the far end of its range. A macro's turn sets
  each lane as its own pot would (Motion records the track in hand's).
  The picture: the wave with where it is now (a follower's level) and the
  targets as rows (track chip, lane, depth); a macro's value as an arc
  and its targets four at a time. Settings are part of undo with the
  master's; files keep them in MODS and MACR.
- **The mix in Motion** (roadmap P4): with Seq Record on, a track's LEVEL,
  PAN and SEND A–D turned on the mixer write lanes of the
  selected track's clip, and so do the master chain's parameters (FX
  Select's MASTER) and the buses' RETURNs: those land in the selected
  track's clip too, and while it plays they move the master's values
  for the whole mix. They play as other lanes (the strip eases there as a
  turned knob does), show on Motion's graph as LEVEL, SEND B, MASTER WIDTH,
  RETURN A, and go back where they were set on Stop and at the clip's
  start, as every lane does.
- **A clip's feel** (roadmap P1): how its notes play without rewriting
  them, heard at once and saved with the clip (FEEL): STRENGTH (0–100 %
  toward the nearest step of its Q, its SWING 50–75 % on every second
  step of a straight Q), HUMANIZE (each note early or late by up to a
  quarter of a step) and HUMAN VEL (softer or harder by up to 20), each a
  fixed offset a note so the clip plays the same pass after pass, and a
  GROOVE taken from another clip (any track's: how far each of its
  sixteenths falls off the grid and how hard it plays against its mean,
  folded onto 64 steps at most) laid on its notes by AMOUNT. The audio
  thread plays the clip with its feel laid on (`feel_pattern`); Step Edit,
  Roll and the file keep the notes as written. Time Correct's page holds
  the cards (`feel_cards`).
- **Time Correct** (Shift + Pad 14): heard live, no commit until APPLY. The selected
  clip plays as close to its Q as K1 STRENGTH says, the second of each
  pair late by K3 SWING (dim at STRENGTH 0, where it does nothing), as they
  turn; turning down takes it back (the notes stay as written: the
  clip's feel). K2 Q, on K2 as on Clips ((b) step 7); Shift + K1 HUMANIZE, Shift + K2 its velocity,
  Shift + K3 the groove's amount; Erase + pot a feel card back to plain
  (`feel_reset_value`). B2 GROOVE held (shell/time_correct.h): the pads
  and the screen are one track's clips, a bank at a time (the groove's
  own, else the clip in hand's; Pad Bank steps the bank, the bank
  lights show it; Minus / Plus the next track with notes); a pad takes the
  groove from that clip, the same pad again none; the clip in hand
  and an empty one only say so. Its release (shell/shell.cpp) gives the
  pads back. Otherwise the pads play the track's sounds, lit as anywhere,
  and Minus / Plus step the clip in hand as with Seq held
  (`seq_step_pattern`). B3 QUANTIZE, lit while the feel is heard, takes it
  off to compare by ear and puts it back; Shift + B2 ALL lays this feel on
  the track's other clips (each one undo); B1 APPLY (issue 55, shown
  while a feel is heard) writes the feel into the notes (model/pattern.h
  `apply_feel`: each note moved to where it plays and its velocity as
  heard, notes hidden past the end as written, the feel back to plain; one
  undo), so Roll and Step Edit show the notes on the grid; Shift + Pad 14
  again closes it. Two beats drawn over the grid of Q: each note where it
  is written (a ring) and where it plays (a dot: `FeltTicks`, each note
  through `feel_pattern`, so the groove and humanize move it too), the
  swung steps where they land; under it GROOVE and the groove's clip
  (A3; T2 A3 from another track).
- **Half Seq, Double Seq, Half / Double Speed** (Shift + Pad 2, 3, 6, 7):
  each one undo; the length stays for the speeds. Settings' Double Seq row
  picks what the new half holds: Copy notes (the MPC's way, motion too) or
  Empty. What a shorter length hides past the clip's end (notes,
  motion, kept punches) is left out by Double Speed, and is not played by
  a track at another speed.
- **Recall** (Shift + Seq Record): no page. Roadmap P5, always-on
  capture: every note played on any track (the pads, Keys, MIDI in on its
  channel) is kept, Seq Record on or not, the last minutes of it (8192
  notes, in a ring made at start; the audio thread never sees it). Played
  while the transport runs a note keeps the tick it was heard on, as Seq
  Record places it; played stopped, its time. Recall lays the last phrase
  (back to where no track played for two bars, up to 64 bars) into
  clips: every track that played in it, each into the clip it plays
  when that is empty, else its next empty clip (capture_into()), which
  then plays, the same bars for all so they line up; one undo for all. Played while running, the bars are the transport's, from
  the bar the phrase began in to the bar after its last note; played
  stopped, its first note is the downbeat, at the tempo now. The page
  stays, and the header shows for a few seconds what landed (✓ P3 for the
  selected track, +2 for the others) and the undo keys (Shift + −). How
  many bars (Auto, the phrase; or 1, 2, 4, 8, 16, 32 back from the bar
  after the last note) and how they go on the grid (as played, 1/16, 1/8)
  are Settings rows behind the PADS door, beside Double Seq; bars follow
  the time signature. With Note Repeat on, the presses are kept, not the
  repeats. Nothing played, or no clip empty: a notice, and nothing
  changes. `status`: `melodee_capture` (notes kept).
- **Song** (Shift + Pad 12): a lane per track, clips placed from the track's clips, markers,
  a loop brace, the cursor. K1 zoom (4–64 bars), K2 / K3 the next clip's
  source clip and length (or those of the clip under the cursor); wheel by the bar,
  pads pick the lane, −/+ jump markers. Clip jobs are on buttons, each lit
  only when it can act on what the cursor is on:
  **B3** Place (on a clip, Duplicate after it), **B2** Mute (its LED lit on a muted clip),
  **Shift + B2** its Motion, **Shift + B3** its Own Clip, **Push** opens
  its notes (Roll, or Step Edit on a kit; on empty time Places), **Chop**
  splits at the cursor, **Erase** deletes, **Note Repeat** repeats to the
  next marker, **Loop** sets the loop (below): when
  the loop comes round, every track's clip plays its source clip from where
  the song is, a longer clip on another track too. A clip changed while
  it plays is heard from the next bar. Each
  is one undo. Shift + Push adds a marker
  (on a marker, names it). Play here plays the song from the cursor (from
  past the loop's end it plays on to the song's end and stops). Issue 60
  (shell/song_range.h): **Pad Bank** tap shows all sixteen lanes at once in
  the six's room (header ALL, every clip bright, no names); **Loop**, on a
  clip or not, sets the loop's first bar at the cursor, a second tap its
  last (either way round; twice on one bar of a clip, the cursor not
  moved, the clip's bars); with a loop on, a tap turns it off; with a loop range **Shift + Erase**
  copies its bars (the lane's, or with ALL every lane's; header COPY) and
  **Push** pastes them at the cursor as an insert (what is there on moves
  on, a clip across the cursor cut there; again for the next copy), and
  **Erase** takes the range's bars out and closes the gap (with ALL the
  markers and tempo points move too); each one undo. **MOVE CLIP** (issue
  121, the Menu on a clip) takes that clip in hand (`Copying::Bars` with
  `moving`): Push or B3 places it on free bars of its lane
  (`song_clip_fits`), one undo. K2 CLIP steps
  through the track's clips that hold notes and the next empty one,
  named A1-H16 as on the pads (clips too). A clip keeps a length past 128
  bars when the project is opened again.
  **Tempo lane** (roadmap P5): Shift + K1 BAR TEMPO sets the tempo from
  the cursor's bar (with no point there the card shows the lane's tempo
  and a turn adds one; under 30 BPM, Off, takes it away), Shift + K2 SHAPE
  a Step on its bar or a Ramp, even across the bars from the point before
  (the first from bar 1 at the project's tempo); 64 points, one undo a
  turn, kept in TMPL. Before the first point the project's tempo plays.
  With points the lane is an amber strip over the tracks (one track lane
  fewer), its tempo at the cursor beside it, and the header's clock counts
  through it. While the song plays the audio thread works it out a tick at
  a time, so everything on the clock follows: the delays' SYNC, LFOs on
  the clock, the arps, the click and count-in, MIDI clock out, Seq
  Record's places, a mixdown and its stems; a MIDI file carries it as
  tempo changes (every sixteenth a ramp moves); MTC in places the song
  through it. MIDI clock in still leads; BPM per clip waits while the
  song with a lane plays. **B1
  Export**: B2 audio mixdown (Name sheet; once through, tails up to 10 s,
  `Melodee/Mixdowns/<name>.wav`, 32-bit float at the device's rate so a mix
  past full scale is kept, not clipped; Stop drops it), B3 New clip
  (the song laid end to end into the first free clip number). Roadmap
  P4: the wheel picks what B2 makes: the mixdown as 32-bit float, 24-bit
  or 16-bit (integer PCM, TPDF dithered, a step's worth: the only files
  Melodee dithers; float needs none), STEMS (`Melodee/Stems/<name>/`: the
  mix as `Mix.wav` and each track with a sound, `NN <name>.wav`, as it
  leaves for the master or its submix after its chain, strip, level, pan
  and mute, each bus a track sends into, after its chain at its return,
  and each submix a track plays into (its name, else `Submix N`), after
  its chain, strip, level, pan and mute; and each kit pad the song's clips
  hit, with a plug-in on in the kit's MIDI FX also pads A01 to F12, which it
  may play by itself (with the pads either links to; not a frozen kit's) as
  `NN <kit> pads/A01 <sample>.wav`, taken from the pad's lane after its own
  chain and pan, at the kit's level, pan and mute (StemRing pad rows,
  engine/bounce.h), put late by the kit's chain and compensation, a silent
  one removed; all 32-bit float, written by shell/stem_writer.h in 512 kB
  chunks a file (up to 640 MB queued while the card catches up); past 48
  stems a pass at 44.1 kHz (fewer at a higher rate) the rest of the pads
  come in more passes of the song, its chance, S&H and the kits' random
  picks reseeded at each; every file the same frames, each pass in real
  time), a MIDI FILE
  (`Melodee/MIDI/<name>.mid`, format 1 at 960 ticks a quarter, the tempo
  and time signature first: the song's tracks as they play it, or with no
  song each track's clip once; a kit's pads as notes 36 on, on channel
  10, a MIDI track on its own), an MPC 3 project
  (`Melodee/MPC 3/<name>.xpj`, `shell/mpc3_export.h`) or an Ableton LIVE
  SET (`Melodee/Ableton/<name> Project/<name>.als` and its samples in
  `Samples/Imported/`, Live 12.1 or later, `shell/live_export.h` in the
  core: each clip a Session View clip in the scene of its number, the
  song in Arrangement View, a kit a Drum Rack of Simplers, a plug-in track
  its notes and its prints, printed first as for MPC 3; no effects; track
  colours as Live's nearest, `ui/shades.h`). Both run on the project
  store's export thread, slice hits laid on free pads first. A `.mid` in the browser (a note glyph,
  MIDI) loads with Push: every note onto the selected track's clip
  playing, as many bars as they take (128 at most), one undo; a kit takes
  notes 36 on as its pads.

### Print and freeze

A track can be frozen: each of its clips is printed to an audio file
and the track plays the prints instead of running its engine and its
chain, which saves CPU. The pads still play the sound live (the engine
wakes while notes sound and sleeps again a second after it falls quiet).
Level, pan, sends, mute, solo and punches stay live. Unfreezing is at
once and keeps the prints. A kit whose pads send into buses prints those
sends too, a stereo pair a bus after the print's own two channels (PRNT
names the buses): a frozen kit plays them into its buses at its level, pan
and mute, as its pads send live.

**PRINT sheet.** B3 PRINT on Record (Sample Record) opens it, on a kit, a
PLUGIN and a KEYGROUP track. On a MIDI track B3 is blank: there is no sound
to print. The pads are the track's clips of the bank in view
(Minus / Plus: the bank): lit ones are printed (a snowflake in the
corner, the one playing ringed), a tap leaves one out or takes it back,
B2 ALL lights every clip with notes (again: none). With a plug-in on in
the track's MIDI FX, which may play by itself, a clip without notes is
printed too where the track plays it: the one it is on, its chain's, a
scene's or the song's (`shell/chain_notes.h`). K1 TAP: Post FX
(engine and chain) or Pre FX (the engine alone; the chain runs live on
the print). K2 TAIL: Loop (two passes printed, the second kept, so a tail
wraps into the start), Ring (one pass, then its tail until it falls
silent, 10 s at most) or Cut (one pass). K3 is empty. Beside the pads:
CARD, a bar of the card's used space with the prints' share in ice and
their size in MB, and CPU, a bar of the track's load with the part freezing
saves in ice and how much (−22 %); the cells count the lit clips. B1 CANCEL,
B3 FREEZE (Push too), Shift + B3 DEEP FREEZE (below). On a frozen track
Shift + B1 UNFREEZE plays it live again at once (a deep-frozen one thaws)
and closes the sheet; with no clip lit B3 reads UNFREEZE and does the
same. Neither asks: the prints stay for the next freeze.

While prints are made the header shows PRINTING n/m, each pad its print's
progress (a ring filling; done ones solid with a snowflake), and the
column the speed against real time and the time left. The track plays
live until its last print is ready, then switches on a bar line and the
sheet closes ("Track N frozen"). B1 calls the prints off and nothing
changes. A MIDI track's sheet says MIDI TRACKS: Later (its prints need
its synth's audio back in real time) and B3 does nothing.

**Seq held + Sample Record.** While Seq stays down, each clip pad
freezes or thaws its clip of the selected track. The Seq sheet
shows PRINT, the frozen clips ice white with a snowflake, FROZEN n of
m and CPU. On the release of Seq the prints are made and the track
freezes with those clips (none left: it plays live again). Clips
not frozen play live.

**A frozen track.** The MENU's header shows a snowflake on its share of
each block, beside the CPU chip (the share all tracks take). Stage (its
sound pages; its mix and sends stay live) shows the print of
the clip playing with its playhead, FREEZE and PADS PLAY LIVE, and
what the print holds (tap, tail, bars). Cards whose values a print holds
are dim with a snowflake on every page. The Seq sheet marks frozen
clips with a snowflake; with Seq held their pads light white.

**Deep freeze.** Shift + B3 DEEP FREEZE on the PRINT sheet, or on a
frozen track's Stage, freezes the whole track (every clip B2 ALL lights,
whatever is lit, at Post FX) and then unloads the track's plug-in and the
plug-ins on its chain, which saves their RAM as well as the CPU. They are
let go once the print plays and the engine has been quiet for a second
(8 s at most). The pads play nothing and stay dark, MIDI keyboard notes
and the arp too; a clip without a print is silent. One without notes that the
track comes to play later, under a MIDI FX plug-in, is printed then. If that
print fails, the clip stays silent and the others play on as before; it is
tried again when the project is opened or the track frozen again. The glyph is the
snowflake on a filled ice tile, on Stage, the MENU's header, the Seq sheet and
the PRINT sheet; Stage shows DEEP FREEZE and PADS OFF. Seq held + Sample
Record does not pick clips on a deep-frozen track. A plug-in a bus or
the master also uses stays loaded. Built-in chain effects and a kit's
samples stay in memory.

Unfreezing asks "Unfreeze track N?" as for a freeze. On B3 the track
thaws: Stage shows THAWING while the plug-ins load again, off the audio
thread, with the state they had when they were unloaded; the prints play
meanwhile. Once every plug-in has been open for 1.5 s (time for work a
plug-in does after loading its state, such as TONE3000 preparing its
models) the track plays live ("Track N live"). One that does not open in 30 s, or fails, goes live anyway and
says so.

A project saved with a deep-frozen track keeps that (FRZN state 2). Opened,
the track's plug-ins are not loaded at all; their saved state stays in the
file as it was, so a thaw later restores it exactly. Files from before deep
freeze open with a normal freeze.

**Editing a frozen track.** Anything a print is made of (its sound and
plug-in's values, arp and chords, a kit pad, its chain at Post FX, a
frozen clip's notes, motion, length, Q or swing, the track's speed)
asks "Unfreeze track N?" first: B3 UNFREEZE, B1 CANCEL. A turned card
asks before it changes; any other edit is put back as it was and asks.
Seq Record and a Sample Record take on a frozen track ask the same.
Unfrozen, edit, then freeze again: clips whose notes, sound and chain
did not change keep their prints, so only the edited ones are printed
again.

**How prints are made.** A print host runs beside the live one on a
spare core at the lowest priority, with the threads its plug-ins start
(`shell/print_engine.h`), one clip
at a time, faster than real time, into `<project> Prints/Track N A1.wav`
(32-bit float at the device's rate). With effects on its chain a track
is printed at its own level and pan, as the chain hears them live (a
Compressor, Drive or Tape reacts to the level it is fed); playback then
takes the level and pan relative to those. A track with an empty chain
is printed at unity and centred. Each print has a record (PRNT) with a
hash of what made it; a freeze (FRZN) keeps its tap, tail and clips
with the project. Save As copies the Prints folder beside the new file.
Not handled yet: Knob FX on kit pads, a Sidechain key pad on a frozen
track; chance and random trig conditions print once.

Remote: `melodee-print TRACK [patterns] [pre|post] [loop|ring|cut]`,
`melodee-print status|cancel`, `melodee-freeze TRACK [clips]
[pre|post] [loop|ring|cut] [deep]`, `melodee-freeze [status]` (frozen,
deep and thawing tracks, the last thaw in ms, the plug-ins with `asleep`
for unloaded ones), `melodee-unfreeze TRACK` (a deep-frozen track thaws
first).

**Flatten** (`engine/pad_flatten.h`, `shell/flatten_jobs.cpp`), the
MPC's Flatten Pad: Shift + B1 FLATTEN on a kit's PAD EFFECTS (or FLATTEN
PAD in its MENU) renders the last pad hit in a print host, once at
velocity 127 with nothing else playing, as the kit hears it before its
chain: its layers, region, tune, warp at the tempo now, envelopes,
filter, Cloud, reverse, Normalize and its own chain, with the kit's
Decay and Follow. Its tail runs until 1.5 s below -70 dB (10 s at
most); 2 minutes at most. The file, `Samples/Flattened/<sample>
FLAT.wav` (24-bit, 32-bit float past full scale), then plays on the same
pad with those values as a new pad has them and its chain empty. Kept
live: level, pan, sends, output, velocity, offset, mute group, Mono /
Poly, Pad Link, colour, Note On's release, and the kit's tune, level and
filter (the render is made at 0 dB centred, the file 3 dB up for the
centre's -3 dB a side, so the pad sounds as before through its pan; a
level-sensitive effect in its chain heard the pad at 0 dB). Warp's Seq
stays on from the tempo it was rendered at. A loop is rendered through
its first pass and two turns and loops from where the second turn
starts. The Motion lanes of what it baked are cleared. One undo puts
the pad, its chain and its lanes back; the old sample stays in the
project. Shift + B1 again while it renders (CANCEL; the header shows
FLATTEN) calls it off. Not on an instrument pad; a frozen kit asks to
unfreeze first. `melodee-print status` lists each flatten.

**Auto sample.** The print host also samples a plug-in track's
instrument into an MPC keygroup program (`shell/auto_sample.h`): one
root every few semitones (MIDI 36–96, every 3, by default), each in up
to eight velocity layers (LAYERS at Auto: as many as the check's sixteen
hits of one key need, split where their tone changes, an accent starting
a layer; `probe_layers()`, `engine/auto_probe.h`), the key held for a set
time (2 s) and let go,
its release kept until it falls below -70 dB (8 s at most). The sound is
taken before the track's chain (Pre FX) or after it (Post FX). With
LOOP each sample gets a loop in its held part (`engine/loop_find.h`):
the end on the last rising zero crossing before the key was let go, the
start the crossing 0.1–1 s earlier whose 20 ms before it best match the
20 ms before the end, never in the hold's first quarter, crossfaded over
up to 50 ms; no loop under a match of 0.6. Samples are kept as 32-bit
float in `.parts/` until all are made, then written as 24-bit WAVs at
the device's rate (one channel where both sides are the same),
`<name>-C4-V127.wav`, with one gain for the whole
program when LEVEL is −1 dB (its loudest sample at -1 dB, 24 dB at
most), and the program `<name>.xpm` beside them: the MPC 2
XML with the MPC's own layout (128 instruments, four layers each, the
program's pads JSON, pad note and group maps; a loop is a slice loop).
The WAVs and the .xpm are in `Melodee/Samples/Keygroups/<name>/<name>_[TrackData]/`,
and `Melodee/Samples/Keygroups/<name>/<name>.xty` beside that folder is the same
program as MPC 3's track file (`write_mpc3_track()`, `shell/mpc3_export.h`:
the MPC 3 export's Keygroup track on its own, gzip under a
SerialisableTrackData header). MPC 3 looks for a track file's samples in
`<name>_[TrackData]` and an .xpm's beside it, so one copy of the files
serves both; the .xty holds what MPC 2's .xpm cannot (Mono Retrig, more
than four layers a keygroup: the .xpm then keeps four, each playing a run
of them, `xpm_layers()`, and the keygroup track plays the .xty).
Melodee's browser shows the .xty (the folder is the file's own and is
hidden); the new track plays the .xpm. A take per key more than one
(ZonePlay Cycle) is in the .xpm only. `--mpc-track PROGRAM.xpm FILE.xty`
writes one on a host.
Keygroups split halfway between roots; the program's release is the
plug-in's own, measured. A key where the plug-in is silent is left out.
It checks the card has room for every note at its longest first; a
cancel or failure deletes the folder. The program then goes on the
first empty track as a KEYGROUP track with the plug-in track's
clips, Song clips, mix, pitch bend and (Pre FX) its chain without
plug-in effects; one undo. The AUTO SAMPLE sheet (Resample, Shift + Pad 11,
on a plug-in or MIDI track, `pages/auto_sample_page.cpp`) has three
rows of cards on B2: KEYS (LOW, HIGH, STEP), NOTE (LAYERS, HOLD, TAIL),
SOUND (TAP, LOOP, LEVEL). Remote: `melodee-autosample TRACK [LOW-HIGH]
[step N] [layers 1-4] [hold S] [tail S] [pre|post] [loop] [raw|peak] [check]`
(LEVEL is as played unless `peak`);
`melodee-print status` reports it.

**Deleting from the card** (`shell/delete_jobs.h`). Erase tapped on
Samples or on the plug-in picker asks (Ask::DeleteFile, B3 DELETE) and
then deletes the row under the cursor on the library's service thread
(`SampleLibrary::remove()`): a file, a folder with all in it, an MPC 3
track, program or project with the data folder that is its own
(`<name>_[TrackData]`, so an auto sampled keygroup goes whole), a
plug-in or a folder of them. The folder in view is listed again and the
cursor stays on a row. Refused: what the open project plays (a path in
`Project::samples` or `Project::plugins` at or under it), anything off
the card, the card's top folders, Melodee's folder from the sample
browser, a SoundFont's presets, one plug-in of a bundle, the Plugins
folder itself. The picker opened for a new track lets Erase through
(`new_track_lock()`).

The sheet first runs a check (`probe_track()`, `engine/auto_probe.h`):
a few notes on the plug-in, nothing read from it. It starts once the
track's plug-in is open on the live rack and the print engine is free
(`AutoSheet::check_wanted`, `autosample_tick()`): a plug-in that reads
thousands of files as it opens (Surge XT) would be read twice at once
otherwise, the print host's copy at idle priority, and a check called
off holds the print engine until its copy has opened. The chip reads
OPENING until the plug-in is open (the track's, then the print host's
copy, `PrintProgress::opened`), WAITING while the print engine has
another job, then CHECKING. SAMPLE and `melodee-autosample` are refused
while the track's plug-in is opening. Five keys whose pitch
does not follow the keys make it Drums: each key of the range that sounds
is sampled once, its keygroup that key alone. Two keys pressed legato,
against the first held alone, make it Mono when the first key's pitch
goes: the second's pitch track gives the glide, and two keys apart tell
whether it glides only legato; the second key alone, against the two
legato and the first held on, tells whether a legato press starts the
sound again or carries the note on (`probe_retriggers()`: a held note has
moved on from its start in level or brightness, and a note started again
is back there; a sound that has not moved 2 dB tells nothing and is left
tied); the .xpm is then written Mono with that
PortamentoTime (MPC 3's curve, 30 s x e^(7 (v - 1)), `mpc_portamento_value()`)
and PortamentoLegato. Sixteen velocities of one key find an accent (one
step that moves level and brightness far more than its neighbours and the
rest), narrowed to the velocity; the layers split there, two at least.
Five hits of which any two differ in level envelope or brightness make three takes a
key, played in turn (ZonePlay Cycle), when there is one layer; a sound whose
level does not follow velocity is also judged by the sixteen. An accent
must stay: the velocities over the step are that far from those under it
on average (a sound that differs from hit to hit has a big step somewhere
and is back the hit after).

Velocity (`probe_velocity()`): the sixteen levels fitted to a pad's
Velocity (level 1 - amount x (1 - velocity / 127)); under 0.2 it is none.
Each keygroup's VelocitySensitivity is that amount, so a soft press is as
soft as the plug-in's; a velocity layer, recorded at its loudest velocity,
has its Volume raised by what the keygroup's Velocity takes off there.
The program's Volume is +3 dB: a centred sample plays 3 dB down a side
(constant power pan, the sampler's and the MPC's), and with it the track
is as loud as the plug-in track (measured: the same within 0.1 dB over
eight hits, LEVEL as played).

Splits (`AutoFindings::split`, `upper`). The range's ends are compared
with the key the check heard: mono where that is poly, or unlike in sound
(`probe_character()`: level, fade over a second, brightness against
pitch; over 8 dB apart). Where the other sound starts is found by halves,
each key compared with the nearest key known on either side, and holds
only if the two keys it ends between are 6 dB apart (one sound changing
slowly along the keyboard has no such step); sides alike but for mono are
told by whether a fifth cuts its lower key. The other side then gets the
whole check at a key of its own. Each side has its own hold, loops,
release (fitted to its own notes; its keygroups' VolumeRelease), Velocity
and mono or poly; keygroups do not reach across the split. Mono on one
side: the program is not Mono (an MPC program is mono or poly as a
whole); that side's keygroups are each Mono and share mute group 1, so on
an MPC a note there cuts the last, and its glide is in
`MonoSidePortamentoTime` / `MonoSidePortamentoLegato`, which an MPC
passes over. `read_keygroup()` reads the side back from those keygroups
(`SfzRead::mono_low`, `mono_high`) and the sampler plays it as a mono
program on those keys: its notes cut, carry or go back to a held key
among themselves, and the other side plays chords over it. A zone's
Velocity is kept over the pad's (`SampleZone::velocity`). MPC 3 exports
and the .xty write the side's keygroups monophonic in mute group 1 and
each keygroup's velocitySensitivity. One split is found.

The first key is also held alone for 8 s. Its level over the last quarter
within 9 dB of its first (`probe_sustains()`): it sustains, and LOOP at
Auto (the card's Auto, On, Off) loops each note's held part; drums never
loop at Auto. Held, its level or brightness climbing 1.5 dB or more back
from a low (`sound_moves()`: an LFO, detuned oscillators beating, not a
fade): it moves. HOLD at Auto (the card's 0) then holds each key 2 s for
a steady sound, 8 s for one that moves, and for one that fades as long as
it is heard (45 dB under its loudest, 1 to 8 s; 2 s when LOOP is put on
it). A key held 0.5 s and let go gives the release for sounds whose
sampled notes have died away by the time their keys are let go.

Loops (`engine/loop_find.h`). A steady sound: the short loop whose ends
match in wave (0.1 to 1 s), a fade over it levelled; none alike enough,
most of the held part with an equal-power crossfade of up to 0.5 s. A
sound that moves: a long loop, so a moment of it is not frozen: from a
place where it was in the state it ends in (level and brightness over
0.4 s; the earliest such place when it comes round to it, as an LFO does,
so the loop is whole turns; else the longest loop the hold has room for),
with a crossfade of up to a second. A note that has died away by its
key's release (50 dB under its loudest) is not looped. A looped sample's
file ends at its loop.

Release (`engine/release_fit.h`). Nothing recorded is played when a key
is let go: a recorded tail holds the echoes and the LFO of the one take
it was recorded in. Each note's fall is measured against its level as its
key was let go (its last tenth of a second held; its mean power over
spans that grow with the time since; a fading note's own fade taken out),
and the notes' median at each time (what a note usually does), never
rising, is fitted by an envelope of one stage or two (a share of the
level falling slowly, the rest fast, for a drop and then echoes or a
reverb), a fit louder than the fall counting twice one quieter. One stage is the keygroups'
VolumeRelease. Two are each keygroup twice over the same keys and
layers: one with the fast release and its share of the level (the layers'
Volume), one with the slow release and the rest, while both fit in 128
keygroups. Notes that fade while held and fall no faster let go play out
whole (TriggerMode 0). MPC 3 exports write each keygroup's own level and
its attack and release as the MPC's 0..1 for the seconds Melodee plays
them in. The check's test notes stay
in C2-C5 whatever the range, so a range at the keyboard's top or bottom is
not taken for drums. Drums are one shots (TriggerMode 0), each cut where it
falls silent. A note off zero by more than 2 % of its peak (a plug-in's DC
offset, an uneven pulse) goes through a 5 Hz DC blocker (`remove_dc()`). The sheet
shows CHECKING with a row a finding, then the type on its chip and the
glide, accent and takes under the blocks.

External instruments (`engine/external_notes.h`). On a MIDI track the
same job runs in real time: the instrument is played over the track's
port and channel and heard at the track's INPUT (the AUDIO page's: Rear,
Rear L, Rear R, Mic, USB). The print thread posts each note with the
input frame it is due at (`PrintEngine::post()`); the MIDI thread sends
it once the input's ring (`RecallRing`, Audio Recall's) has written
that frame (`autosample_tick()`), and the print thread copies the note's
frames from the ring as they come. While the sheet is open on a MIDI
track or the job runs, the engine's record source is the track's INPUT:
Input Config leaves it alone (`record_tick()`) and takes it back after,
and Sample Record is refused during the job. Before the first note the
input with nothing playing, 0.3 s at a time until it has stopped dying
away, gives the silence (2.5 times its peak, -70 dB at least; over
-26 dB: "the input is not quiet"), and one 0.25 s note gives the delay
(its first frame 12 dB over the silence, -50 dB at least; none within
0.5 s: "no sound at the input"). Each note is heard from the frame it is
sent and cut to a millisecond before its own first frame over that level
(looked for until 50 ms after the delay: the delay is never twice the
same), and ends once the input has been under the silence for 0.2 s
(TAIL at most). Three frames or more in a row at full scale (0.999) on one
side fail the job, named by the key then sounding ("G#3 clips: turn the
instrument down"; "the input clips" when several keys sound); one or two
frames that touch it are a peak and pass. A failed check or sampling keeps
its first words (before any ":") on the sheet as an amber chip, and the key
in amber on the strip, until SAMPLE or the next check (UiState::AutoSheet
error, error_key); `melodee-print status` keeps the whole line.
The check runs first in the same job (`probe_first`), its notes played
the same way; the sequencer starting calls the job off. The sheet has
INPUT in TAP's place and the input's meter (IN), amber within 3 dB of
full scale; Input Config's gain applies. `melodee-autosample TRACK ...`
takes a MIDI track too, and its status line adds the silence and delay.

**Keygroup glide.** A KEYGROUP track's program (an .xpm's or an MPC 3
program's Mono, PortamentoTime, PortamentoLegato and Mono Retrig,
`SfzRead`) plays mono. Tied (`SfzRead::tied`: Mono Retrig off), a key
pressed while one is held carries that note on, no new attack, its pitch
sliding over the portamento (`SamplerEngine::carry()`). Not tied, the
press starts the note again, its pitch sliding from the last key: with
Legato only from a key still held, without it always. When the key that
sounds is let go while others are still held, the note goes back to the
newest of them (`SamplerEngine::mono_held`), carried or started again
the same way, as a mono synth's does. Mono Retrig is
MPC 3's (`monoRetrigger` in its projects, MPC 3.9): MPC 3 exports write
it and MPC 3 projects read it back. An .xpm is MPC 2's file and has no
tag for it (an MPC 2 always starts the note again), so the auto sampler
writes it there under MPC 3's name, `<MonoRetrigger>`, which an MPC 2
passes over; a program without it is tied where its portamento is
Legato. A Slide step slides the held note on any instrument (the
program's time, else 60 ms), a Tie at once. MPC 3 exports write the
program's Mono and portamento to the keygroup track, and MPC 3 projects
read them back.

### Sampler

A kit has 128 pads in eight banks (A–H), each a region of one of the
project's samples. A project has no count of samples to run out of: it has
a slot for every layer of every pad of every track (8192,
`model/sampler.h`), and the tables kept for each slot hold only the slots
in use (`model/slot_table.h`). What limits a project is memory. A kit pad's
sample is read whole into memory unless it is long (below), so before a file
is read the memory it will take is worked out from its length and rate, and it is refused where
that would leave less than 256 MB free (`shell/sample_memory.h`; the MPC
has 2 GB and no swap): the pad stays silent, its TRIM page says `Memory
full`, and a notice says so once for the load. Samples are WAV (16, 24 or 32-bit PCM or float), MP3,
FLAC, Ogg Vorbis or AIFF (any rate; an MP3's encoder delay and padding, from its
LAME tag, trimmed). A sample up to 10 s is read on the service thread and
handed whole to the audio thread. One longer than 10 s (up to 6 hours) is
not read into memory: it is read from
the card as it plays, as an instrument's files are (`engine/stream_pager.h`,
read in place). A WAV is read where it lies. A long MP3, FLAC, Ogg or AIFF
is first decoded, a piece at a time, into a PCM WAV in the card's
`Melodee/Cache` (`shell/sample_cache.h`, `wav_copy()`; the load is
`SampleLibrary::card_copy()`), and that WAV is read from the card as it
plays. The WAV is at the file's own rate, in the bits a FLAC or an AIFF
keeps (16, 24, or 32-bit float, the same values), in 16 bits, dithered, for
an MP3 or an Ogg, and has one side for a mono file. It is named by the
file's path, size and date: a later load finds it and decodes nothing, and
a file that changed gets a new one. The project keeps the path of the file
itself, which is never changed; the first load takes as long as the
decoding. With no card, or no room on it, such a file is read whole into
memory, as memory allows. Half a second where each of its pads starts, ends (reversed)
and loops is held, so a hit sounds at once, and the pager reads ahead of
each voice (`shell/stream_holds.h`; Chop's slices too while Chop is on it).
A sample of 2 to 10 s that memory has no room for is read from the card so
too, not refused (an MP3, FLAC, Ogg or AIFF from its WAV in the cache, made
then). What the pager has read stays in memory after the voice
has gone, up to 200 MB of it over all files: a pad hit again or a loop
come round reads nothing from the card twice. Past 200 MB the chunks no
voice or pad needs are given back, the one longest unused first, and all
of them are given back before a load is refused for memory. The pager
keeps each file open between reads (256 at most) and its reads go to the
card ahead of every other thread's (the real-time I/O class). When the
card is late all the same, the voice is silent and its time goes on: it
comes back where it would have been, in time with what else plays (a
warped pad waits and plays on from where it stopped), and Settings counts
it in the card's row. These follow the MPC's own app, which streams every
sample longer than 2 s from a 200 MB pool of buffers it keeps after use,
and copies every file that is not a WAV to a temporary WAV to stream it;
Melodee keeps short samples in memory while memory has room, reads
further ahead (two chunks, 0.7 s at 44.1 kHz), takes memory for what
it keeps only as it is read, and makes a WAV only of the long files, kept
for the next load. A long sample plays
as soon as it is opened; its waveform, hits and a table of its peaks (the
loudest of each 1024 frames) are read from the file a moment later.
Normalize reads that table; Trim and Chop zoomed in draw from it, or, within
12 s, from the frames themselves, held while the view is open; Zero Snap
reads the few frames around a cut from the file. Trim Sample, Extract and
Save Sample copy the region from file to file a piece at a time, at its rate
and as many bits, undithered; a long result is read from the card as it
plays too. For a long MP3, FLAC, Ogg or AIFF these, and Stems, read its WAV
in the cache. Chop's slices are written into the WAV without moving its audio
(over the old ones before it when they fit, else after it), so a file
playing from the card is never rewritten; a sample that is not a WAV has
no slices written, long or short, and its WAV in the cache is not touched. Warp reads ahead of the pager's
limit no further than it is ready. A CLOUD pad on one takes its grains from
the first 30 s of its region, held in memory while it is a cloud. A sample is held once, at its file's own rate: never converted, with
no copy at the device's rate or at 44.1 kHz, in memory or on the card
(`engine/sample_data.h`). The project counts positions in 44.1 kHz frames (a
region, a slice, the hits); a voice turns those into the sample's own frames
and reads its rate over the device's rate each frame (a 44.1 kHz sample at
48 kHz reads 0.919 of a frame a frame), between two frames by a straight
line, as an instrument's zones always have. A rate change converts nothing.
Takes, Audio Recall and Resample are kept as they came, at the device's
rate, and play so. Save Sample, Trim and Extract cut a sample's own frames
and write them at its rate, so a 48 kHz take trimmed stays 48 kHz. Loops
are taken and saved at the device's rate too (LOOPER.md).
These are saved 24-bit, or 32-bit float when they go past full scale (a
resampled mix can), so a file never clips what played; what plays is what
the file holds, to the bit.

- **Samples** (Sample Select on a kit): the browser, each row a glyph
  first (a folder with its chevron, a sample file, a kit, an instrument's keyboard,
  a bank, an expansion's arrow) and its facts last (the format, the pad a
  sample is on as a chip; MP3, FLAC, OGG or AIFF on a sample); K1 jumps. MPC drum programs
  (KIT) first, then instruments (XPM, XTY, SFZ), then folders, then files;
  an expansion's `[Previews]` and a program's own `_[TrackData]` are not
  listed; wheel and −/+ move, Push opens a folder or loads onto the last pad
  (keeping its settings), B1 back out, B3 the drive (CARD from `Melodee/Samples`,
  or INTERNAL: the factory categories and the stock app's User folder, read
  only; each drive keeps its folder and row, so B3 there and back lands
  where it was), the fader the preview's level (Settings' `preview_level`, 100 as
  the file is; a move glides the one playing too: core `AuditionLevel`), B2
  PREVIEW (its LED; on B2 as on Chop, (b) step 7; the stock browser keeps the
  drive on B2 and PREVIEW on B3) plays each file as the cursor lands (its row
  fills in the track colour as it plays, with the seconds heard of its
  length on the right). A preview starts once its first eighth of a second
  is read, however long the file: the sample is laid out at its full length
  (up to 30 s) and read in a piece each service pass while it plays
  (`SampleFill`, `AudioReader`), and the voice reads only what has landed
  (`SampleGrowth`), holding silent at that edge should the reading fall
  behind; Shift + pad loads onto the
  next empty pad, which pulses while Shift is held on an audio file's row
  (simplify (b) step 2). Shift + B3 STAR (its LED lit on a starred file) stars or
  unstars the file under the cursor; a starred row shows a star. The card's
  `Melodee/Samples` and the card's top lead with two rows, STARRED (by name)
  and RECENT (the last 16 files loaded from the browser, newest first), each
  with how many it holds; Push opens one as a folder, its rows each with the
  folder its file is in, B1 back to where it opened. Erase in one takes the
  row off that list and keeps the file. They are kept on the card as
  `Melodee/Starred.txt` and `Melodee/Recent.txt`, a path a line (a card's
  file from the card's top, an internal one whole; `shell/sample_lists.h`);
  a file gone from the card is left out. Melodee writes only to the card. On **Pads** every pad that
  sounds lights, with a head through its waveform as far as its newest voice
  has played through its region.
- **SFZ instruments** (`.sfz` in the browser, tagged SFZ): load onto a pad as
  a WAV does; the pad keeps all its controls and its note and velocity pick
  zones (up to 512; round robin, layers, `group` / `off_by`, each zone's own
  filter and envelope as offsets from the pad's). Roadmap P3: release samples
  (`trigger=release` or `release_key`) play when the key is let go, at its
  press's velocity, `rt_decay` dB quieter a second it was held; crossfades
  (`xfin_lokey` / `hikey`, `xfout_lokey` / `hikey`, the same over velocity,
  `xf_keycurve` / `xf_velcurve` power or gain) set each zone's level where
  ranges overlap; keyswitches (`sw_lokey` / `sw_hikey`, `sw_last`,
  `sw_default`): a key in the switch range sounds nothing and picks the zones
  that play from then on (the default first). A hit plays key 60 plus the
  pad's Semi. **16 Levels** on the pad plays it: Tune or Scale for notes,
  Zones its keys that sound one a pad, Velocity through its layers; while 16 Levels is on it, a MIDI keyboard plays
  it with the pad's Semi as the pads do (key 60 the pad), at real pitch under Zones. On such a pad Stage's TRIM is **ZONES** (round 3
  "instrument C"): a tile a zone over a keyboard of its range (keys across,
  velocities up, a dot at each root), its format, zones, files, velocity
  layers and round robin above, the zone in hand outlined with its file,
  keys, root and velocities under it. The key played (a pad, 16 Levels, a
  MIDI keyboard) picks the zone in hand, as a hit picks the pad; K1 walks
  them; K2 TUNE (-100..100 cents) and K3 LEVEL (-24..+12 dB) trim that zone
  on this pad without touching the file (one undo a turn, as the pad's other
  values; up to 64 a track, kept in the file's ZTRM; a trim made on another
  instrument is not heard and is let go at the next trim or save). A file
  still being read is an outline (a ring counts them), a silent one amber,
  and what it asked for that is not played is named in chips (with the
  regions left out). AMP ENV, FILT ENV, TUNE and FILTER keep a
  strip of the same keys on top, the key a hit plays lit, and draw their own
  picture under it (the envelope, two octaves round that key with C4
  outlined once Semi moved it, the filter); the other kit pages draw the map.
  Samples may be WAV, FLAC, Ogg or AIFF; a
  loop may come from the region, a WAV's `smpl` chunk or one kept in a FLAC.
  Audio streams from the card (a third of a second of each zone's start
  stays in memory, `engine/stream_pager.h` makes the rest ready ahead of
  each voice, so the audio thread never waits on the card). A WAV file is
  streamed as it is, at its own rate: nothing is decoded first, the pager
  turns each chunk of it to floats in memory as a voice nears it, and an
  instrument of WAV files opens at once. FLAC, Ogg and AIFF files (and an
  .sf2's sounds) are decoded once into `Melodee/Cache` on the first load
  and stream from there.
  Chop, Trim Sample, Save Sample, Normalize and Warp refuse on it; Cloud stays
  in the held start. SD card access lets go of instruments and reloads them
  when the card comes back. An SFZ takes one of the project's sample slots.
- **MPC keygroup programs** (`.xpm` in the browser, tagged XPM): load and
  stream as an SFZ does. Each keygroup is a key range and each of its layers a
  sample over a velocity range, found as its SampleName with `.WAV` beside the
  program (any case). Carried over: root, tune, layer volume (its gain) and
  pan, the keygroup's volume and tune, start, end and forward loop, one shot,
  keytrack off, Cycle (a layer a press) and Random, and the amp envelope.
  The program's own volume and tune go over every keygroup, and its Velocity
  Sense of 0 (an organ's) plays every press full. A note-off keygroup
  (TriggerMode 1) plays its layers as release samples, on the key let go
  (roadmap P3). Named, not played: filters, reversed loops. A layer naming a sample the folder does
  not hold (expansions keep some from their full version) is left out and
  counted on TRIM, not called an error; a program with none found is.
- **MPC 3 programs** (`.xty`, an MPC 3 track, tagged XTY; and an `.xpm`
  MPC 3 saved, gzip around JSON): read as `.xpm` ones are, keygroup or drum,
  their samples in `<name>_[TrackData]` beside them.
- **EXS24 instruments** (`.exs`, Logic's EXS24 and Sampler, little- or
  big-endian, tagged EXS): load and stream as an SFZ does. Each zone is a key
  and velocity range playing one sample. Its samples are found as Logic finds
  them: beside it, then in the folder it was saved from (that path's last
  parts under the instrument's folder or the two above), then by name
  anywhere under those. Carried over: root, coarse and fine tune, Pitch off
  (keytrack off), volume and pan (the zone's and its group's), start, end,
  forward loop (Play to End on Release looping while held), one shot, the
  group's velocity and key ranges, exclusive groups as chokes, round robin
  chains, the instrument's volume, transpose and tune, ENV1 as the amp
  envelope and Level via Vel as velocity. Groups picked by something held (a
  keyswitch, a controller, a channel, an articulation, a tempo) keep those at
  rest, the lowest of each kind. A release-trigger group plays on the key
  let go (roadmap P3). Left out and counted on TRIM: muted groups, missing
  samples. Named, not played: the filter, reverse, backwards loops, loop
  crossfades, random sample select.
- **SoundFonts** (`.sf2`, tagged SF2; roadmap P3): listed as a folder; Push
  opens it, its presets inside it by bank and program (those with nothing to
  play left out), and Push on one loads it onto a pad as an SFZ does,
  `<file>.sf2#<preset>`. The file is mapped, never read whole: only the
  chosen preset's sounds are taken out, one a pass, into `Melodee/Cache`,
  then streamed as an SFZ's are. Carried over: key and velocity ranges (the
  preset's over its instrument's), root (overriding or the sound's own),
  coarse and fine tune with the sound's correction, scale tuning, attenuation
  (at the 0.4 the hardware took), pan, start, end and loop offsets, loop
  modes (on, and until released), exclusive class as a choke, the volume
  envelope (hold into decay, sustain in dB) and the filter's cutoff and
  resonance; two sounds panned hard apart, alike in all else, play as one
  stereo sound. 24-bit sounds (`sm24`) keep their low byte. Named, not
  played: modulators, the LFOs, the modulation envelope, envelope delay. A
  packed file (`.sf3`) is refused. JUCE and inMusic's open-source packages
  have no SoundFont reader, so Melodee reads the format itself.
- **DecentSampler presets** (`.dspreset`, tagged DS; roadmap P3): load and
  stream as an SFZ does, its XML read with JUCE's XmlDocument: each
  `<sample>` under its `<group>` under `<groups>`, each level's attributes
  over the one above; root, note and velocity ranges, tuning (and the
  group's and global's), pitch keytrack, volume and pan (linear or dB, the
  three levels and tags added), start, end and loop, round robin and random
  scenes, the amp envelope, tags as chokes (`silencedByTags`), and
  `trigger=release` samples on the key let go. Left out and counted: groups
  or samples disabled, a tag turned off, a legato trigger, a controller
  where it does not start. Named, not played: effects, modulators. The
  preset opens as its own screen shows it: each knob's, button's and menu's
  starting value goes through its bindings (volume, tuning, pan, velocity,
  the amp envelope, sample start, end and loop, groups and tags on or off),
  so a start set past a file's silence plays from there; a layer at volume
  0 is left out.
- **MPC drum programs** (`.xpm` or `.xty` of type Drum, or an MPC 3 kit's `.xtd`,
  issue 62, the same JSON as an .xty; tagged KIT, the format chip XTD): Push reads the
  program, then opens the LOAD KIT sheet (cards: LOAD, WHOLE KIT, BANK A-H). Each bank card
  steps through the program's filled banks, then none; the bank in view starts with the first.
  LOAD puts only those banks' filled pads into the kit's banks picked, with their chains and
  colours, unmuted, as one undo (shell/project_kits.h import_kit_bank); the other pads, banks
  and the kit's own values stay. WHOLE KIT loads the
  program as the selected kit track's kit, as Load Kit does (one undo), each
  instrument onto its pad (1 is A01, 17 is B01). A pad of one layer plays its
  WAV; one of two to eight layers takes them as its own pad layers (roadmap
  P3: Velocity, Cycle or Random as ZonePlay says, each layer's file, region,
  velocities, tune, volume and pan) while the project's free sample slots
  hold every layer's file; one of more, or one the slots no longer hold,
  plays its layers as an instrument named `<program>.xpm#<pad>`, streamed
  from the card as an SFZ is, as before. A pad an .xpm links to one of its own
  bank (`SimultTarget1`) gets it as its Pad Link, as an `.xpj`'s pad does. A
  kit's more velocity layers than an instrument holds (four in an MPC 2
  program, eight in an MPC 3 one) are spread across linked pads, often in other
  banks; the pads Pad Link cannot reach are merged into the one that links to
  them, its own layers first, up to 64, each layer with its pad's tune, volume
  and pan (engine/keygroup.cpp `keygroup_merge_simult()`). A linked pad of
  another bank whose envelope, filter, sends or play differ is not merged and
  does not play with it. An MPC 3 kit's layers may name a file one up
  from its data folder (`../Samples/Hats.wav`: the kit's folder's `Samples/`)
  and play one slice of it, its `sliceIndex` in the WAV's own slices (the atem
  chunk, `mpc_file_slices()`), unless the layer gives a region inside the file;
  a layer naming only a folder plays nothing. The slice is resolved for an
  `.xpm`'s XML layers and an MPC 3 program, and for an `.xpj` project's pads of two or more layers and
  keygroup track too (shell/mpc_program.cpp `resolve_program_slices()`, and an
  `.xpj`'s pads by `slice_layers()`); the region it names may be the whole file
  or one of the file's own slices, the last slice's end at the file's last
  frame or one past it. A `sliceIndex` of 128 (the whole sample) or 129 (a
  region of its own) names no slice. An `.xpj` pad of one layer keeps its
  region: its `sliceIndex` is the slice in hand while the stock app's Chop is
  open. Carried over: the pad's volume, pan, tune, play type (One
  Shot, Note On), mono, mute group, envelope, velocity, filter (a one-pole as
  the two-pole kind) and filter envelope; each layer's tune, volume, pan,
  region and loop; the pads' colours (the program's ProgramPads: each pad's
  RGB, or the one Universal colour on every pad; pads that follow the track's
  colour keep Melodee's), raised to full brightness so the rungs still read
  (`mpc_pad_colours()`, `PadSound::colour`, saved in PCOL, a bank's BCOL;
  the kit's colour again as `PadSound::kit_colour`, in PKCL and BKCL, for COLOUR's Kit).
  Shift + pad on it says Push and Loads kit.
- **MPC expansions** (`.xpn`, tagged INSTALL): Push installs one onto the card,
  a file a pass, into `Melodee/Samples/Expansions/<its title>` (from its
  `Expansion.xml`), then opens that folder; a file already there at its size
  is kept, so installing again only finishes what was left. PREVIEW on a
  program plays its own preview, `[Previews]/<program file>.mp3` or `.wav`,
  when the expansion has one; else a keygroup plays the zone
  nearest middle C and a kit stays quiet.
- **Banks** (kit tracks only): banks of a kit's sixteen pads as a file.
  **Save Bank** is Shift + Sample Select on Samples: the SAVE BANK sheet (cards:
  SAVE, WHOLE KIT, BANK A-H; the bank in view picked, or the first filled one;
  Push on a bank card picks it or leaves it out, an empty one dim), then the
  Name sheet (the kit's name and the banks' letters first), then
  `Melodee/Samples/Banks/<name>.mldb` with every pad's values, its own chain and
  the paths of the files it plays (nothing is copied). SAVE writes the banks
  picked, WHOLE KIT every filled one; a kit with one filled bank skips the sheet.
  One bank is written as before; several go in one file, the first at the top as
  one bank's (BLET its letter; a build from before loads that one), each further
  bank in a BANK section (model/project_file.h `BankSet`). Bank files show in
  the browser tagged BANK; **Push** on a one-bank file
  loads it into the bank in view (Pad Bank picks it): its sixteen pads and
  their chains replace that bank's, their mutes cleared; the other banks,
  the kit's own values and the clips stay. Each file takes a sample slot
  once; a pad without a free slot stays empty and is counted. One undo.
  Push on a file of several banks opens the LOAD KIT sheet, each of its banks
  into the bank it was saved from; LOAD puts the banks picked in as Load Bank
  does, WHOLE KIT each into its own bank with the kit's other banks emptied
  (shell/project_kits.h `import_banks`), one undo; the pads play the bank loaded last.
  On a kit with no pad filled the sheet opens on WHOLE KIT, and a program with one filled bank
  loads without it (D10-B, issue 181; `project_jobs.cpp` `kit_empty`, `filled_banks`).
- **A kit's send effects** (issue 109, `model/kit_effects.h`): Load Kit, LOAD KIT's banks and bank files
  bring the buses and submixes the loaded pads use (and the buses those submixes send to), without
  plug-ins. `kit_effects()` collects them, `place_kit_effects()` finds the same one in the project or a
  free one (`bus_free`, `sub_free`: as it comes, and no send, output, Motion lane, modulator, macro or
  compressor key names it) and renumbers the pads; with none free the pads are dry there. A bus or
  submix without effects does not travel and the pads keep its number. Bank files keep them in BFXB,
  BFXS and BFXL. B2 **SEND FX** on the sheet, only when the kit has any, leaves them out. The kit and
  its effects are one Edit (`Edit::effects_before`, `effects_after`).
- **The eleven sample pages**, in Stage's kit groups: **B1** Trim → Layers →
  Tune → Amp Env, **B2** Play → Follow → Cloud, **B3** Mix → Filter → Filt
  Env → Kit filter (Stage's kit B3 is MIX → SENDS → FX → FILTER → FILT ENV, the kit filter on
  FILTER's Shift + K1-K3, F4-B). A B key goes round its group, or opens its first page from
  elsewhere; a dot a page under each key, as on Stage. **Push** opens the
  page map (three columns; wheel, Push jumps, a B key or Shift + Push
  closes). Trim itself lives on Stage (a kit's
  B1 TRIM): every way to Trim (B1 here, Chop again, Sample Record on
  Record, Shift + Pad 13) lands there.
  - Trim: K1 start, K2 end, K3 loop point; Shift + K1–K3 zoom at that
    handle; Shift + B1 Loop Lock; Shift + B2 Normalize (a gain, one undo;
    the waveforms are raised by it, `shell/wave_gain.h`).
    On a pad holding an instrument it is ZONES (above, SFZ instruments).
  - Layers (roadmap P3): up to eight samples on a pad, as MPC 3 has. Layer 1 is the pad's
    own sample and region; layers 2–8 each play another sample (its whole
    file, or the region an MPC program gave it) with a tune and level of
    their own over the pad's. A hit plays every layer its velocity reaches
    (**Velocity**, the MPC's default: two ranges that overlap both play),
    the next layer in turn (**Cycle**, round the layers that hold a sample)
    or one at random (**Random**). Everything else (envelope, filter, play,
    loop from each layer's own start, warp, Pad FX) is the pad's, over
    every layer. K1 the layer in hand, K2 / K3 its lowest and highest
    velocity (Velocity only: the other end moves along rather than cross);
    Shift + K1 Velocity, Cycle or Random, Shift + K2 / K3 the layer's tune
    (±24 st) and level (−48..+12 dB; layer 1's are Tune's and Mix's).
    Shift + B1 **LOAD** opens Samples, whose Push loads the file onto the
    layer in hand and comes back (one undo; a layer keeps its tune, level
    and velocities when its sample changes; an instrument is refused);
    Shift + B2 **CLEAR** takes the layer off (layer 1 is the pad). The
    picture: a row a layer, four in view (scrolled by K1), the one in hand outlined, one heard tinted, each
    with its sample's name, its offsets, and on the right its velocity range
    across 1–127 (K2 and K3 its ends) or, under Cycle and Random, a dot a
    layer with its own turn lit. The header pill says how a hit picks. A
    pad playing an instrument (SFZ, keygroup, an MPC drum pad read as one)
    has no Layers page: its zones are its layers. Stage's B1 passes over
    LAYERS there (a track left on it shows ZONES, and LAYERS again on a
    sample pad), and loading an instrument onto a pad takes the pad's layers
    off (one undo with the load). Kept in the file's `LAYR` section and
    bank files' `BLSM` / `BLYR`. Issue 66: past Random hold, Shift + K1
    turns on to **CC 1**..**CC 127** (`LayerPlay::Cc`, `PadSound::layer_cc`,
    4 first; LYCC / BLCC keep one that is not 4): the layers whose range
    (K2 CC LOW, K3 CC HIGH; 0 counts as 1) holds the controller's value now
    play, whatever the velocity, the first while none has come. Picked
    first with every used layer on the whole range, the range is split
    evenly between them (four: 0-31, 32-63, 64-95, 96-127). The kit's
    sampler keeps every controller from MIDI in on its channel (and the mod
    wheel as CC 1); with Seq Record on, CC 4 and the CCs its pads follow are
    recorded as the selected track's **CC n** Motion lane (`motion_cc`, the
    point's pad the CC number) and played back in order with the notes.
    SFZ `locc`/`hicc` (and `lohdcc`/`hihdcc`) of one controller other than
    the sustain pedal's are followed as it plays (`SampleZone::cc`, from
    `set_cc` until one comes); `on_locc` / `on_hicc` regions are left out.
    An older build reads a CC pad as Random hold.
  - Mix: K1 volume in dB (−inf, −74..+6) with its meter, K3 pan, Shift + K2
    kit volume.
  - Amp Env: attack, decay (One shot) or release (Note On), velocity
    sensitivity; Shift + K2 decay from start or end; row 2 the rest.
  - Tune: semitones, cents, Warp (Off, 50–200 %, Seq from # Beats; Shift +
    K3 # Beats). Shift + Pad 15 picks Time stretch or Pitch, which matters
    with Warp on: Time stretch holds a tuned pad or a higher note to Warp's
    length, Pitch moves pitch with length and turns Semi and Fine off. With
    Warp Off a higher note plays faster and shorter (Follow's PITCH Stretch
    keeps the length for the whole kit).
  - Play: Mono / Poly, mute group 1–16, offset; Shift + K2 Pad Link; row 2
    Note On, reverse, loop. Pad Link chains (roadmap P3): a linked pad's own
    link plays too, and so on through the bank, each pad once (a chain that
    comes back round stops there; a muted pad is silent but links on).
    Shift + K3 (either row) **XFADE** (roadmap P3): the loop's seam
    crossfaded over 0–250 ms, the same time at any rate: as the end nears it
    fades into what lies before the loop point (reversed: past the end);
    with nothing there, just after the turn out of what follows the end;
    with neither (the whole file looping), a dip to nothing and back over
    that time. Off by default, so a loop already seamless stays as it was.
    The Loop key goes Off, On, Ping-pong, Quantum (`LoopWay`). Ping-pong
    (issue 167) is a loop twice as long whose second half is read back
    (`Voice::fold`), each turn's frame once; on a long sample its stream
    turns round at each end. Quantum holds the tail: the shell finds a loop
    in the last sound before End on a library thread (`find_quantum`,
    `pad_tails_tick`), and the engine plays those numbers live, its fade
    made up and its seam crossfaded; the sample stays as it is. No tail, a
    reversed pad and a cloud play once. Project files keep them in PPNG and
    PQNT (kits BPNG, BQNT); older builds play a plain loop.
  - Filter (Off, Classic, LPF2/4, HPF2/4, BPF2/4) and Filt Env (up to seven
    octaves; Shift + K2 decay from).
  - Melodee's Follow (the kit keeps the project's tempo: Beats, Tones or
    Tape), Cloud (a pad as a grain cloud, each pad its own) and Kit filter (one filter after
    every pad; on Stage, FILTER's Shift + K1-K3).
  - Each page draws the one thing its knobs change, in their colours, over
    the shared kit picture: TRIM a flag for start, end and loop (the
    kept length at the bottom right, the file's after it, dim; Shift + K1-K3
    ZOOM START, END, LOOP; Shift + B1 LOOP LOCK with its LED); AMP ENV
    attack and decay as coloured segments with handles and the softer hit's
    envelope dashed (K3, velocity); TUNE a pitch ruler, two octaves each way;
    FILTER and the map's Kit filter their response in a band of their own under the
    wave (Stage's FILTER both, the one the pots set solid, the other dashed); CLOUD POSITION as a line, SIZE the band round it, Spread a paler
    band, Scan an arrow, its place in seconds at the line and its LED in
    the header.
- **Loop, Shift + Loop, Shift + Chop** act on the last pad from any page
  (on Chop, Shift + Loop reverses the slice in hand alone);
  the sample pages' title shows note, loop and reverse icons.
- **Chop** (Chop): the last pad's region in slices that touch. Pads play and
  pick slices: a slice's pad plays it through the kit pad holding the sample
  (a slice hit, `Context::slice_hit`), so it sounds as its hits will, with
  all the pad has (Mono / Poly, mute group, Note On, Loop, envelopes,
  filter, Warp, pad FX); with no kit pad holding the sample, as the file
  is. Shift + Loop reverses the slice in hand alone (`Slices::reverse`, its
  own Reverse against the kit pad's: on a reversed pad it plays forwards);
  a reversed slice shows the reverse arrow at its top left and, Shift held,
  Loop lights while the slice in hand plays backwards; one undo step. A cut
  inside a reversed slice leaves both halves reversed, Merge and Erase + pad
  keep the slice before's, and a new chop by type or amount keeps it on a
  slice starting within 10 ms. TO PADS and the MPC 3 export lay a reversed
  slice as a reversed pad. K1 start, K2 end, K3 type (Threshold, Regions, Beats,
  Manual, Auto; the type picked last is kept in the settings as
  `chop_mode` and a sample with no chop opens on it), Shift + K3 its amount, Shift + K1 / K2 zoom. Auto
  (`engine/auto_chop.cpp`, read with the hits when a sample loads) cuts by
  what the sample is, named at the top right: DRUMS and MUSIC (a steady beat:
  cut on its tracked beats, every 1, 2, 4, 8 or 16 beats or eighths,
  whichever comes nearest SLICES; `auto_chop` in `shell/chop.h`), SHOTS (one
  slice a sound between silences, the silence left out) or HITS (the
  strongest hits spread out, 150 ms apart; VOCAL is read but cut as HITS for
  now); SLICES 8 to 64 on Shift + K3. No slice under 80% of an eighth note
  (150 ms without a beat), and Auto keeps that far from hand cuts. B2
  CLEAN separates the sample's stems once and cuts on its DRUMS stem
  (`Context::chop_cut_slot`). TO PADS' fourth card KIT lays one pad a sound
  (`kit_sounds` in `shell/chop.h`). `tools/auto_chop_score.cpp` scores Auto
  against breaks, chord loops and rows of sounds built from the factory
  library's single sounds, beside Threshold and Beats. The wheel moves the
  picked slice's start (its end once K2 was touched, until another slice is
  picked; Minus / Plus pick); unless Shift + K set a zoom it closes the view
  in on the cut as it turns (about 120 ms across, `chop_follow`,
  `shell/zoom_view.h`), and the next pad, Minus / Plus or K1 / K2 open it
  again; every view change eases over 180 ms. A cut moved by the wheel or K1 /
  K2 plays its slice once when it has been still for 150 ms
  (`Context::chop_tick`; B2 PREVIEW, on at first and kept with the settings as
  `chop_preview`, turns it off; on Auto B2 stays CLEAN): a start from 300 ms before it into the slice, an
  end the slice's last second; Shift + the wheel jumps that cut from hit to hit
  (`next_hit_within`, inside the cut's room 20 ms clear of its neighbours; hits as strong as Threshold's amount or 25%, `mark_floor`, marked at the waveform's
  foot); bottom left the wheel's job (START / END in its K's colour) and,
  zoomed in, the view's place and factor. Threshold keeps the
  hits at least that strong: a hit is a change in the spectrum (a drum, a hat
  over a held pad, a chord change at the same loudness), cut at the quiet
  point just before its attack, its strength against the sample's strongest
  hit (`engine/onsets.cpp`). Beats cuts every division (1/16, 1/8, 1/4, 1/2, 1, 2 or 4 bars) of the sample's own beats,
  counted from its beat nearest the region's start (a lead-in before it a
  slice of its own), or from where its steady beat starts when that is later
  (a free intro before it, and a free ending after its last beat, one slice
  each): its tempo, beats and where they fall are found when it
  loads (the tempo from the flux's autocorrelation peaks, each twice and half
  as fast, and the tempos its length is whole bars at, scored on the
  autocorrelation, nearness to 135 BPM and how high the flux stands on their
  beats, eighths and sixteenths, fitted on 1739 Apple Loops; a beat tracker,
  the phase where the flux is highest beat after beat; a loop's tempo exact
  from its length, and a loop cut to bars that starts with an attack starts
  on a beat; Follow and Seq warp without # Beats take that tempo in the octave
  nearest the project's, exact at whole bars of the region,
  `shell/follow_tempo.h`), the tempo
  shown at the picture's top right; each cut takes the tracked beat within an
  eighth of a beat (so a take that drifts is followed), else the hit within
  30 ms. Which beat is a bar's 1 is the region's start: kicks and snares alone
  did not tell it apart. A sample with no steady pulse cuts at the project's
  tempo.
  Manual with no cut yet (K3 onto it, Erase + Chop to start over; `chop_fresh`):
  pad 1 blinks red and plays the region; then the red walks to the pad of
  the slice the next tap makes, and only it cuts, each cut pulled onto the
  strongest hit; after pad 16 the pads turn to bank B with its pad 1 red, up
  to 128 slices (`view_slice`, `red_slice`, `model/slice_banks.h`). A lit pad
  tapped meanwhile plays again from its slice, the cuts after it gone (the
  MPC 3's way); stopped short of the end (another control, the page left)
  the sound stops and the red stays on the next pad (`chop_more`), tapped
  playing on from the last cut, the take going on; played to the end, no
  red; a take, however it
  goes on, is one undo step (`Context::open_take` / `end_take`, ended by any
  other control, undo, leaving the page or playing out). Shift + B1 Extract (`Melodee/Samples/Edits/<NAME>-Slice n.wav`
  onto the next empty pad), Shift + B2 Split, Shift + B3 Merge; Erase + pad
  takes a slice out (into the one before; slice 1 into the one after, the
  pads after it moving down one; `Context::chop_erase`), Erase + Chop every cut. B1 CANCEL leaves with the slices as on entry
  (`Context::chop_visit`, one undo step), the WAV written back when a save
  meanwhile changed it; a chop made on entry goes into no file
  (`chop_dropped`; D14-A). B3 TO PADS tapped lays them with the last pick
  from the first empty pad, opens Stage and says `B01 · 12 POLY` (where,
  how many, how they play) or `B01 · 12 → A2` (the clip written; undo); held 0.4 s (`ToPadsHold`) it asks how they play, as Simpler's Playback
  (cards POLY, MONO: one mute group, THRU: that and each on to the region's
  end; the last pick kept with the settings; CLIP on, as Live's Slice to
  New MIDI Track, a note for each slice where it falls, at the pad's speed
  (Warp's Seq or Follow: the region's own tempo; 50-200 %; else as
  recorded), KIT's on its sound's pad, into the track's clip when empty,
  else the first empty one, which then plays; one undo step with the pads,
  a Seq Record take ended first as Undo ends it)
  and lays the slices on pads (from the first empty pad of the bank the
  cards show: the kit's first empty pad's when they open, PAD BANK / Shift +
  PAD BANK stepping it A-H round while they are open, filled pads skipped;
  none free from there, the cards stay and say so; shell/slices_to_pads.h),
  B1 CANCEL drops
  the chop. As on the MPC, slices belong to the sample and live in its WAV
  file (the `atem` and `slic` chunks, `shell/mpc_wav_slices.cpp`; beside
  them Melodee's own `mlch` chunk, JSON, which other software passes over:
  the chop's Type and Amount, the hand cuts (Hand), the cuts taken out by
  hand (Out) and the starts of the slices reversed on their own (Reverse),
  at the file's rate; a file without it reads as Manual and its
  hand cuts are told from what its type cuts now, `infer_hand`; an automatic
  cut within a quarter of its own spacing of a hand cut gives way to it,
  `give_way_reach`): read
  when the sample loads (a project opened or imported, a file from
  Samples), written back on a worker thread when Chop changes them
  (`Context::keep_chop`: before Chop's region changes, and at a save). The
  project file keeps none; an older project's `CHOP` is read and written
  into its WAV at the next save. Chop on any pad of a sample with slices
  opens them (their region, the pad's slice selected); TO PADS takes the
  last pad's values. Each slice has its own start and end, as the MPC 3
  keeps them (`model/chop_slices.h`): slices cut here touch, slices from an
  MPC file may leave gaps; K1 / K2 move a shared edge on both slices and an
  edge across a gap alone. The type and amount last used stay while the
  project is open (a file's slices open as Manual). MPC 3 export writes
  each chop into the copied WAV too. The slices are bands, every other one a shade darker, the one
  in hand lit with the pad it lands on as a chip over it and its length at
  the bottom right; the header counts them (scissors).
  The slice a pad plays lights faintly in the track colour with a head
  and its wake running through it, its bars full colour and its number
  bold in the track colour (the newest, if several); the slice in hand
  keeps its ground and handles. Manual's take line follows the voice as
  heard. Zoomed in, the view stays put.
  Zero Snap is always on (the B2 SNAP switch is gone; a settings file's
  zero_snap=0 reads as on):
  every cut (each type's, Manual's taps, K1 / K2, Split, Sample Record's
  pad cuts) lands on the nearest zero crossing of both sides summed,
  looking up to 5 ms back and 1 ms ahead, so a slice starts and stops
  without a click. A region that starts or ends inside its file (a slice,
  a trimmed pad; not a loop) also fades over 2 ms at those edges, and
  Extract writes those fades into its file.
- **A sample's note**: found in the same pass as its hits
  (`engine/root_find.cpp`): the normalized square difference in 93 ms
  windows over its loud part at 22.05 kHz, A0 to C8; a note when at least
  half the loud windows repeat clearly and 70% of those agree on a pitch
  class. Where it has no one pitch (a minor chord never repeats exactly) the
  peaks' pitch classes from 50 Hz to 5 kHz, moved by the sound's tuning, are
  fitted to chord shapes in 186 ms windows, the bass breaking ties between
  shapes of the same notes (Am7 over A, not C6); a root when the windows hold
  steady (cosine 0.95 window to window) and 70% agree. None for a drum, a
  noise, a phrase, a gliding pitch. Kept with the slot
  (`SampleRef::root`, SMPL's byte after the name; a file without it: none, so
  older projects play as before) and found once, when a file first lands in
  a slot. 16 Levels Scale and Chords, MIDI into 16 Levels, Roll's row names
  on a 16 Levels lane and a KEYGROUP track of that one file (`keyed_root()`,
  the MPC 3 export's layer root) play it from that note, the nearest way
  from C.
- **Trim Sample** (Shift + Pad 13): the region as
  `Melodee/Samples/Edits/<NAME>-Trimmed.wav` in a new slot, the pad onto all of it;
  one undo; then Stage's TRIM. **Save Sample** (Shift + Sample Select on a kit; issue 203): the Name sheet, then
  Flatten's render (velocity 127, the pad's settings and chain in it) into
  `Melodee/Samples/<name>.wav` (a number added when taken); the pad and the project
  unchanged, a frozen kit too. Over 2 minutes: the region copied as it is. The stock
  profile's saves the region, on its own Name sheet.
- **Input Config** (Shift + Sample; R8-A: on
  Record, below; the stock profile keeps the page, B2 on its Record): K1 source (Mic, Rear,
  Rear L, Rear R, Resample, USB, USB L, USB R, then **Track n** for each
  track with a sound of its own: a synth, another kit; not the kit
  in view, empty or MIDI tracks), K2 rec length (Free, Seq, 1–16 bars, 24, 32, 48, 64, 96, 128 bars), K3
  threshold (−96..0 dB), Shift + K3 gain; with a track, Shift + K1 its tap:
  **Post FX** (after its chain, level and pan, before mute: a muted track
  still records) or **Pre FX** (the engine alone). B1 monitor Off / Auto / On (its LED amber on Auto, green on On;
  the speaker goes quiet while the mic is monitored; a monitored track
  leaves the mix and is heard through the input instead, so once; muted, or
  with another track soloed, it is not heard there either), B2 Rec
  Input FX (Shift + B2 KNOB FX on Record, its LED lit while Knob FX is heard there; it turns Knob FX on; Record's
  B2 is FX, the input's effect chain, B1 RECORD back from it). The picture is the
  back panel: the sources as the sockets they are (mic, rear jacks, USB-C,
  then Melodee's own: Resample and a track), the one chosen glowing, which
  sides it takes over its lead running into the stereo meter, the threshold
  a marker on it. Kept with the settings. The Looper's Input source
  hears the same.
- **Record** (Sample Record on a kit; Shift + Sample): the same cards and
  keys, B3 PRINT on a kit. Two pictures (R8-A, `pages/record_page.cpp`):
  Input Config's sockets (`input_sockets()`) before a take of the track, on
  a track that is not a kit (its pads play it, as Input Config's did) and
  for 1.5 s after K1 turns on Record; the take otherwise. Waiting, Push's
  pad (the first empty from A01) pulses as Resample's empties do
  (`land_look()`); Shift held, Audio Recall's (the next empty after the
  last pad). A take or Resample onto a pad that had a sound gives it the
  defaults and says `pad reset` (undo brings it back). The take fills a frame of as many bars as its
  length, numbered (the one being taken lit), so what is left shows; a Free
  take grows across it. At the corner the state as a glyph (ready, waiting,
  the next loop, recording, saving) and the time so far; the cuts carry
  their pads as chips; the meter is stereo; what the pads do now is drawn
  as pairs under it (this pad ends, other pads cut). Tap a pad to
  record onto it (from the threshold, or with Seq where the clip comes
  round: a track source's own clip); other pads tapped during the take
  cut it there. The pad again, Stop or Push ends it and Record stays;
  Sample Record ends it and opens Stage's TRIM.
  `Melodee/Samples/Recorded/TAKE n.wav`: with a card it is written there as it is
  recorded, so a Free take goes on past the 60 s the recorder's buffer holds
  (up to 6 hours; a card that cannot keep up cuts it short, and says so),
  and it is loaded from the file once done, a long one played from the
  card; without a card, 60 s at most, kept in memory. **Sampling Melodee's own
  sound** (a Track source or Resample): the tap only picks the pad; from
  then until the take ends the 16 pads play the instrument (a track: as if
  it were selected, its layout, scale, chord, arp, Levels and octave, never
  into its clip, − / + its octave; Resample: the kit), lit white while
  held. With a threshold, the first note starts the take. With rec length
  Free, the take ends on its own after a quiet stretch (Settings: Take auto
  end), cut 10 ms after the last sound; Push or Stop end it sooner.
- **Record to notes** (Sample Record on a PLUGIN, KEYGROUP or MIDI track,
  `note_take_track()`; not on Move or in the stock profile): Push arms a take
  with Record's source, length and threshold, 60 s at most, kept in memory
  (`TakeRecorder::note_slot`, read before the input's effects). A thread at
  nice 19 (`shell/note_job.h`) finds its notes with `hear_notes()`
  (`core/src/melodee/engine/audio_notes.h`: signal processing, no trained
  model) and `lay_notes()` writes them into the clip in hand when it is empty,
  else the next empty one: one undo, `Record notes`. Shift + B1 NOTES puts
  SOUND, PLAY and BENDS on K1 to K3 (Shift + K3 the bend range); after a take
  K1 is SENSITIVITY, and each turn writes the clip again from what it was
  before the take, until the clip is edited, Record is left or another track
  is selected. BENDS: Steps makes a note of each semitone held 80 ms; Bend
  writes the clip's bend lane (`motion_bend`, on a MIDI track its own Bend),
  a point every 10 ms at most, back at the centre before the next note. Audio
  Recall on these tracks reads the last 60 s of the ring the same way.
  With SOUND on Guitar or Piano the starts of the notes come from a trained
  network (`shell/note_program.h`), `hear_notes()` giving them their ends,
  velocity and bends. `melodee-notes` (`tools/notes/notes_engine.cpp`, ONNX
  Runtime 1.20.1) and its library are copied from `autorun/melodee/notes/` to
  `/run/melodee-notes` and run there under `SCHED_IDLE` on any core, with three
  threads; `guitar.onnx` or `piano.onnx` is read from the card. It takes the
  sound at 16 kHz in sections of 5 s that share a second with the next, and
  prints `progress N`, `start SECONDS KEY STRENGTH` and `done`. On the MPC,
  nothing playing: 28 s for a 30 s take, 52 s for 60 s (one core: 52 s for 30
  s), 325 MB. It runs once for a take and network: PLAY (also turned while it
  runs) and SENSITIVITY use its starts again, and so does Guitar or Piano after
  another SOUND. A Piano has 88 keys (21 to 108; Guitar 28 to 96) and no bends.
  Push calls it off. Without the program, with less than 350 MB free beyond
  `memory_headroom`, or after an error or 60 s of silence from it,
  `hear_notes()` finds the starts too and the notice says `basic` for `notes`.
  `$MELODEE_NOTES_PROGRAM` and `$MELODEE_NOTES_WORK` name another program and
  folder. Scores on GuitarSet's players 03 to 05 (a note right: its key, within
  50 ms): chords F 0.89 (without the network 0.68), single lines in Mono 0.91
  (0.84). Piano, 20 pieces of the Saarland Music Data in Poly: 0.96 (0.57 as
  Other); its notes' ends are no better than without.
- **LIVE** (Shift + B3 on Record, the same tracks; SOUND on Guitar or Bass):
  the input plays the track one note at a time. The engine copies the input,
  before its effects and in mono, to a ring (`EngineHost::live_tap`); a thread
  (`shell/live_play.h`) finds the notes with `live::LiveNotes`
  (`core/src/melodee/engine/live_notes.h`) and the MIDI thread plays them as
  keys, so Seq Record, the arp and MIDI out work as for a pad. Leaving Record,
  a take, Audio Recall, another track, a source that is a track or Resample, or
  another SOUND ends it and its note. On recordings not used for tuning (a note
  up to 150 ms late counts): guitar F 0.85, typically 28 ms after the marked
  start; bass 0.86, 57 ms. Voice got 0.64 and is left out.
- **Audio Recall** (Shift + Sample Record): the source always fills a
  ring of Settings' Recall length (25 s, 1, 2 or 4 min; a longer one is made
  by the service thread at the device's rate, `RecallRing::make()`, taken by
  the audio thread at its next block, empty, and refused with a notice when
  memory would be left short); this copies it out as
  `Melodee/Samples/Recorded/RECALL n.wav` onto the next empty pad, cut as
  Settings says: the last phrase (after the last quiet gap of Recall gap,
  the default), from the first sound, or the whole ring; the quiet after
  the last sound left out unless Recall trim end is off. One undo. With
  Input Config's source Resample the ring keeps the mix after the master's
  chain and Compressor, before main volume (`RecallMix`), also while an
  audio track's input takes the engine's source: that input is in the mix
  through Monitor (USB-C in with Direct monitoring is heard at the jacks
  only, so not in it), and the ring is not started again. While the auto
  sampler has the source the ring holds that source and keeps its length.
- **Resample** (Shift + Pad 11, then a pad): the selected track's clip
  with every track playing, rendered in real time onto that pad
  (`Melodee/Samples/Recorded/RESAMPLE n.wav`, written there as it plays, up to 6 hours,
  then loaded from it; without a card 60 s, in memory). One undo. On **Song**
  (roadmap P3) it is the song's: from bar 1 to its end, once, loop or not,
  on through its tails as the mixdown plays it, onto the pad tapped (the
  header says SONG: TAP A PAD); a song past what fits (6 hours, 60 s
  without a card) gives that much and stops there.
- **Stems** (Shift + B3 on a kit pad's TRIM, or STEMS in the MENU on
  Stage): the pad's sample separated into its drums, its bass, its music
  (every other instrument) and its vocals. The STEMS sheet shows the four
  empty pads after the pad, the sample's length and the time the job
  takes; B2 BEST (a setting, on at first, its LED lit while on) picks the
  slower, better separation below; B3 SEPARATE (or Push) starts it, B1
  calls it off, and it goes on
  with the sheet closed (the pads play the kit meanwhile). The files are
  `Melodee/Samples/Stems/<NAME> DRUMS.wav`, `<NAME> BASS.wav`, `<NAME> MUSIC.wav`
  and `<NAME> VOCALS.wav`, 44.1 kHz and as long as the sample to the frame.
  K1 MAKE (issue 144; `Settings::stems_make`, `StemsMake` in `shell/stems.h`)
  makes fewer, some of them mixed: vocals and the other three together
  (`<NAME> INSTR.wav`), either of the two alone, or the drums and the other
  three together (`<NAME> REST.wav`). Only those files are written and only
  that many pads are needed. A mix over full scale is written as 32-bit float.
  They land together on those pads, one undo, each pad as the sample's pad
  was at SEPARATE: its region, loop, tune, warp, envelope and filter, and
  the sample's slices in Chop; without its layers, mute group and Pad Link,
  so the stems play together. Not for an instrument, nor a sample under a
  second; it needs an empty pad on the track for each file, and without them SEPARATE
  is dim (`shell/stems_room.h`).
  The separating is a program of its own, `melodee-stems`
  (`tools/stems/stems_engine.c`; `shell/stems.h`): Spleeter's 4-stem
  separation as Deezer's own program does it, on SpleeterRT's network
  code. Each stem has its network (Deezer's model, laid out by
  `tools/stems/convert_model.py`), each estimates its stem from the whole
  mix in passes of 512 frames by 1024 bins (11.9 s, up to 11 kHz), and
  every bin of the mix is shared between the four by the squares of their
  estimates, so the stems add up to the mix; above 11 kHz a frame is
  shared as its top quarter below 11 kHz was. BEST (the program's `best`)
  runs the same networks on 1536 bins (up to 16 kHz, Deezer's
  4stems-16kHz settings) in two passes half a pass apart, each frame's
  estimate the two crossfaded (each counted the less the nearer its
  pass's edge), so the highs to 16 kHz are each stem's own and no seam is
  left where a pass ends. Four passes, a second view with left and right
  swapped, and Deezer's Wiener filter (`--mwf`) were tried on TAKE 13 and
  left out: scored against Demucs v4's stems, none did better and the
  Wiener filter did 0.7 to 1 dB worse. The program and its model
  are files on the card, `autorun/melodee/stems/melodee-stems` and
  `spleeter-4stems.f16` beside it (80 MB; with `device.py install-sd`, in
  `autorun/sample-base/stems/`, or `sample-base/stems/` at the card's top
  for an install from before), not part of the binary. Melodee looks
  first in the folder it was started from, which `sd-worker.sh` writes to
  `sd-folder` beside the app's copy in RAM, so a release kept by a boot
  menu (SampleBoot's `autorun/mods/<name>/melodee/stems/`) uses its own
  program. A job copies the program
  into RAM (`/run/melodee-stems`, the card being `noexec`), runs it there
  on three threads at the lowest priority and removes it after; the model
  is read where it is. A job that would leave under 192 MB of memory free
  is refused; short of memory, the kernel ends the program before anything
  else. On the MPC the program takes 13 s for 13 s of sound and 36 s for
  60 s (a whole job 15 s for 13 s, its files written after), and holds
  478 MB and 656 MB at its fullest; BEST takes 2.7 times as long (50.6 s
  and 145 s against 18.6 s and 53.6 s, measured side by side with the MPC
  busier) and holds 634 MB and 788 MB. A BEST job that does not fit says
  whether one without BEST would. SD card access waits for a job.
  `status` has `melodee_stems` (the percent done, or `idle`).

### Effects

Each track runs a chain of six effects, then one send into a bus (A–D, six
slots and a return each), then the master chain (six) before the
compressor and main volume. A kit pad can have its own chain of four,
ahead of the track's. 41 effects: reverbs, delays (Echo, Tape echo, Ping
pong, Looper, Diff delay, Sample delay), modulation, dirt (Drive, Tape,
Crush, Spit, Fuzz, Amp sim, Tube drive, Soft clipper, Vintage, Vinyl, Tape
emulator), filters and EQ, dynamics (Compressor, Gate, Transient, Limiter,
Pumper), Spring, Ensemble, Multi-chorus, Auto-wah, Formant, Width.
Every effect, Pad FX and the master's Color sound the same at 48 and 96 kHz
as at 44.1 kHz: what each was written with a 44.1 kHz frame at a time (a
fall, a smoothing, a filter's corner, a hold, a short delay, a chance a
frame) is made the device's, so Vinyl crackles as often, Crush holds as
long and a reverb's damping stays where it was; hiss and clicks stay as
loud in what is heard. At 44.1 kHz they play to the bit as before.

- **FX Select** (Shift + Knob FX, round Track → Bus → Master; on the mixer
  the channel in hand's, a submix's on Rack; B3 FX walks too, its wide dot the chain in view): Stage's six-slot strip (each slot its
  family's glyph and name, empty ones dots, the next a plus) and under it
  the effect in hand, its name and family and what it does to sound drawn
  from its own values (a tail for space, taps for time, a wave for motion,
  the curve that bends it for dirt, the response for tone, the gain curve
  for dynamics; two dots by it while it has more rows). One FX map on every door
  to a chain ((b) step 6: this page, the mixer's FX block, Stage's FX, shell/bindings.h
  fx_door_chain): −/+ step the effects and the plus, a Mute tap bypasses the
  effect in hand (one undo step; on the plus, the latch), Erase removes it,
  Shift + Erase copies it. Here the wheel walks the effect's rows (its second,
  a KEY row, a plug-in's rows), Shift + K1–K3 the other row; Push on an
  effect opens its sheet: change, presets, bypass, move
  left / right, remove as cards, bypass lit (it stays open to hear the
  difference); the wheel moves, Push does it, B1 back; Shift + B3
  OPTIONS opens it too, a pad's chain aside (its Shift + B1 is FLATTEN);
  Push on the plus opens the picker, its families each with the strip's glyph. The
  picker returns to the door it opened from (UiState::picker_door): the
  mixer, or Stage's FX, after ADD or BACK. Stage's FX: Push on an effect
  opens this page on it (Pad FX on a kit), on the plus the picker. B1 MIXER
  goes back to the mixer on that channel. The Compressor's knobs go as the
  strip COMP's (shell/bindings.cpp fx_knob_param, the file keeps its order):
  K1 THRESH, K2 RATIO (written 4:1), K3 ATTACK; then RELEASE, MIX, MAKEUP.
  The Filter's TYPE is LPF2, BPF2 or HPF2, a pad filter's names.
- **Keyed Compressor and Gate (roadmap P4).** On a track, bus, master or
  loop-track chain, a Compressor's or Gate's last row (the wheel past its
  parameters, a dot more) is KEY on K1: Off (it hears itself), a track
  1–16, or a bus A–D. Its detector then hears that track as it leaves its
  chain and level (muted or not, a ghost key as the master's Sidechain),
  or that bus after its chain, and works on what goes through it: a bass
  ducked under the kick, a pad gated by a hat. A track keyed by a track
  runs its chain after the others in the same block, so the key is on
  time; a key that itself waits for one, a bus keying a track or bus, and
  any key of a loop track's chain are heard a block (128 frames) late. The
  file keeps keys in FXKY; the master compressor's Sidechain (one track or
  one of its kit pads) is as it was.
- **Plug-in sidechain.** A plug-in effect with a sidechain input (a CLAP
  plug-in's second audio input, a VST2 effect with four inputs: 3 and 4;
  not a VST3 or LV2 yet)
  has one more row after its own, the page SIDECHAIN, with KEY on K1, the
  same keys and timing as a keyed Compressor. What keys it plays into that
  input (silence while KEY is Off); its main input is the chain as ever. A
  plug-in that runs at a rate of its own (an Open MPC plug-in at 44.1 kHz)
  hears the key converted beside its input. The file keeps it in FXKY.
- **SYNC on the delays (roadmap P4).** Echo (Knob FX's Delay), Ping pong
  (their K2 on the second row), Tape echo and Diff delay (K3 there) take a
  SYNC: Off (TIME in ms, as before) or a note value, 1/32 to 1/1 with
  triplets and dotted ones. On the clock the echo is that note at the
  song's tempo, followed every block, so a tempo change (a clip's own
  BPM, MIDI clock in) moves it, gliding over about 50 ms as a tape's speed
  would rather than clicking; TIME's card shows the note value. A Diff
  delay on the clock takes its diffusers' own delay off its line, so its
  echo lands on the note.
- **Knob FX** (Knob FX): the mode on or off. While on, K1–K3 (and Shift +
  K1–K3) are its effect's on every page. K1–K3 keep two settings, **A**
  (B1) and **B** (B2): the pots change the one in hand, heard at it, and
  the fader on the page slides the effect from A to B (a filter opening
  while a delay closes, in one move); each pot is drawn as a slot with its
  A, its B, the way between and where the fader has it. The wheel or −/+
  walks the MPC's 28 then Melodee's 15, named as the chain picker names them
  (D12-A: Room for the MPC's Reverb Small, Filter LPF2 for its LP Filter;
  shell/knob_fx_names.h; the stock profile keeps the MPC's names) (the one turned to in amber until
  Push loads it, A and B both at its initial values). Pads switch it per
  kit pad (kit tracks) or per track, their lights showing which; Shift + B2
  ALL (a kit: the bank's sixteen; again none), B3 bypass. Undo takes back A, B and the fader's place with the
  values.
- **Pad FX** (Pad FX): 47 punches in three banks (Pad Bank or −/+): the
  MPC's sixteen in its order, then Melodee 1 and 2, named on the pads as
  they sit (sounding lit, latched underlined). Hold pads to punch, up to
  four at once (a fifth bypasses the oldest); pressure is depth. B1 LATCH
  (its LED) keeps the last one on, B2 master or track. Shift + B3
  QUANTIZE (its LED, on at first; saved with the project, one undo): on,
  a punch pressed while playing starts on the snap grid's next line; off,
  at once, the header's magnet saying OFF (on the right: two chips at most
  on the left). Letting go is at once either way, and the snap grid still sets
  a repeat's slice and a gate's steps. Over the pads, the
  bar the selected track's clip is in: a row per punch, drawn where it
  sounds in the pass you play it. The punches of one pass are a take; a
  punch in a later pass begins a new one. Until **B3 KEEP** only live
  punches sound (KEEP's LED lit while a take waits); KEEP lays the take in
  that clip, each punch where it fell (one undo), and they loop with it
  like Motion, drawn quieter, four at once, on the grid and tail they were
  played with (kept in `KEPT`). A kept punch ends with its clip: one
  held across the loop point is kept in two parts and sounds as one, and
  none sounds past the end of the loop playing. Half Seq keeps a punch
  that runs into the second half up to the first half's end; a shorter
  length, Half Speed and an editor's loop end it there too. When the
  clip is edited, changed for another or stops, a punch it no longer
  holds lets go at once; so it does when the wheel moves the playhead
  out of it, when its track is loaded whole (a track copy, an undo) and
  when the song comes to its end, where a punch written into the song
  lets go too. A live punch wins: while one sounds the
  kept ones are quiet, and they come back for the rest of their length
  after. Erase + pad takes that pad's kept punches out (one undo; while
  Erase is held the kept ones show red, on the pads and the screen), and
  Erase + KEEP takes them all, asked first.
  An MPC punch's K1–K3 are its own, Shift + K1–K3 depth, snap, tail.
- **Flex Beat** (Shift + Pad FX): a time effect over the master for a bar;
  pad 1 Empty, 2–16 fifteen effects; K1 One Shot / Loop, K3 mix, B3
  quantize.
- **Compressor** (Shift + Pad 5): on the master. B1 Sidechain, B2 Color,
  B3 Bypass, each lit while on, with no messages. The header shows signs,
  not words: an LED beside COMPRESSOR (lit while it works, a ring while
  bypassed), and on the right MASTER or, with Sidechain, the pump sign (the
  graph's dip) and the source's tag. K1 attack, K2 release, K3 amount, Shift + K3 In Boost. With
  Sidechain one track keys it, whichever track is selected: the pads pick
  it (the grid on the left; the wheel or −/+ step it). On a sample kit the key can be one pad, the kick: Push (or
  the kit's pad again) shows its pads, a pad keys alone and sounds as it is
  picked, the same pad again keys the whole kit, the wheel or −/+ walk the
  banks. A key pad leaves the kit after its own chain (skipping the kit
  filter and the track's chain, as Knob FX's pads do) and the rest of the
  kit ducks with everything else. The key's sound after its chain, muted
  or not, drives the detector,
  and the rest of the mix (other tracks, the Looper, the bus returns, Knob
  FX) ducks under it before the master chain, with no makeup; the key
  passes untouched, In Boost drives the detector alone, and Color stays on
  the master. The picture is one bar of the song, beats numbered under it:
  what was taken off hangs from the top across it up to where the
  transport is, the bar before dashed as a ghost, and the detector's hits
  (the key's, in its colour, with Sidechain) marked along the foot, so
  release is tuned against the groove; at the bottom right the dB taken off
  now. With Sidechain the header names the key; stopped, the last bars
  stay.

### Fader

The fader follows the pot turned last on its track: any of the track's
values (an engine parameter, an effect on its chain, a kit pad's own value
on the last pad hit, its level, pan or a send); a pot on anything else (a
tempo, a clip's length, a bus's effect) leaves it where it is. **PIN**
keeps what it has; a target the wheel picks pins (issue 57: a plug-in's
FILTER / ECHO / SPACE took a picked target away), and K1–K3 on the Fader
page still take it while pinned. The **Fader page** (Shift + Pad 9) shows what it
follows: that pot's knob in its shade, its name and value, a dashed arrow
to the fader (the pin on it while PIN holds), and while the fader waits to
pick a value up, where the hand has it and the way to move. K1–K3 there are
the track's favourites, the one it follows ringed; B1 LOCK, B2 PIN, B3 off /
on with its LED. **LOCK** (`Settings::fader_lock`, also Settings' KNOBS row
Fader lock, Off by default) puts the fader on the last pad hit's volume on
every page but the mixer, which keeps the level of the channel in hand; a
track with no pads gets its Track Level. Pots turned, the wheel and the
track's target and B3 do not change it; PIN and FADER are not shown while
it holds, and the lock sits on the arrow in place of the pin. The wheel or −/+ walks the stock targets instead (a dot
each): the MPC's Pad Volume, Pad Pan, Pad Tune, Pad Attack, Pad Decay /
Release, Pad Cutoff (the last pad's) and Kit Volume on a kit (named Pad Level
and Kit Level here, as Melodee's cards; the stock profile's names its own), then on every
track Mod Wheel, then Pitch Bend on a plug-in or MIDI track (a MIDI track's
is its BEND, a plug-in's its own PITCH BEND lane on Motion; the plug-in has
to play pitch bend itself, as Melodee Poly, PD and Chip do and Nekobi does
not). A bend has a wide middle, 21 of the fader's 128 places, that is no
bend, always picks up, and springs back to the middle once no note is held
on its track and the fader has been still for a second; the fader then picks
it up again from the middle. Then Track Level, Track Pan and Send A–D (the track's own mix,
as the mixer shows it). Until a pot or the wheel picks, a kit takes Pad Level
and a synth the mod wheel. Pages with an obvious job keep it: the mixer the channel's level,
Knob FX from A to B, Compressor its amount,
Flex Beat its mix. The fader takes a value over by Fader takeover (Pickup
by default); Seq Record writes the lane of what it moves; Erase + fader
asks to erase that lane. For a moment after it moves, the K card showing
what it drives lights as if turned, with the fader's glyph; where no card
shows it, the header says what and how much.

### MIDI and sync

**MIDI Config** (Settings' MIDI door, Shift + Pad 8; the wheel picks a row, K1 sets it (its card), −/+ step
it, Push does MIDI Panic and Reset, B1 back): port (External jacks or USB), In channel (All, 1–16: plays the
selected track), Out channel, Track Channel (a track's own: plays it
whichever is selected, and its notes go out there), Pad MIDI In / Out
(Never, Always, Empty), Scale on White Keys (on a Scale or Chords track the white keys play the project's
scale from the root on C4, the black keys nothing; `shell/scale_keys.h`), Sync In / Out (Off, MIDI Clock, MTC), Thru, Program
Change (launches that clip), CV/Sync Out with Base 1–8 and Division 1–24
(pulses a quarter), the three takeover rows, MIDI Panic (Push: every note
here ends, and All Sound Off, All Notes Off and pitch bend centre go out on
every channel of every port) and Reset Factory Settings (B3 YES, B1 NO). The header shows IN / OUT as MIDI passes, EXT CLOCK or EXT MTC
while following.

- **In**: notes and pressure, CC 1 as the mod wheel, the pitch wheel (a
  plug-in track's PITCH BEND at full resolution, a MIDI track's BEND), All Notes Off; a kit
  hears note 36 as A01; notes record under Seq Record like pads. Clock in:
  Start, Continue from Song Position, Stop, the tempo from the pulses. MTC
  in (24, 25, 29.97 df, 30 fps): follows after two whole codes agree, from
  0:00:00:00 (hours left out) through the tempo playing, kept on the
  master's time by a pace trim of up to 0.5 %.
- **Out**: decided on the audio thread per frame and sent by the MIDI thread
  when that frame is heard (`engine/midi_out.h`): pads, clips, the arp,
  MIDI clock, MTC (25 fps) and the CV clock, while playing.
- **MIDI tracks** (`docs/MIDI_TRACKS.md`): a track with the MIDI engine
  sends its pads, clips and arp on its own port and channel (Edit's
  DEVICE page: External, USB-C, All USB; 1–16), whatever Pad MIDI Out
  says. Muted or soloed out, a new port or channel, a clip launched,
  another engine or Stop: the notes it holds end.
- **MIDI tracks, roadmap P4** (M2-M5): DEVICE's K1 also lists each USB
  device connected by name (its port's) and, gone, keeps it OFFLINE
  while its messages go to every USB output; K3 DELAY (-50..+50 ms, never
  earlier than the output's latency). Eight SLOTS pages: three knobs a
  page (24 in all; Stage's CC the first three), the wheel's second row
  each slot's address: a CC, a 14-bit CC (0-31), pitch bend, channel
  pressure or NRPN (0-1023); a knob's 0-127 spans the message's whole
  range; at most one message a slot every 2 ms (the latest goes);
  recorded and played as Motion. EXPRESS: BEND (a lane too) and how pad
  pressure goes out (Poly, Channel, Off); the fader's mod wheel is CC 1.
  PROGRAM's second row: this clip's own program, sent (with the
  track's banks) as it launches, ahead of its notes. PADS: Keys or Drums,
  and on Drums the last pad's note (K2), the bank's map drawn with
  General MIDI names. MIDI in on a MIDI track goes out again on its port
  and channel (notes, pressure, bend, CCs, program changes but those that
  launch scenes; a CC a slot sends turns that slot, recorded under Seq Record) unless it would loop back (its input
  is the track's output on its channel); Thru skips what was echoed.
  AUDIO: an input (Rear L / R, Rear, Mic, USB) as the track's sound
  through its strip, chain, sends, stems and bounce, MONITOR and LEVEL;
  IN USE while the ADC is routed to the other input. SYSEX: a `.syx` from
  the card's `Melodee/SysEx` folder (K1), ON LOAD, Push sends it in pieces paced
  for the jacks while everything else waits behind it.

### Project and system

- **Project** (Shift + Pad 16): the open project's three jobs as tiles under
  the keys: **B1 SAVE** (to its file in one press, or with no file yet the
  Name sheet first; Push too), **B2 OPEN** (the list), **B3 NEW** (asks
  first: B3 NEW, B2 KIT, B1 CANCEL, saying whether it is saved first; NEW has
  no tracks and opens the track types on track 1, KIT puts the MPC's factory
  kit on track 1). A save frees
  the sample slots nothing uses any more (roadmap P3): a slot no pad's layer
  plays, no undo or redo could bring back, no file being made holds and
  Chop is not on is emptied, its chop with it, so the file keeps only what
  plays and its audio leaves memory; nothing is deleted from the card. The header
  carries UNSAVED (amber) while there are changes. The list: files
  (`.mldp`) in `Melodee/Projects` on the card, in folders, each row a glyph
  first and its facts last: **SD card access** at the top, folders with how
  many they hold (Push or B3 in, B1 or Shift + Push out, B1 at the top back
  to the tiles) and projects with their tracks and tempo, the open one
  OPEN (after an amber dot while unsaved). K1 jumps, K2 sorts. B2 picks
  the drive, as on Samples: the card, or INTERNAL (the stock app's projects,
  with its Autosave and the factory Demos and Kits as folders; read only,
  Load and Load kit). The list keeps its place: it opens on the open
  project the first time and after a load (issue 178), else where it was left, each drive its own folder and row; going
  up lands on the folder come out of. Push or B3 on
  a project opens its sheet: its jobs as cards, the likely one first and
  lit (SAVE on the open one, LOAD on another), the wheel moving, Push doing
  it, B1 back: on the open one Save, Save as new, Rename, Duplicate, Move to folder, New folder here,
  Open at start, Delete (asks again); on another Load and **Load kit (no
  clips)** (its first kit onto the selected track, one undo) first.
  Settings and About are Shift + Pad 8's.
  **Autosave Off** (Settings > SEQ, issue 18; `Settings::autosave`, On by
  default, `autosave=` in the settings file): no background save. B1 reads
  **SAVE** (to the project's file; SAVE AS while it has none, SAVE AS NEW on
  its sheet), Shift + B1 **SAVE AS** (issue 63); the open project's sheet gains **REVERT** (TO SAVED, second
  card) while it has a file and changes: pressed twice, the file is opened
  again. NEW asks with "Its changes are lost" and saves nothing; LOAD of
  another project says CHANGES LOST and asks once more; Exit's POWER OFF
  and MPC APP leave without saving (DISCARDS under them). An update's
  install still saves first.
- **SAVE AS into a folder** (issue 168): K3 FOLDER on the Name sheet
  (`NameEntry::folders`): Projects, each folder in it, or New folder, whose
  name is asked next (`NameTarget::ProjectFolder`). It starts on the list's
  folder, or before the list was opened on the open project's. The list
  then shows the project saved.
- **A taken name** (issue 183): SAVE AS asks (`Ask::ReplaceProject`,
  `Context::save_named`). CANCEL goes back to the Name sheet, KEEP BOTH
  numbers the name, REPLACE saves over the project. The save then copies every
  sample whatever the time of the one there (`Request::replace`), so none of
  the replaced project's plays in its place. A samples folder made by hand is
  left alone, and the project names its samples where they are.
- **STARRED and RECENT** (issue 182): rows at the top of the projects' own
  folder and of the card's top (`ProjectEntry::list`), opened as the folders
  `:starred` and `:recent`. Shift + B3 stars; a project joins RECENT in
  `ProjectStore::remember`. The text files keep card paths from the card's
  top (`shell/sample_lists.h`). Not with `stock_projects`.
- **FIND** (issue 94; `shell/project_find.h`, `.cpp`): Shift + B2 on the list.
  The store reads the names and dates of every project on the drive in view
  (`ProjectStore::find_all`: five folders deep, 4000 at most, no file opened);
  the pads type, names that start with the text come first, then words that
  do, then the rest, the newest first in each. Push opens its folder with its
  sheet open.
- **Loading**: a project loaded, imported or new (and a change of sample
  rate) fades the sound out over 10 ms and parks the audio thread, silent,
  while the MIDI thread builds the whole project, so however many effects
  and tracks it has no block runs late; the sound fades back in on the new
  project, and the delay memory the last one left is cleared on the way.
  The **Loading** sheet covers the screen (the project's name, a bar, a
  row for its samples and one for its instruments' files with how many of
  each are in, and the name of the one being read) until all of them are
  in, or nothing has come in for 20 s; then the heap the last project held
  is given back. Samples and instrument files are read on three threads
  side by side (the journal's `load:` line times each load). While it shows,
  presses wait (their releases too); a pad or key held from before lets go
  as ever, K1-K3 and the fader only keep where they stand and the main
  volume still turns. Status: `melodee_loading` (up / files to come),
  `melodee_parks`, `melodee_load_us` (the last build's time).
- **The card's folders** are read into memory when the card is found,
  when it comes back from SD card access and before each project is
  loaded (`shell/card_warm.h`; the journal's `card:` line): the MPC's
  exFAT driver reads a folder a 512-byte sector a request, 256 requests
  the first time it touches one, so a plug-in walking thousands of files
  held every other read of the card up for a minute after a start.
  Projects and samples wait for it, 5 s at most (2.8 s for 800 folders,
  0.1 s when they are still in memory).
- **MPC Sample projects** (`.xpj`): listed beside Melodee's, wherever they
  sit under `Melodee/Projects`; the row **MPC Sample** at the top opens the
  stock app's own `MPC-Sample/Projects`. Their sheet has Load and Load kit
  only, and the `.xpj` and its `_[ProjectData]` folder are only read: Load
  opens a copy, unsaved, and Save makes a `.mldp` that plays the samples
  from where they are. Each Drum track becomes a kit track and each
  scene that numbered clip, with its tempo. Carried over: pad regions,
  tune, volume, pan, play type, mono, mute group, envelope, loop, Warp, and
  the filter types stock's Sample Mode offers. A pad of more than one layer
  keeps them all, as a drum program's does (`<project>.xpj#<track>.<pad>`).
  Not carried over: Pad FX and inserts, sends, and Songs. A project past
  16 tracks or 16 scenes loses the rest and says so.
- **SD card access** (Project's list, at the top; as the MPC's): the card
  goes to a computer over USB-C as a drive. The page draws the MPC and the
  computer with the link between them, and the three steps on the link,
  done (a check), now (amber, the only one with a word) and to come:
  connect, then eject the drive on the computer, then **B1** EJECT
  (Projects and Samples are read again, and Project is in view); what still
  answers is four dim glyphs in the corner. If the drive is still mounted on the computer, B1 says so
  and B1 again asks whether to eject anyway (B3, B1 Cancel). Meanwhile
  every other mode waits: only B1, Play, Stop, the pads (the selected
  track's sound) and main volume answer, and Melodee reads and writes
  nothing on the card. USB audio and stems, USB MIDI and the network keep
  working. It will not start while a take or render writes to the card.
  The audio tracks' takes and frozen tracks' prints are put down first (their
  files closed, `Context::card_tick()`) and made again once the card is back.
  A card that will not unmount is tried for five seconds, then comes back: the page stays and says
  **The card is in use**; only a card the computer had says "Card ejected".
  The base does the lending (`drivers/card_share.h`, HARDWARE.md "SD card
  access"); the page is `pages/card_access_page.cpp`, the controls
  `shell/card_access.*`.
- **Settings** (Shift + Pad 8; Melodee's, the same for every project, as is
  the metronome): eight doors, four by two (the wheel picks, Push or B3
  opens, B1 back), each a short list (the wheel picks a row, K1 sets it
  through its values (its card), −/+ step it, B1 back to the doors; Sample
  rate, Audio buffer and Screen Mirror's rows wait until K1 has rested half a
  second, shown in amber till then, so the device reopens once). **PADS**: pad response (light,
  soft, medium, hard, full level; light lifts gentle hits most, its
  faintest tap at velocity 33), pad pressure on / off, Double Seq. **LIGHTS**:
  Pad lights, Pad colours (Normal, Vivid), Pad fade (60, 100, 150, 250 ms; 100 by default: how fast a
  pad's flare fades after its sound stops or it is let go), Tap Tempo light
  (On, Off: its flash on the beat while playing).
  **KNOBS**: Knob / Knob FX / Fader takeover (Pickup, Scaled, Instant;
  Scaled, Scaled, Pickup by default), Fader lock (Off, On; the Fader page's B1). **SCREEN**: palette, brightness,
  Screensaver (Off, 1, 2, 5, 10, 30 min; Off by default: the boot logo at two
  thirds, bouncing off the edges in a new track colour each time, once the
  controls and MIDI notes have rested that long while nothing plays, records
  or renders; the backlight drops to its second of six steps meanwhile, if
  that is lower, and comes back after; any control ends it and still acts, `shell/screensaver.h`,
  `ui/screensaver.cpp`), where the place bar sits (Top, Bottom), and Screen Mirror: Screen mirror
  (Off, On), Resolution (320 x 240, 640 x 480, 1280 x 720, 1280 x 960: the
  screen times 1, 2, 3 with black at the sides, 4; 1280 x 960 by default)
  and Frame rate (30, 60 fps; 30 by default): the screen as a USB webcam over
  USB-C (`App::screen_mirror()`, base `drivers/screen_mirror.h`: YUYV, exact
  to the pixel, where one endpoint carries it (320 x 240, and 640 x 480 at
  30), else JPEG at quality 95 from the RK3566's encoder; a new picture only
  when the screen changed, sent from a steady buffer two frames behind).
  Under the rows, while it is on, its state: STARTING, READY, LIVE, CARD MOUNTED (the
  webcam steps out while the card is mounted), FAILED; the size offered, amber
  with a warning, only when a JPEG size fell back to YUYV (no encoder).
  On, off or a new size reconnects the gadget (USB audio, MIDI and the
  network drop for a second), never under a computer showing the camera:
  then the change waits (IN USE, amber, a lock) until the computer closes
  it, Card Access says CAMERA IN USE (CardNote::Camera) and lends nothing,
  and the USB rate follows later; a restart mid-stream resumes the stream.
  On firmware 1.4 (LoadPin: no webcam module) the same rows serve an MJPEG
  stream over the USB-C network instead (base `drivers/mirror_stream.h`, port
  8090: `/` a page, `/stream.mjpg`, `/screen.jpg`; JPEG made by the CPU at
  quality 90, `drivers/screen_jpeg.h`), with nothing rebound; the web page's
  `/mirror` goes there, and the line under the rows shows READY or LIVE and
  melodee.local/mirror. Kept as `screen_mirror=` and `mirror_size=`. **AUDIO**: sample rate
  (44.1, 48, 96 kHz) and audio buffer (256, 384, 512, 768, 1024 frames, shown with the
  delay it makes: longer rides out a busy moment without a crackle, shorter
  is heard sooner) and USB volume (Full, Knob: what a computer records over
  USB-C on channels 1 and 2, at full main volume with the knob left out, or
  following the knob as the jacks do; kept as `usb_volume=`, Full unless the
  file says Knob) and USB out (Tracks, Submixes: channels 3 to 18 hold
  tracks 1-16 mono, or submixes 1-8 as stereo pairs as they join the
  master, `EngineHost::set_usb_submixes`; the gadget stays at 18 channels;
  kept as `usb_out=`); the header says what the device runs at now and, in
  amber, its dropouts since start. **SAMPLING**: Recall length (25 s, 1, 2, 4 min), Recall grab (Last Phrase, First Sound, Whole), Recall
  gap (0.5, 1, 2, 4 s), Recall trim end (On, Off), Take auto end (Off,
  Synths & Resample, All Sources: a Free take ends on its own), Auto end
  after (0.5, 1, 1.5, 3 s) and Silence below (−48, −60, −72 dB: what
  counts as quiet for both). A rate or
  buffer change reopens the audio device (the codec powers down and up
  behind the board's mute and with the speaker held off, so without a click:
  about a second of silence in the headphones, line out and speaker, as at
  every start) and a rate change
  stops playback: the engine builds every sound and effect again at the new
  rate. Melodee reads the rate and buffer from the card before the device
  first opens, so it starts at them without a reopen. Under the rows,
  DSP: what the audio blocks take of their time (their recent peak),
  beside the dropouts (a check while there are none). The computer sees the MPC's USB-C audio at the new rate too (the
  gadget reconnects: USB audio, MIDI and the network drop for a second; not
  while the card is lent). Every frame count in a project stays in 44.1 kHz
  frames whatever the rate, so projects open the same at any rate; samples
  play at their own rate (Sampler), and takes, Audio Recall, Resample,
  mixdowns and loops are recorded and saved at it (Sampler, Looper). Plug-ins are loaded
  again at the new rate, Monitor hears the source at it, and effects keep
  their timing at it (Effects). Kept in `Melodee/settings` with the project to open at
  start. **MIDI**: MIDI Config's page. **ABOUT**: how the machine is
  doing, the page to open when something crackles: RENDER (each core's load
  as a meter, the audio blocks' share of their time), AUDIO (rate and
  buffer; its dropouts in amber, a check while there are none), CARD (room
  on it, and the times it could not stream a sample in time), PLUG-INS (how
  many, what they cost); green, amber from 60 %, red from 85 %. B3 ABOUT
  again: engines, effects, limits, versions, licence.
- **Name sheet** (Save, Rename, markers, sounds, samples): the pads are
  a phone's keypad (1 2 3 on pads 13-15, down to 0 on pad 2; 1 the signs
  ``-_.&'()``, 0 the space, pad 12 digits alone, 16 delete), one tap a letter,
  no timeout (`shell/t9.*`). The taps are read as words: the names in use and
  the words kept (`Settings::name_words`, `name_words=`, 511 bytes, the last
  one last) first, then `tools/t9_words.txt`; where none fits each letter is
  guessed from the two before it (LetterWise; both tables in
  `shell/t9_data.h`, made by `tools/gen_t9.py`). Pads 3 and 1 walk the
  readings, next and before (in FIND, the projects found); a key held 0.5 s
  is its digit, Delete held repeats, then takes whole words; pad 4
  has no job. Pad 8 (T9) switches T9 off (`NameEntry::abc`; not in FIND): a
  key tapped again within 0.8 s changes its character to the key's next one,
  pad 3 ends that at once, else pads 1 and 3 move the cursor, and no word list
  is read. The mode is kept for the next name, and in `name_abc=` once a name
  is saved. The open word, or the guessed letter, is underlined with its
  place at the right. FIND matches by key (`find_in`), not by word. Its
  narrow keys show the letters alone; a
  thin gauge under the name shows how much of its room it takes; the wheel
  moves the cursor, Shift + wheel or K2 the character, K1 the open word's readings
  and longer words (WORD), else a ready name (SUGGEST),
  Erase deletes (Shift + Erase clears); B1 cancels, B2 Abc / ABC / abc, B3 SAVE or Push
  keeps.
- **Exit** (Power, short): a tile under each key. B3 MPC APP saves the
  project first, then returns to the stock app; B2 POWER OFF saves it, then
  turns the MPC off (with Autosave Off neither saves: DISCARDS under
  them while there are changes); the header says UNSAVED while there are changes and
  SAVED once they are kept (or NO CARD); B1 stays
  (and calls off a save still on its way). At the next start Melodee opens
  the project set to open at start, or else the one last opened or saved.

## Across every page

- **Screen grammar** (`ui/glyphs.*`, `ui/chrome.*`, `ui/knobs.*`,
  `ui/widgets.*`): no sentences on screen. A state is a glyph and two words
  at most (the glyphs are SVG path data on a 24 unit grid, drawn by
  `ui::icon`); explanations live in this file. B1 is back or cancel, B3 the
  verb (in REC when it erases); a key that turns something on or off names
  it and carries an LED, never ON / OFF. A pot with no job draws nothing.
  Knob FX's cards are white with the knob glyph, one orange frame
  (`colour::orange`) round the three, and the header names its
  effect while it holds the pots. The picture shows what the cards cannot:
  shapes, meters, routes, pads; never the three values again. Questions
  before an erase or a loss share one sheet, the one place with a line of
  words: the question ("Clear clip 2?"), one or two short lines saying
  what goes and whether undo brings it back, what it is about as a chip,
  and the undo keys. Choices under the keys are plain tiles without
  outlines, the likely one a shade lighter; the wheel moves the highlight
  across them and Push presses its key (`shell/key_pick.h`). A sheet behind
  Push (a project's, a note's, an effect's) shows its jobs as cards two to
  a row, three rows in view, the likely one lit; the wheel moves (the rows
  scroll past the third), Push does it, B1 is BACK and B2 / B3 do nothing
  (`ui::card_sheet`). Lists show
  what a row is as a glyph before its name and its facts at the right
  edge; K1 jumps through every list, the other pots draw nothing. Words: labels, keys and chips
  in capitals; names of sounds, pads, effects and projects in Title Case
  (a factory name stored in capitals is shown so, roman numerals and
  acronyms kept); setting rows in sentence case; units as written (Hz,
  kHz, dB, ms, s, st, ct, BPM). The sample pages draw with Stage's own kit picture: the pad's
  region fills the width, the file a strip above with the region bracketed.
- **Key and card marks** (issue 120; `shell/key_marks.h`, `ui::soft_keys`,
  docs/superpowers/specs/2026-12-12-key-and-card-marks-design.md): a bar over a key
  is the page, view or mode in use, or the value in use; a key that does a job
  has none, and the key Push would press has a bright label. An arrow before a
  label: the key goes elsewhere. An LED after it: on or off. A hollow Shift arrow
  after it: the key has a Shift job; with Shift held the label is that job's and
  the arrow is filled (`key_rows()` takes a page's row and its Shift row and
  sets the arrows from the labels). Dots: the key's pages, the one in view 7 px
  wide, the others 3 px; none wide when none is in view. Dim: does nothing now;
  with Shift held a card without a Shift job stays as it is. Too wide a key
  leaves its glyph out, never a letter. An app with a row of its own
  (`ui/app_look.h`, Purist) draws none of this (`ui::own_marks()`).
- **Header**: transport (play triangle, stop square, the red dot while
  recording, a red ring while Seq Record is armed), tempo, at most two
  state chips (the count-in first, an amber metronome chip; then the page's
  own) and the track's tag, which gives up its engine, then its sound
  name, never its number. Where the playhead is, is the place bar's job.
  The header is one row: nothing in it wraps.
- **Notices** (N9-A, `shell/notice.h`, `pages/overlays.cpp` `draw_notice`):
  over the header for 1.5 s, a glyph and one to three words, never a
  sentence: a result (the tick: `B01 · 3 cuts`), a press that does nothing
  here (the struck-through ring `Ban`: `Sequences off`), a limit with the
  glyph of what it is about (the scissors: `128 max`). The dot, slash, plus,
  minus and arrows are not words; a name (`notice_name`) is one however long.
  What an erase or a change took stays 3 s with the undo keys (Shift + −)
  beside it (`Context::undo_notice`, D1-A). The stock profile's notices keep
  the stock app's words (`stock_notices()`, the third argument of
  `Context::notice`), which Purist reads. Why and where to change it live in
  the guide.
- **Job pill** (`Context::job_tick`, end of `Shell::lights`; `header_of`): a
  job that runs is a grey pill with the `Progress` glyph (a ring, a quarter
  filled) in the header until it ends, worked out each tick from the job's
  own state, so every way it ends takes it away: a render (Resample, the
  mixdown, stems, with its time), thawing, a print or freeze, Auto Sample,
  Export, Flatten, Clean, Stems, a trim or extract, a take being written, a
  kit, bank or plug-in loading, a SysEx dump. The job's own page (Print,
  Auto Sample, Chop, Stems, Record, the thawing track's Stage) draws it
  itself and has no pill.
- **Place bar** (`shell/place_bar.h`, `pages/place_bar.cpp`): a 2 px strip
  with no text on every screen, over every sheet, between the soft keys and
  the header (rows 21-22) or, with Settings' Place bar on Bottom, under the
  knob cards (rows 238-239). Its segments are the bars of the clip
  playing on the track in view (never more than 16: longer clips group
  their bars), the Song's sections between its markers while the Song plays
  (or stopped on Song), or on the Looper page the selected loop's bars. The
  fill is how far it has played; the segment it is in is a shade lighter,
  notched at its beats; the leading edge grows a row on each beat. Green
  playing, red recording or overdubbing, amber waiting (Count-In: a block a
  beat, emptying; Seq Record or a loop armed, a loop queued), grey stopped,
  held where Shift + Play carries on.
- **Mute mode** (Mute): the pads mute kit pads (bank in view) where they
  play a kit, tracks elsewhere; Shift + pad solos. Muted pads red, soloed
  white. Shift + Mute unmutes everything. Kit pad mutes are saved. With Seq
  Record on, kit pad mutes land on the pads' MUTE lanes and track mutes on
  the muted track's TRACK MUTE lane (Motion). Settings'
  Mute: Audio or Notes (issue 27).
- **Erase**: + pad on a kit, stopped, empties the pad; + an empty pad closes
  the gap: the pads after it move down one through its bank and the next
  (A's gap takes B01 onto A16 and B's pads down one, B16 left empty; C stays;
  H's gap stays in H), with their chains, mutes, trims, notes, motion and
  lanes in every clip, the modulators' and macros' pad lanes, Knob FX's
  pads and the compressor's key pad; notes left on the empty pad go
  (shell/pad_gap.h, one undo). Playing or recording,
  erases that pad's notes (one undo). + pad where the pads play a synth's,
  plug-in's or MIDI track's keys asks, then erases that key's notes. With
  Seq held + pad asks, then clears that clip; on Step Edit and Roll asks.
  On Tracks + pad asks, then clears that track. + pot sets the initial
  value (on Motion: clears the lane at once; held alone while playing, the
  lane in hand's points go as the playhead passes). + fader asks to clear its lane.
  Tapped on its own (nothing else pressed or turned while it is down) it
  erases the page's selection (shell/erase_copy.h): Roll's note in focus,
  Step Edit's event (STEPS mode: the caret's step; a kit: the lane's
  note), Clips' clip in hand (asks), Tracks' track (asks), the
  Looper's loop (asks), a chain's effect in
  focus, Chop's slice in hand (it joins the one before), LAYERS' layer in
  hand, MOD's target in hand, Motion's point under the cursor, and on
  Project the project under the cursor
  (the sheet opens on DELETE, armed; a second tap deletes). Song's Erase
  deletes the clip as it goes down. Each is one undo where its page keeps
  undo.
- **Copy** (Shift + Erase) copies what the page holds. Pad Bank held, or
  Tracks: whole tracks (sound, kit, its 128 clips and their motion; the
  target keeps its mix strip). Seq held, or Clips: clips. Step Edit in STEPS mode: a
  step onto another (a kit: the lane's notes). Roll, Step Edit in PLAY mode and a
  synth's play pages: a key's notes onto another key in the clip. A
  kit's play pages: kit pads, onto another kit too (Pad Bank + its pad
  between the picks; the source keeps its track, issue 48). These pick: the first pad is the source, the
  next the target, whose own notes or sound go first (one undo). Again, or
  Erase, leaves. Song: the clip under the cursor after itself (DUPLICATE).
  Project: the project under the cursor (DUPLICATE). A chain: the effect
  in focus into the slot after it, values and bypass too, the rest moving
  along (not a plug-in, not into a full chain). Chop: the slice in hand
  onto the next empty pad (Extract).
- **Move** (B2 with Pad Bank held; B3 there is
  Copy): the track, then where it goes. It moves whole, mix strip too; a
  track already there trades places with it, so nothing is lost. The song's
  clips and punches, the Looper's sources, Knob FX's tracks and pads, the
  compressor's key, Input Config's track, the punches kept on it in any
  clip, and the modulators' and macros' lanes on it (a follower's
  source too) follow it. One undo. Not during
  Seq Record, nor while a loop or Sample Record takes from either track.
  While picking, B2 and B3 switch between moving and copying, B1 steps back.
- **Undo** (Shift + −, redo Shift + +): the last 512 steps (fewer when they
  hold more than 64 MB, the oldest going first). A take is one; a
  pot's turns are one per control (closed by another control, a press or
  two seconds still); a press on a page is one step of what the page edits.
  On Roll and Step Edit a pad is one step of the clip from press
  to release: the note it writes, toggles or picks and whatever the wheel,
  the pots or the fader do to it while it is held (undo while holding takes
  that step back). The note cards and Roll's NUDGE are steps like any
  pot, and so are a clip's length and Q and an audio track's CLIP, FADES
  and WARP; on Step Edit each step typed in is one. Mute, solo, mode buttons and the transport are not steps,
  nor are the time signature, a track's speed and the project's swing.
  A load or a new project forgets them. Shift + − undoes as it is let go; held
  0.4 s it opens the undo list (`shell/history_list.h`, `pages/history_sheet.cpp`)
  over the page: the steps kept, newest on top, each with its glyph, its
  track's number on its colour and how long ago; the steps undone first
  (dim), then the steps done, then START; NOW marks the state in hand and
  the cursor opens there. The wheel and −/+ move it, the rows above it dim;
  Push or B3 (UNDO n, REDO n) undoes or redoes one step at a time up to it,
  stopping where a step waits or asks first (a frozen track). B1 BACK; any
  other button closes it and does its job; Play, Stop and Shift leave it
  open; K1-K3 wait. Eight rows show.
- **Takeover**: a pot drives its value once it meets it (Pickup), moves it
  part of the way (Scaled) or at once (Instant); the card shows the value
  dim with a tick where the pot sits until then.
- **Pad expression**: a pad's pressure reaches every note it started (the
  arp's an octave up too) as that note's own pressure (poly aftertouch) on
  a synth, as Melodee Poly, PD and Chip turn into vibrato and brightness;
  off in Settings.
- **Text size**: nothing on screen is drawn under 11 px (`ui::type::floor`
  in `ui/tokens.h`; labels 11, body 13, lists 15, knob values 22, and
  `type::hero` 28 for the one big word or number a picture is about: a
  preset's or progression's name, a chord, the tempo dial, a plug-in's
  value), so the
  320 × 240 panel reads at arm's length. Text is never cut: where a page
  runs out of room it shows fewer things at a time (the mixer seven channels,
  Song six lanes, FX chains three devices), or a long
  capitalised name turns to title case in a narrow cell.
- **One fact once**: a number that is the difference or count of numbers
  already on screen (a kept or slice length, a list count, a zone count) is
  not drawn; a setting a card shows is not said again in the header or the
  picture. An on/off page setting is the LED on its page key (FOLLOW, CLOUD,
  ARP, CHORD); an on/off card on a card sheet has an LED after its word
  (ACCENT, SLIDE, TIE, BYPASS, TRANSPORT, CLIP, OPEN AT START). The stock
  app's looks (sample-purist) keep its words and pills.
- **Colour roles**: amber is for waiting (a launch due, count-in, the
  clip edited while another plays, unsaved, a preset due); red is for
  recording and for an ask that loses something (an ask that loses nothing,
  such as New project with the project saved first or an update, has a white
  ring); ice is a print or a freeze. Auto Sample and Stems, render jobs that
  freeze nothing, use the track's colour. A state told by colour also has a
  shape, for the LCD palette's one ink: the edited clip's chip with no ▶
  part (its track off) is an outline while apart.

## Sound engines

- **Sampler**: the kit above.
- **PLUGIN**: a plug-in instrument from the card (below, "Plug-ins"); a
  synth track. Its parameters are the plug-in's own.
- **MIDI**: no sound; an external instrument on the track's own port and
  channel (above, "MIDI and sync").

Tracks render in one block of 128 frames.

## Synths

Melodee's synths are plug-ins of their own, Open MPC plug-ins
(open-mpc.github.io) that also play on MPC OS devices, each in its own
repository: **Melodee Poly** (`mpc-vst-melodee-poly`: two oscillators with
sync, noise, a four-pole ladder, two envelopes, LFO, poly mod, glide,
unison, drift; eight voices), **Melodee PD** (`mpc-vst-melodee-pd`: phase
distortion, eight waves, two lines, DCW and DCA envelopes; eight voices)
and **Melodee Chip** (`mpc-vst-melodee-chip`: a chip voice with ring and
sync, pulse width LFO, crush, a multimode filter; six voices). Each has its
factory sounds as presets, pad pressure and an eight-route mod matrix of
its own. They were Melodee's built-in PROPHET, CZ and SID engines, the same
voices to the sample; FM6 and the 909 kit are gone. Copy a synth's folder
(`Ellic Studio - VST - Melodee Poly`, from its aarch64 release) into
`Melodee/Plugins/` on the card.

A project saved while the synths were built in (0.1.0-alpha.6 and before)
opens a PROPHET, CZ or SID track as a PLUGIN track on Melodee Poly, PD or
Chip, named from the card's top (`Melodee/Plugins/Ellic Studio - VST - …`, so it
plays from whichever card holds it), with the track's values and routes as
the plug-in's state: it sounds as it did. An FM6 or 909 track opens empty,
its clips kept (`model/project_file.cpp`, `legacy_engine` in
`model/project.h`).

## Plug-ins

VST3, LV2, CLAP and VST2 plug-ins, instruments and effects, from `Melodee/Plugins/` on
the card, in any folders under it. Builds before this one read `Plugins/` at the card's top;
a project saved then names its plug-ins there and opens each from `Melodee/Plugins/` once
it is moved, or from the old folder while it is still there (`card_plugin_path()` in
`plugin/plugin_files.h`).

- **What loads.** Builds for this MPC only: a `.vst3` bundle with
  `Contents/aarch64-linux/`, an `.lv2` bundle, a `.clap` library (both
  aarch64), an MPC plug-in folder (`Maker - VST - Name/`: Akai's
  `plugin.json`, the MPC plug-in SDK's folder in a `-mpc-sdk.zip`, its
  builds in `file64` / `file32`, at the top or in `VST/`; or an
  [Open MPC](https://open-mpc.github.io) folder, its
  `plugin-meta.xml` beside a VST2 `.so`), or a VST2 `.so` on its own;
  aarch64, or 32-bit ARM (armv7) through the bridge. A folder's aarch64
  build is opened before its armv7 one, at 44.1 kHz (the Open MPC engine
  contract; `plugin/rate_bridge.h` converts). Plug-ins run from a copy in
  RAM (the card is noexec); a plug-in folder's subfolders with no library
  in them (`samples/`, `Plugin Skins/`, `Presets/`, `Content/`) are linked
  from the card instead of copied (`stage_copy()`). The
  picker lists the rest dimmed with the reason ("Windows and Mac builds
  only"). Most commercial plug-ins have no Linux ARM build.
- **An instrument.** PLUGIN is an engine like the others: SYNTH on Stage,
  or K1 on Sounds, then the PLUG-INS picker opens on the card's folder,
  and after that on the folder and row it was left on. B1 BACK goes up a
  folder, past Melodee/Plugins as far as the card's top (header CARD, B1
  CANCEL there; autorun and sample-base not listed), so a plug-in anywhere
  on the card loads. Release zips are unzipped only inside Melodee/Plugins;
  elsewhere a zip is not listed.
  Sample Select on a PLUGIN track opens the picker again (Shift + B1
  PLUG-INS on Stage's B1 pages too); CANCEL goes back where it came from,
  and a plug-in picked lands on Stage's B1 EDIT. Stage's B1 EDIT shows the
  plug-in: the share of each audio block it takes in the
  header, and its parameters as a list, each name on one full line with its
  number: the three on K1–K3 raised and ticked in their colours (their
  values on the cards, which carry their names: capitals, else mixed case,
  else over two lines), the row before (or
  after) with its values; the wheel or Minus / Plus step the rows, B1 opens
  the picker. Shift + wheel steps the last card turned by one of the
  parameter's own values (a thousandth of its range when it has more), and
  Erase + pot puts it back to the plug-in's default. Open MPC plug-ins put
  their skin's Q-Link pages first.
  MIDI-CC stand-ins, host settings and the plug-in's own bypass (the slot
  has one) are left out.
- **Drum machines.** An Open MPC drum machine that states its voices (8W8,
  9W9 and their siblings carry their screen's map in the library,
  `"pad_layout":"drums"` with each voice's name and note) turns its track's
  pads to Drums when it is picked, and Keys names its voices. They carry a
  map for each Note Map setting; Melodee names the one they start on (the
  drum rack from 36: 8W8's Rack 36, 9W9's Drum Rack), so keep Note Map
  there. Any other drum plug-in plays on Drums too: K3 on Keys. Picking a
  plug-in that is no drum machine puts a Drums track back on Scale.
- **Bundles of several.** A bundle or a CLAP library holding many plug-ins
  (LSP's VST3 holds 198) lists as one row, the plug glyph with its count and a chevron; Push
  opens it, a row for each. Every row is a glyph first (folder, plug, a
  broken plug with why for one that cannot load here) and its facts last
  (the format, a check on the one loaded, a keyboard or sliders once known
  to be an instrument or an effect); K1 jumps.
  The project keeps which one (its id; a CLAP's is a hash of its CLAP id)
  and its name.
- **CLAP.** JUCE hosts no CLAP, so Melodee has its own host on the CLAP
  1.2 headers (`plugin/clap_instance.*`, a JUCE `AudioPluginInstance` like
  the VST2 host). Notes go as CLAP note events when the plug-in prefers
  them, else as MIDI; CCs, bend and pressure as MIDI when its note port
  takes MIDI. A parameter set on K1–K3 goes to the plug-in with its next
  block; the value shown is the one the plug-in last gave. A project keeps
  the plug-in's own state. Its latency counts for delay compensation. CLAP
  has no program list: a plug-in's presets are files its library's preset
  discovery names, and preset-load loads one by its file. The rack looks
  for them once the plug-in plays, reading each file the first time
  (Surge XT's 3,563 take a while) and keeping what it read in
  `Melodee/Plugin Data/.cache/melodee/`, so later it reads only new or
  changed files. Each preset's folder under its location is its folder in
  PRESETS; with more than one location holding presets (Surge XT: Factory,
  Third Party, User), each location is a folder too, named without the
  plug-in's name. No editor windows, as for VST3. A plug-in's
  `request_restart()` (from any thread) opens it again with its state, as
  picking it again does, its library copied afresh from the card: a plug-in
  that reads files beside it when its library loads (Melodee Modules' module
  files) sees them again. One asked within 3 s of opening is let go, so a
  plug-in that asks at each start never opens over and over.
- **Plug-in files changed on the card.** Every 2 s the rack looks at the
  file each plug-in in use was opened from (a bundle's library). A changed
  one is opened again with its state once it has held still a second, and
  the header says <name> reloaded (`plugin/plugin_watch.h`). The folders beside a
  plug-in are not looked at: a plug-in may write there itself.
- **LV2.** JUCE's own LV2 host (lilv, bundled in JUCE), with a lilv world
  for each plug-in opened, made on the message thread. A bundle's presets
  (`pset:Preset`) are its programs, so PRESETS lists them. JUCE cannot
  tell an LV2 instrument by its class, so one with audio out and no audio
  in counts as an instrument (a bundle of one also when its `.ttl` says
  `lv2:InstrumentPlugin`). The GUI library beside it (`_ui.so`) is never
  loaded.
- **An effect.** The effect picker's last family, Plug-ins, opens the same
  folder for the slot; on the chain pages K1–K3 hold its parameters and
  Minus / Plus its rows. Track, bus, master and loop-track chains take
  plug-ins; a kit pad's own chain does not.
- **Presets.** A plug-in's own programs, those with a name: Push on a
  PLUGIN track's Stage PRESETS (or Shift + B2 on its B1 pages), or Presets
  on a plug-in effect's sheet (Push on the
  slot; the row shows only when it has some). The wheel or Minus / Plus
  move, Push loads one and stays, so the next is heard straight after (the
  pads play the track); the one picked says LOADED, B1 goes back. Picking
  the one loaded loads it again, dropping edits since. What a preset loads
  goes into the plug-in's state, so the project keeps it. Presets in
  folders (a CLAP plug-in's) list as those folders first, each with how
  many presets it holds; Push opens one, B1 comes back out on it, and the
  folder holding the one picked has the check. PRESETS opens in the folder
  of the one picked last (`plugin/preset_rows.h`).
  An MPC plug-in folder's `.xpl` files (`Presets/`, its subfolders as
  preset folders) follow its programs, under a Presets folder (at the top
  when it lists no programs), looked for once it plays as a CLAP plug-in's
  are (`find_presets()`, `mpc_presets()`). Left out: a file whose
  `<PLUGIN uid>` or state id is another plug-in's, and one named as a
  program the plug-in lists (`same_preset_name()`: also a program name cut
  to VST2's 23 characters; OxZygen's 200 files all are). Picking one sets
  its state: `<state>` (JUCE base64) or `<state64>` (base64), a VST2 bank
  or program file (`CcnK`: `FBCh`/`FPCh` chunk, `FxCk`/`FxBk` values) made
  into `vst2::state` (`plugin/xpl_preset.h`); a program's chunk goes to
  `setChunk` as one program, through the armv7 bridge too.
- **Transport.** Every plug-in gets Melodee's transport as a JUCE play
  head (`PluginHandle` in `plugin/plugin_rack.cpp`): playing once any
  count-in is over, the place in quarter notes from the song's top (as
  Song Position counts it), the tempo and the time signature, from the
  engine host's clock at the block's start (`EffectClock`). VST3 and LV2
  read it through JUCE; the VST2 host, the armv7 bridge and the CLAP host
  pass it on as `VstTimeInfo` and the CLAP transport event
  (`plugin/host_time.h`). TRANSPORT, Shift + B3 on a PLUGIN track's Stage B1 pages and a card
  after Bypass on a plug-in effect's sheet, turns Play off for that entry
  (`PluginRef::transport`, kept in PLUG): it is always told the song is
  stopped, still with the tempo and the place, so a plug-in with its own
  sequencer (LXRXXL BAZZLINE) plays only the notes it is sent.
- **Plugin Data.** Plug-ins keep presets and settings under their home
  folder, and the MPC's is read only: before a plug-in opens, `$HOME` is
  `Melodee/Plugin Data` on the card, laid out as on a Linux computer. Most
  use `.config` there, which a Mac's Finder hides (Cmd-Shift-. shows it):
  TONE3000 reads its presets from `.config/TONE3000/Presets` when it
  opens.
- **Neural Amp Modeler.** An optional plug-in beside Melodee's own Amp sim
  effect: the official plug-in by Steven Atkinson, built for the MPC without its editor
  (fork `keremimo/mpc-vst-neural-amp-modeler`, its `linux/README.md`). Its
  Model and Cab parameters pick files from `Neural Amp Modeler/Models`
  (`.nam`) and `Neural Amp Modeler/IRs` (`.wav`) in Plugin Data, which
  Melodee makes before it opens (`plugin/nam.h`); a turn loads the file on
  the plug-in's own thread, and the state keeps its path. Melodee leaves its
  parameters as set, Slim (the size an A2 capture plays at) too; full costs
  about four times lite. The page starts Model,
  Cab, Output, then Bass, Middle, Treble; long names are shorter on the
  cards (Gate, Tone, Cab on, Out mode, Calibrate, Cal level). On the MPC
  (48 kHz) a lite capture takes about 17% of a block, an IR of 8192 taps
  (where the build cuts a WAV IR) about 17%; printed beside its live copy
  it caused no xruns, and a deep freeze and thaw left RSS within 0.2 MB.
- **TONE3000: capture size.** TONE3000 plays each amp capture (NAM A2) at
  one of two sizes, lite or full, kept in the preset, not on a knob.
  Melodee leaves it as the preset or saved state has it. Full takes about
  three times the CPU of lite here and can crackle; a long reverb IR
  (Marshall Bluesbreaker's 1.78 s) crackles at either size.
- **Open MPC's rate.** An Open MPC plug-in is written to MPC OS's contract,
  44.1 kHz whatever the host says. Melodee opens one at 44.1 kHz and, at 48
  or 96 kHz, hears it through the base's band-limited converter
  (`plugin/rate_bridge.h`): an instrument's output converted up, under a
  millisecond late; an effect's input down and its output up, about 3 ms
  late. So it plays in tune at any rate.
- **Delay compensation (roadmap P4).** A plug-in that reports a latency
  (VST3's, a VST2's `initialDelay`, a CLAP's latency, an LV2's latency port), the 44.1 kHz converter in front of an
  Open MPC plug-in at 48 or 96 kHz (measured once as it opens: an
  effect's about 3 ms, an instrument's none) and a Limiter's LOOKAHEAD
  (0-10 ms, its third card) make their path late. Every block the engine
  host sums each chain's latencies (bypassed slots left out) and holds the
  earlier paths back in lines made at start (`engine/compensation.h`,
  16384 frames each; nothing allocates when a latency changes, a moved
  line eases across one block): each track and loop track meets the
  latest of them (a PLUGIN track's instrument counts), the direct mix
  waits for the latest bus or Knob FX return, each of those for the
  latest, and kits' pads into Knob FX and the Sidechain's key pad wait as
  long as the latest track. The master's chain delays everything alike.
  MIDI out (notes, clock, MTC), the metronome and Seq Record's placing
  of a hit move by the whole amount, so outside gear and played takes
  line up with what is heard. Settings' AUDIO shows it (PDC, in ms) while
  it holds anything back; `status` has `melodee_pdc` and each track's,
  bus's and the master's own.
- **Notes.** Notes, the wheel (CC 1), bend and each note's pressure (poly
  aftertouch) go to a PLUGIN track's plug-in as MIDI; the sequencer's accent
  as a harder velocity, a Slide or Tie as CC 84 with the key it goes on
  from (and CC 68 held over a tie), above, "Roll".
- **Loading.** The card is mounted `noexec`, so a plug-in runs from a copy
  in `/run` (RAM), made when a project uses it and removed when nothing
  does. The folders beside it on the card are linked beside the copy, so a
  plug-in that looks beside itself for its data finds it there (Surge XT:
  `SurgeXTData`). The picker opens each plug-in it lists once, to tag it INSTRUMENT
  or EFFECT. Opening takes from a few ms (VST2) to a quarter second (a
  32-bit plug-in starting its bridge).
- **Support carried in the binary.** No-op stand-ins for the GUI libraries
  editors link (`libGL`, the X11 and xcb families, `libcairo`; Melodee never
  opens an editor), the real `libsndfile` with its codecs (plug-ins read
  audio files with it), `libsamplerate` and FFTW (single and double
  precision), and the 32-bit bridge with Debian's armhf runtime
  go into `/run/melodee-plugins/support` the first time a plug-in loads.
  `tools/plugin_support/SURVEY.md` says why these and no others.
- **32-bit plug-ins** run in a bridge process: audio, MIDI and parameters
  cross in shared memory, a block at a time in the same period (about a
  microsecond each way). Once the plug-in is open the bridge answers at
  the audio thread's priority (`SCHED_FIFO` 30; threads the plug-in starts
  stay normal), and the lock the audio thread shares with parameter reads
  inherits priority, so a block never waits on a normal thread; a state
  is read or written a parameter a lock. If the plug-in crashes, only the bridge goes:
  the page says it stopped working and picking it again reopens it.
- **Saving.** A project names each plug-in by path (`Project::plugins`,
  32 entries) and keeps what each saves of itself (its state) in the file.
  A path not starting at `/` is the card's (`Melodee/Plugins/...` from its top): it
  opens from whichever card is in, and tries again when a card comes.
- A plug-in picked over one in use asks first ("Replace <name>?") and is one
  undo step: the old plug-in loads again with its state as it was, and a redo
  brings the new one back as it was when undone (`PluginSwap` in
  `shell/history.h`, `PluginRack::restore`).
- **Not yet.** Plug-in parameters take no Motion and no undo; Knob FX and
  a kit pad's chain take no plug-ins; editors are never shown.
- `tools/vst_probe/` is a command-line host on the same code, for trying a
  plug-in on the MPC before loading it in Melodee (its README has
  measurements).

## Schwung modules

[Schwung](https://github.com/charlesvestal/schwung)'s sound generators,
audio effects and MIDI effects, a device's own plug-in kind
(`plugin/plugin_kinds.h`) beside VST3, LV2, CLAP and VST2. The module host
(`schwung/`) is shared with melodee-move, which gives it the Move as its
`schwung::Device`; `main()` gives it the MPC's (`schwung::use_mpc()`,
`schwung/mpc_device.*`), in this repository's build alone. Design:
[the spec](superpowers/specs/2026-12-16-schwung-modules-design.md). The
user's side: [Schwung modules](guide/plug-ins.md#schwung-modules).

- **In the pickers.** A `Schwung` folder at the top of `Melodee/Plugins`
  while a module is installed, with `Synths`, `Audio FX` and `MIDI FX` for
  each kind there is one of (`folders()` in `schwung/module_plugin.cpp`),
  rows tagged SCHWUNG. Where Melodee installs modules itself
  (`Device::on_card`: the MPC; its `PluginKind::more`) the folder is there
  with none installed too, and ends with a Get more row (`PluginFile::more`,
  the rack's `more_row()`), which opens GET MORE (below); with no card the
  picker lists that row alone, saying "Needs a card". The Move has neither:
  its own Schwung Manager installs. A MIDI effect is listed in the MIDI FX list by
  itself and refused elsewhere (MIDI FX only, `insert_why()`). Synths and
  audio effects open at 44.1 kHz, the rack converting as for Open MPC
  (`fixed_rate`); MIDI effects at the device's rate (`midi_fx.*`:
  `process_midi` a message, `tick` once a block). On the MPC sound
  generators also get Melodee's Start, Stop and clock as MIDI
  (`Device::sounds_clocked`; Breakbeat plays from it). A project keeps each
  module's values, its preset, a synth's `state` and its pages' places.
  Pages: above, "A plug-in's own screen", and `schwung/host.js`.
- **The tab**, Get more on the page, with Schwung's side and Ellic Studio's
  (below, "Ellic Studio's plug-in list") (`web/schwung_routes.*`,
  `web/static/modules.*`): GET `/modules`, `/modules.js`, `/schwung/state`; POST `/schwung/refresh`,
  `/schwung/install?id=`, `/schwung/remove?id=`, `/schwung/update-all`,
  `/schwung/upload?name=` (the body a `.tar.gz` or `.tgz`, streamed onto
  the card). A post answers 202 once queued, 400 an id or file name it
  does not take, 409 the card away or the queue full, 413 an upload larger
  than a module may be (1 GB), 507 no room on the card; each needs
  X-Melodee. Without a manager (melodee-move) every one is 404 and no menu
  has the tab (`bundled_reply()`).
- **GET MORE** (`pages/modules_page.cpp`, `shell/module_jobs.cpp`,
  `shell/module_list.*`, PageId::Modules): the manager on the MPC's own
  screen, opened from the picker's Get more row for the picker's slot:
  synths for an instrument, audio effects for an effect slot, MIDI effects
  for a MIDI FX slot, in the catalog's order, installed ones included, then
  those no slot here takes (Move only, kinds Melodee does not host). It
  reads `Manager::state()`, a typed `ManagerState` (`schwung/manager_state.h`)
  that `state_json()` is rendered from, so the screen and the page say the
  same facts: every 250 ms on the MIDI thread while the page is open, a job
  runs or a LOAD waits (`Context::modules_tick()`), the manager's lock held
  only while it copies. Its words are the tab's (`module_list.cpp`: the
  step and the bytes while downloading, "Installing" where the size is not
  known; Queued, Removing next; Update, Install again, Installed, Move only,
  Can't run here; the why lines, needs, Python and its sizes). B3 queues
  `install()` (UPDATE, INSTALL AGAIN as the tab offers them) or, once
  installed, LOAD: the rack lists the module's kind folder on its own
  thread (`browse()`), and the row named by the module's folder is chosen
  as Push in the picker would (`choose_plugin()`), into the slot the picker
  was opened for. B2 asks (Ask::RemoveModule) and queues `remove()`;
  refused, with a notice, while `needed_by` names an installed module. A
  job's end is a notice, and the header's job pill says it on other pages.
  Offline (`network` "offline" and no live catalog) the card's copy is
  listed with its age; INSTALL shows the tab's steps to share the
  computer's internet, TRY AGAIN refreshes; with no catalog the same steps
  stand in for the list. Nothing there waits for the network or the card:
  jobs are the manager's, listing the rack's.
- **The manager** (`schwung/manager.*`), started where modules live on a
  card (`Device::on_card`): its own thread, one job at a time; the page
  and GET MORE only queue and read `state()` / `state_json()`. `module-catalog.json`
  (raw.githubusercontent.com) and `release-metadata.json` (Schwung's
  catalog site) are kept 5 minutes, the last good copy in
  `Melodee/Schwung/manager-cache/` with its age; lists take 15 s and 8 MB
  at the most, an archive ends after 30 s with nothing coming or 30
  minutes in all. Install takes what `requires_modules` names first, the
  module's `release.json` on its default branch, else
  `releases/latest/download/<asset>`; stable releases only. `catalog.cpp`
  decides what is offered: `sound_generator`, `audio_fx` and `midi_fx`;
  `tool` and `overtake` are Move only; `min_host_version` is compared with
  1.10.0, the Schwung whose code Melodee carries; `not_working` lists
  modules found not to work on the MPC, with the reason the tab shows:
  structor (it crashes Melodee), streamrtsp (its phone must be on the
  device's own network) and airplay (it needs the Move's AirPlay helper and
  Avahi, which the MPC lacks). `tools/schwung_check.py` runs the catalog's
  modules in the build image. An upload goes to `manager-cache/upload-<n>.tar.gz` and installs
  alone, without what it needs. A module's settings (its
  `settings-schema.json`'s password items: keys, tokens) are typed on the
  tab and written by a job of their own into its `secrets/<key>.txt` (mode
  0600 where modes are kept), as Schwung Manager does; the state says
  whether one is kept, never what. A module reads them as it starts, so a
  key saved is used from its next load; its RAM copy's `secrets` is a link
  to the card's folder, there or not.
- **A Python of its own** (`schwung/python.*`). Webstream (`needs_python()`)
  runs Python for every search and every play; the MPC has none. Its
  install fetches python-build-standalone's cpython 3.13.18 (release
  20261215, aarch64-unknown-linux-gnu, install_only_stripped, 27,388,148
  bytes, SHA-256 pinned in `python.cpp`) from GitHub through the same
  client and limits, no more than its pinned length, after the module, as
  one job with one progress. It is copied into RAM through one open, its
  length and sum checked on that copy, which is what is unpacked; a wrong
  one is refused. Refused before that where 160 MB (`python_in_ram`) and
  the 300 MB kept free are not there (`fits_in_memory()`, as for a
  module's copy). An upload of the module fetches it too. The
  installer's hook (`install_archive()`'s `add`) puts it into the
  unpacked module before the swap, so module and Python come in together
  or not at all, and go out together. In RAM (`$MELODEE_SCHWUNG_RUN`,
  `python-<pid>-<n>`, removed after), the release is unpacked without
  tests, tkinter, idlelib, turtledemo, ensurepip, pip, headers and
  libpython, and its own python3.13 (posix_spawn, SCHED_IDLE, `-I -S -B`,
  RLIMIT_AS 512 MB and RLIMIT_FSIZE 128 MB, PR_SET_PDEATHSIG; a
  `python-*` left by a crash is cleared with `stage` at the next start)
  precompiles the standard library into `lib/python313.zip` (unchecked
  hash .pyc, stored) and the module's `bin/yt-dlp` zipapp (refused over
  20,000 files or 64 MB, as its zip declares them, before any is read;
  0.5.1's holds 11 MB) into a new one
  whose start line is `#!/bin/sh` and `exec "${0%/*}/python3"` (0.5.1's
  says `#!/usr/bin/env python3`, which would find the system's). A
  `sitecustomize.py` in the zip spaces the lines the daemon writes to the
  plug-in 4 ms apart (0.5.1's reader takes one line per read). On the card:
  `bin/python3`, `lib/python313.zip`, `lib/python3.13/lib-dynload/` (60
  shared objects) and `lib/python.melodee`, written last, which
  `has_python()` reads; about 41 MB with yt-dlp's precompiled copy. The
  card is noexec: `mpc_device.cpp` stages python3, the shared objects and
  yt-dlp to RAM with the module's other programs, and the module's own
  `PATH` (its `bin` first) finds that python3. In the build image the
  whole Python step takes about 2 s; yt-dlp starts in 90 ms against 355 ms
  as shipped. A Webstream without its Python (an earlier Melodee's) loads
  as before and its row offers **Install again**. Fetched, not shipped:
  nothing of it is in Melodee's build or packages (`THIRD_PARTY.md`).
- **The installer** (`schwung/installer.*`, `archive.*`): a new version is
  unpacked beside the old one (`modules/.installing`), checked and swapped
  in whole, keeping `config.json`, `secrets/` and every file the new
  version does not ship; markers and a carry list make each step one a
  pulled card or a power cut can stop at, and what is in doubt is held in
  `.installing/held/<id>`, never deleted. An archive with a path or a link
  outside its folder, or a device file, is refused; links become copies
  (exFAT holds none), and a name the card cannot hold refuses the install
  with the name, the old version untouched.
- **The view** (`schwung/private_view.*`). Modules name
  `/data/UserData/schwung` and folders beside it in their code. Nothing of
  `/data` is used for them: as a module's libraries, programs and scripts
  are copied into RAM, and as its pages are read, each `/data/UserData` in
  them is made `/run/melodee-d` (the same length, so nothing else moves;
  `alias_user_data()`), a link to a folder in RAM
  (`/run/melodee-schwung/view`). What still names `/data/UserData` (a path
  put together as a module runs) is refused in Melodee's process with
  EACCES and said in the log (`schwung/data_guard.*`: Melodee's own
  `open`, `fopen`, `mkdir` ... exported before the C library's). A mount
  namespace of Melodee's own, made in `main()`, serves the modules' name
  servers alone. In the view `schwung/` (RAM) holds links:
  `shared/`, `shadow/` and `host/` to Schwung's screen code (carried in the
  binary, `tools/schwung_pack.py`, unpacked into
  `/run/melodee-schwung/root` when first wanted); `modules`, `presets`, the
  data folders and files modules write by name (`cache`, `config`,
  `surge-config`, `forge_kits.dat` ...: `wanted[]`) and every other entry to
  the card's `Melodee/Schwung`. Beside it `UserLibrary`, `pianoteq`,
  `war_bells_presets` and every other entry of the card's
  `Melodee/Schwung/UserData` are links there; `breakbeat-samples` is a
  folder in RAM of links (Breakbeat makes links, exFAT holds none);
  `move-anything` is a link to `schwung`. What a module makes under a new
  name is in RAM, gone at the next start. The view holds
  no reference to the card, so lending it lets go as before; the manager
  lets go first (`release_card()`, up to 10 s).
- **Running from RAM.** The card is `noexec`: as a module loads, its ELF
  files and scripts are copied into `/run/melodee-schwung/stage/<n>` and
  the rest linked to the card. Refused with "Not enough memory for it"
  where MemAvailable is less than the copy and 300 MB
  (`memory_reserve`), or `/run` less than the copy and 16 MB. Radio
  Garden takes about 133 MB, Webstream about 390 MB. A module with
  programs of its own, or libraries it opens itself, is told its RAM copy
  as its folder. SIGPIPE is ignored from the first copy on, so a module
  writing to a program that has gone gets EPIPE.
- **The internet** (`net/usb_lease.*`). The MPC's `usb0` is
  192.168.155.1/28 with a DHCP server and no router. A computer that
  shares its internet answers DHCP in a range of its own (macOS
  192.168.2.1, Windows 192.168.137.1, Linux 10.42.0.1). Every 30 s while
  no one answers ARP in the MPC's own range, at once when the cable comes
  up or the tab asks (`need()`, Try again), BusyBox `udhcpc` asks for a
  lease: a second address on `usb0` (label `usb0:melodee`) and a default
  route (metric 2048, protocol 77), for this run only, taken away when
  the lease ends or Melodee stops; 192.168.155.1 and its DHCP server stay.
  The lease's router is looked at every 10 s while it is held, and 5 s
  after the start of a look it did not answer; three looks unanswered end
  the lease, about 13 s after the first and 23 s after the computer went
  at the most. melodee.local answers each computer with the address in
  its own range (`web/mdns.cpp` `address_for()`).
- **A USB Ethernet adapter** (`net/adapter.*`), while the port is a USB
  host. The firmware's connman configures it; Melodee reads its state every
  2 s (`find_adapter()`: an Ethernet interface under a USB device, never the
  gadget's). Online, the manager fetches with no lease. SYSTEM's NETWORK row
  and the NETWORK page (PageId::Network) show it.
- **An iPhone's internet** (`net/iphone_tether.*`), while the port is a USB
  host and an Apple phone (05ac:12xx) is on it. The kernel has no driver for
  its tethering, so two programs do the work: `usbmuxd` (libimobiledevice's)
  pairs with the phone, and `iphone-link` (`tools/iphone/iphone_link.cpp`)
  joins its tethering interface to a TAP interface, `iphone0`, which connman
  configures. From there it is an adapter like the other
  (`find_adapter()`), with the same rules for the PIN, melodee.local and
  Screen Mirror; with both as far, the Ethernet adapter comes first.
  - The programs are in the card folder's `iphone/`
    (`autorun/melodee/iphone/`), or beside the app in RAM after `device.py
    start`, and are run from copies in `/run/melodee-iphone` (0700). Without
    them an iPhone is ignored.
  - `IphoneTether`'s own thread starts both when a phone comes, and ends them
    when it leaves, the port turns back or Melodee ends (a crash too:
    PR_SET_PDEATHSIG). One that fails is started again after 5 s, then 10,
    up to a minute.
  - `iphone-link` writes its state to a pipe, a word a line
    (`net/phone_state.h`): starting, trust, hotspot-off, connecting, online.
    Paired means that the phone sent something on the tethering interface
    (what Linux's ipheth goes by), or that usbmuxd holds a pairing record for
    it; a record with 5 s of silence counts as waiting for Trust.
  - Pairing records hold keys. usbmuxd uses them in RAM
    (`/run/melodee-iphone/lockdown`, 0700); Melodee reads them from
    `Melodee/iPhone` on the card when a phone comes, and writes new or
    changed ones back when the phone is paired and when it leaves. Nothing is
    on internal storage: without a card's own mount nothing is written, and
    the phone asks for Trust again. Versions 1.0.0 to 1.0.3 kept them in
    `/data/melodee-iphone`, which this one neither reads nor removes.
    usbmuxd's output goes to `/dev/null`, since it names the phone's serial;
    Melodee's log has the state words only. Delete `Melodee/iPhone` to forget
    every phone.
  - A prototype of both programs was tried on firmware 1.3 with iOS 27.
    Firmware 1.4 has not been tried.
- **A computer left with no address** (`UsbLease::relink()`). A Mac that
  stops sharing can keep no address on the cable: IPConfiguration still
  holds the lease it had from the MPC's server before sharing began and
  asks again only when the interface's link changes, as on a replug. So
  the first look after a lease ended for its router (its silence, or the
  look `need()` asked for), where no one answers ARP in 192.168.155.0/28
  either, takes `usb0` down for 5 s and up again, once (never while a
  lease is held or someone answers in the range, not again until another
  lease has ended so, and never for a NAK, a lease udhcpc could not keep,
  the cable or `stop()`). f_ncm tells the computer
  "disconnected" and "connected" on that (`ncm_close()`/`ncm_open()`); the
  USB audio, MIDI and card functions are untouched. systemd-networkd (255)
  manages `usb0` with `ActivationPolicy=always-up`
  (`/usr/lib/systemd/network/50-usb-gadget.network`) and raises a link
  taken down at once, so it is told to leave the link alone first: the
  .network its answer names (`networkctl --json=short status usb0`) gets a
  drop-in of Melodee's,
  `/run/systemd/network/<its name>.d/melodee-relink.conf` with
  `[Link] ActivationPolicy=manual` (folder 0755, file 0644; a folder that
  was there stays, others' drop-ins are not touched), `networkctl reload`,
  and its answer is read until it says `manual`, 2 s at the most
  (`LeaseSetup::policy_ms`); else that is logged once and the link left
  alone. Once the link is up again the drop-in goes (its folder too where
  made for it and empty) and networkd is reloaded; a refused reload is
  tried again every 2 s. With no networkctl, no networkd answering, or a
  policy of `manual` already, the link goes down and up with nothing
  written. The kernel keeps 192.168.155.1/28 while the link is down;
  networkd sees the carrier go and come as on a replug (its DHCP server
  with it), ksmbd's socket on `usb0` goes and comes, and the mDNS responder
  joins its group again. `/run/melodee-net/down` names the link and the
  drop-in while they are to be undone: `stop()` undoes them first. Before
  networkd is told, a guard starts, `/bin/sh` as `melodee-relink` in a
  session of its own, with nothing of Melodee's open and no
  PR_SET_PDEATHSIG: it sleeps 8 s (6 s with no networkd to tell), then
  runs `ip link set usb0 up`, removes the drop-in and runs `networkctl
  reload`, at once on SIGTERM (systemd stopping the unit when Melodee's
  process ends), and Melodee kills it once all that is done. Both killed,
  the next start does it. Logged as "the link goes down for 5 s and up
  again" once the down took and held; a down that fails is logged as such,
  and a link something else turns on again as that, with no pause. Within
  about 34 s of sharing turned off, 26 s on average (half of the 10 s, 13 s
  of looks, 1 s of ARP, networkd told, 5 s down, about 2 s of DHCP);
  measured on the MPC with a Mac and the drop-in put there by hand: 26 s.
  Unplugging the cable is the fallback.
- **Who the page answers** (`WebApp::only_from()`, `UsbLease::may_ask()`):
  loopback, the lease's router, and in 192.168.155.0/28 anyone while no
  lease is held, only the router's hardware address while one is; others
  get 403 ("Only the computer joined to the MPC by its cable"). File
  sharing (SMB) and Screen Mirror's stream (port 8090) are the base's and
  answer anyone on the network the computer shares to; a device that
  forges the computer's addresses is not told apart. A Mac that shares has
  no address in 192.168.155.0/28, so 192.168.155.1 does not answer it, and
  firmware 1.3's SSH (listening there alone) cannot be reached:
  `device.py` needs sharing off. Turned off, macOS can be left with no
  working address on the cable (A computer left with no address, above).
- **Names and HTTPS** (`net/https.*`). Fetches go through the MPC's own
  `libcurl.so.4`, opened at run time (none: each fetch fails with
  NoLibrary), https only, certificates always checked against the
  system's CA bundle; a refusal before 2026 says the clock is wrong. The
  MPC's `/etc/resolv.conf` names connman's resolver on localhost, which
  knows nothing of `usb0`: libcurl is told the lease's name servers
  (CURLOPT_DNS_SERVERS), and in Melodee's namespace alone a file naming
  them (`/run/melodee-schwung/resolv.conf`) is shown in place of the one
  `/etc/resolv.conf` leads to, for the programs modules start
  (`give_name_servers()`).
- **Tests' settings.** `$MELODEE_SCHWUNG_CATALOG`, `_METADATA`, `_RAW` and
  `_GITHUB` name other sources, `$MELODEE_NET_PLAIN` the plain-http origins
  allowed, `$MELODEE_NET_CA` a CA bundle, `$MELODEE_CURL` the library;
  `$MELODEE_SCHWUNG_RUN` stands in for `/run/melodee-schwung`,
  `$MELODEE_SCHWUNG_MEMINFO` for `/proc/meminfo`, and
  `$MELODEE_SCHWUNG_CUT=<step>` ends an install at a step, as a pulled card
  would.
- **Not covered.** As for every plug-in, a module's values take no undo
  and no Motion. Schwung's My Presets names a preset on Schwung's own
  keyboard (encoder, push, B1 cancels), not Melodee's naming screen.
  Webstream's own Python is not yet tried on the MPC (only in the build
  image, through `tools/schwung_check.py`).
- **On the MPC** (2026-12-17): a four-note chord takes about 80 % of the
  audio time in Helm, 60 % in Vial, 37 % in Surge XT. A module removed
  while a project uses it plays on until the project is closed; opened
  again, its slot stays, silent (NOT INSTALLED), and comes back with its
  state once the module is installed and the project opened again.
  Installing, reinstalling and removing modules while the song plays does
  not disturb it.

## Ellic Studio's plug-in list

Plug-ins for the MPC found, installed, updated and removed by Melodee itself
(`store/`), beside Schwung's modules and on the same pages. Design:
[the spec](superpowers/specs/2026-12-17-ellic-plugin-list-design.md). The
user's side: [Get more plug-ins](guide/plug-ins.md#get-more-plug-ins).

- **The list** (`store/list.*`):
  `https://ellicstudio.com/releases/list/plugins.json`, its Ed25519 signature
  beside it as `plugins.json.sig`, made with Melodee's release key. It is
  used only where the signature verifies under the public key in the binary
  (the MPC's `openssl`, as for a release) and its `serial` is not lower than
  the held one's, so an old list cannot come back. An entry names a zip on
  GitHub with its size and SHA-256, the plug-in's folder, its main library's
  SHA-256 (how an installed copy is known to be that version), the folders an
  update keeps, and its companion panel.
- **The store** (`store/store.*`): its own thread, one job at a time,
  started where plug-ins live on a card (`Device::on_card`: the MPC). Its
  calls and its state's shape are `schwung::Manager`'s
  (`schwung/manager_state.h`), so GET MORE and the page read both. The list
  is kept 5 minutes, the last good copy on the card.
- **On the card** (`store/plugin_installer.*`). The list and downloads are in
  `Melodee/Cache/plugin-list/`. A plug-in is unpacked in
  `Melodee/Plugins/.melodee-store/` and renamed into place; a change cut by a
  pulled card is finished or undone when the card is back. `.melodee-files`
  in the plug-in's folder names the files the install put there: an update
  and a removal leave the others. Once an install has unpacked, the plug-in's
  folder is looked at again with the folders' lock held: anything written,
  added or gone there since is a refusal, nothing changed. A copy without
  that record (copied by hand) is removed whole but for the list's `keep`
  folders, and the question before it says so (`takes_all`). The yes carries what the question said: where that
  was that added files stay, and the copy there has no record by then, the
  store refuses. Update all leaves copies without a record out; each has its
  own UPDATE. Panels go to `Melodee/Plugin Screens/`.
- **On the MPC.** The Plugins list ends with a Get more row for an instrument
  or an effect slot, none for MIDI FX; it opens GET MORE
  (`pages/modules_page.cpp`) on this list (`UiState::modules_source`), the
  GreasyCratez effects in a folder of their own.
- **The page's routes** (`web/schwung_routes.*`, `store_request()`): GET
  `/store/state`; POST `/store/refresh`, `/store/install?id=`,
  `/store/remove?id=`, `/store/update-all`. A removal whose question said
  that added files go too says `&takes_all=1`. They are answered by the code
  that answers `/schwung/`, with the same codes, behind the same checks (who
  may ask, the PIN, the host, X-Melodee on posts). There is no upload and no
  setting. The state has two fields Schwung's has not, `takes_all` and
  `size`, and no `host_version`; `subcategory` is the list's group. Without a
  store every one is 404.
- **Tests' settings.** `$MELODEE_STORE_LIST` names another list (its
  signature at the same address with `.sig`), `$MELODEE_STORE_GITHUB` stands
  in for `https://github.com`, `$MELODEE_OPENSSL` names the openssl, and
  `$MELODEE_STORE_CUT=<step>` ends an install at a step, as a pulled card
  would. `$MELODEE_NET_PLAIN`, `$MELODEE_NET_CA` and `$MELODEE_CURL` are as
  for Schwung's manager.
- **Check.** `melodee --melodee-store WORK LISTS SERVED KEY`
  (`store_check.cpp`, run by `tests/test_store.py`) goes through GET MORE on
  a real shell against stand-in servers: install, LOAD, update, a missing
  panel, remove, the card pulled, offline.

## Files on the card

- `Melodee/Projects/**.mldp`: tagged sections, so older files stay
  readable and only what differs from empty is written (`EVNT` events,
  `MOTK` each clip's motion, `MOTL` which of its points go in a line (older builds skip it: they hold) (older files' `MOT2` / `MOTP` / `MOTW` land in their clips), `TIME`, `PAD4` / `KITX` / `PMUT` kits,
  `KNFX`, `CMPR`, `PFXP`, `FADR`, `CHAN` (a track's clip chain), `KEPT` (punches kept with a clip), `MIDC`, `MIDT`, `PVER`, `PTCH` (notes' pitches on a kit pad), `SLCE` (slice notes recorded on Chop: each note's slice), `SNDS` (a track's
  four sends; TRAK keeps the largest for older builds), `LVLE` (16 Levels' ends) and the rest; a
  MIDI track is None in `TRAK` and MIDI in `MIDT`, a PLUGIN track None in
  `TRAK` and itself in `PLGT`, so older builds load them empty; `PLUG` holds
  each plug-in's path and state). Saved beside
  the file, then renamed into place.
  A project's samples are `SMPL` sections, the slot in one byte, for its
  first 64 slots, and `SMPX`, the slot in two, for the slots past them
  (an instrument's zone trims likewise: `ZTRM`, `ZTRX`). A file of 64
  samples or fewer is written as it always was. A build that holds 64
  samples a project (v0.2.2 and older) opens a file with more: it skips
  `SMPX`, so the pads and layers on the samples past the 64th open empty,
  and the rest of the project plays. Saving the project from that build
  writes it without those pads; to keep them, do not save it there.
- `Melodee/Sounds/<name>.mlds`: a sound's values and mod routes.
- `Melodee/Plugins/`: plug-ins (above, "Plug-ins"). Written by the zips'
  installer and the store alone: `.melodee-store/` there is the store's work
  folder, `.melodee-files` in a plug-in's folder its record of the files it
  put there (above, "Ellic Studio's plug-in list").
- `Melodee/Cache/plugin-list/`: the last good plug-in list with its
  signature (`plugins.json`, `plugins.json.sig`), a zip while it comes
  (`download.zip`) and the companion panels' zip (`panels.zip`). May be
  deleted.
- `Melodee/Plugin Data/`: the plug-ins' home: their presets and settings
  (above, "Plug-ins").
- `Melodee/Schwung/`: Schwung's folder as modules see it through the view
  (above, "Schwung modules"): `modules/<sound_generators|audio_fx|midi_fx>/<id>/`
  as Schwung lays them out, `presets/<id>/` (My Presets), the data folders
  and files modules write by name (`config`, `cache`, `module_data` ...),
  `UserData/` for what modules keep beside Schwung's folder
  (`UserLibrary`, `pianoteq` ...), and `manager-cache/`: the last good
  catalog and release metadata, and an archive while it comes. Made when
  a module is first installed or loaded; never on internal storage.
- `Melodee/settings`: Melodee's settings, MIDI Config, Input Config, the
  favourites, the project to open at start (`start=`) and the one last
  opened or saved (`last=`), opened at start when none is set. Written
  when its text changed, beside it and then in its place, and on the card
  itself before the write is done (`shell/whole_file.h`), as the project
  files are: a hard reboot leaves the old file or the new one.
- `Melodee/Usage/usage-<unix time>.txt`: the usage log, only while
  Settings' K2 USAGE LOG (on the doors) is on, a file each start
  (`shell/usage_log.h`; `usage_log=` in the settings). Lines for pages
  opened, presses, knobs and wheel turns that changed nothing on a page
  (the UI state compared byte for byte, with the edits kept and commands
  sent, from a button's press to its release), undo and redo with the time
  since the last edit, MENU picks and lesson steps; no names. Written by the
  project store's thread every 10 s; `tools/usage_report.py` ranks them.
- `Melodee/Samples/`: loaded from anywhere under it; Melodee writes
  `Recorded/`, `Edits/` and saved samples there, bank files in `Banks/`,
  committed loops in `Looper/`, expansions in `Expansions/`, auto sampled
  programs in `Keygroups/`, and a sample's stems in `Stems/`
  (`samples_folder()`, model/card_folders.h). Older builds wrote these to
  `Samples/` at the card's top: still browsed, and a project's sample saved
  there opens from the same place in `Melodee/Samples` once it is moved
  (`card_sample_path()`, followed as each slot loads; the project saves the
  new path).
- `autorun/melodee/stems/`: the program Stems runs and its model (above,
  "Stems"), part of the release.
- `Melodee/Cache/*.f32`: an instrument's FLAC, Ogg, AIFF and SoundFont
  samples decoded for streaming at their own rate (WAV files are streamed as
  they are), named by the source's name, size and date; the least lately
  played go past 4 GB, and any not played for 30 days. Safe to delete: they
  are made again. Files from earlier builds (decoded to 44.1 kHz) are no
  longer read: each instrument is decoded again once, and the old files age out.
- `Melodee/Cache/*.wav`: a kit pad's MP3, FLAC, Ogg or AIFF sample longer
  than 10 s as a PCM WAV at its own rate, read from the card as it plays
  (above, "Sampler"). Named, counted in the 4 GB and aged as the `.f32`
  files are. Safe to delete: each is made again when its sample next loads.
- `Melodee/Projects/**/<project> Loops/Loop N.wav`: a project's loops.
  `Melodee/Mixdowns/` holds song mixdowns, `Melodee/Stems/` stems,
  `Melodee/MIDI/` MIDI files, `Melodee/MPC 3/` and `Melodee/Ableton/`
  exported projects, `Melodee/SysEx/` a MIDI track's `.syx`
  files (`SysEx/` at the card's top, where older builds read them, too).

Melodee makes no folder at the card's top: what it writes is under
`Melodee/`. `autorun/` is the release's, which the stock firmware starts;
so is `autorun.sh` at the card's top, the only autorun firmware 1.4 runs
(`base/install/top-autorun.sh`: it runs `autorun/autorun.sh`).

Nothing is created on the card until something is saved. On a host,
`$MELODEE_PROJECTS`, `$MELODEE_SAMPLES`, `$MELODEE_INTERNAL` and
`$MELODEE_INTERNAL_PROJECTS` stand in for the card and the internal drive;
`$MELODEE_STEMS_ENGINE` names the Stems program, `$MELODEE_STEMS_MODEL` its
model and `$MELODEE_STEMS_WORK` the folder it works in.

## Remote

`python3 device.py ctl ...` reaches the runtime's commands (HARDWARE.md)
and Melodee's:

- `melodee-press [shift+]BUTTON`: a press (`play`, `seq`, `wheel-push`,
  `top-left` ...); `wheel+N` / `wheel-N`; `pad1`..`pad16`, also with a
  button held around it (`shift+pad5`, `erase+pad5`, `pad-bank+pad5`,
  `mute+pad5`); `hold-BUTTON` / `release-BUTTON`, `hold-padN` /
  `release-padN`; `k1=V`..`k3=V`, `shift+k3=V`, `fader=V` (0..127).
- `melodee-looper status | on | off | rec|toggle|halt|now|undo|clear N |
  length N 1-16|free | feedback N 0-1 | level|pan|send|bus N V | mute|solo N
  0|1 | quantize bar|beat|off | then play|overdub|stop | source N
  input|track M|loop M|mix|rear [l|r]|usb [l|r]|mic | latency FRAMES|auto |
  transport follow|free |
  commit N [note]` (docs/LOOPER.md).
- `melodee-render [serial|parallel]`: the render workers left asleep (the
  audio thread renders alone) or used again, from the next block.
- `melodee-usb-input`: USB-C in as JSON (`UsbAudioInput::json()`): whether
  the computer is locked to the MPC's clock, the pitch it is asked to send
  at, the ring's target and lowest fill, underruns (base/docs/HARDWARE.md,
  Input recording showcase).
- `melodee-usb-host [status|on|off]`: the USB-C port's role, as Settings'
  SYSTEM page USB HOST row (shell/usb_host.h). `on` and `off` only ask:
  the service thread switches the port and the row follows its answer
  (`shell/usb_host_plan.h`, issue 170: a second after the last press or
  command, two seconds after the last switch, and not at all when the port
  has that role already).
  While the port is a host, SSH over USB-C is gone; `off` brings it back.
  A USB audio device on the port (snd-usb-audio, base's
  `find_usb_host_pcm()`) is Input Config's USB source while the port is a
  host (InputRoute starts USB-C in on "host" instead of "auto"), and plays
  the USB mix (MelodeeApp's `host_out`, base's UsbAudioOutput on "host").
  Its MIDI ports come in as any USB MIDI device's. The USB DEVICE page
  (SYSTEM, DEVICES, Push; PageId::UsbDevice) picks the card (base
  `list_usb_host_cards()`, opened as "host:<id>") and sets Settings'
  UsbDevOut / UsbDevLevel / UsbDevGain, kept per card name as `usb_device=`
  lines: OUT TO routes the main mix (after MAIN VOLUME, at OUT LEVEL) to the
  jacks, the device or both; IN GAIN scales InputRoute's host block.
- `melodee-midi [usb] HEX...`: one message into the input path, as if from
  the External (or USB) port. `melodee-midi panic`: MIDI Config's MIDI
  Panic.
- `card-share [on|off|force]` (the runtime's): SD card access from the
  remote; Melodee opens its page as if B1 had been pressed there.

`status` adds Melodee's fields: `melodee_playing`, `melodee_dropped`,
`melodee_render_threads`, `melodee_render_load` (the recent peak block's
time against its budget, tenths of a percent), `melodee_render_parallel`
(blocks the workers helped with), `melodee_dropout_track` and
`melodee_dropout_load` (at the last dropout the busiest track, 1–16, 0
none, and its share of a block in tenths of a percent), `melodee_guard`
(voices the overload guard stole / blocks it lightened), the
page and track, the lit buttons (`melodee_buttons=seq:2,stop:1`, 1 faint,
2 bright) and pads (`melodee_pads=2:t4`: hue and rung, Pad lights above), the meters (`melodee_meter=3,1,out`:
left and right as masks, bit 0 the bottom LED, then `out` or `in`); the sequencer (`melodee_rec`,
`melodee_count_in`, `melodee_position`, `melodee_timed` (notes played by
hand on their frame / after it / the latest by, frames), `melodee_pattern_ticks`,
`melodee_events`, `melodee_q`, `melodee_first_tick`, `melodee_signature`,
`melodee_ticks`, `melodee_song_bar`, `melodee_song_clips`); Step Edit
(`melodee_step`, `melodee_event`, `melodee_event_tick`); `melodee_ask` (0
none, 1 erase a pad's events, 2 erase a lane, 3 reset settings, 4 new
project, 5 take the card back); `melodee_motion` (the clip's points); the last pad
(`melodee_last_pad`, `melodee_pad_loop` .. `melodee_pad_gain`,
`melodee_pad_slots`, `melodee_pad_start`, `melodee_pad_end`,
`melodee_pad_name`; roadmap P3's `melodee_pad_layers`, `melodee_layer_play`,
`melodee_pad_xfade`, and the selected track's voices heard
`melodee_voices` with the sample slots they play `melodee_voice_slots`), 16 Levels (`melodee_levels`, `melodee_levels_kind`);
Chop (`melodee_chop_*`); the browser (`melodee_files`,
`melodee_file_cursor`, `melodee_drive`, `melodee_preview`,
`melodee_folder`); input and renders (`melodee_take`,
`melodee_take_frames`, `melodee_rec_pad`, `melodee_rec_cuts`,
`melodee_input`, `melodee_input_engine`, `melodee_monitor`,
`melodee_monitoring`, `melodee_threshold`, `melodee_speaker`,
`melodee_recall_frames`, `melodee_render`, `melodee_render_frames`,
`melodee_rendering`, `melodee_resample_pick`); Knob FX and the compressor
(`melodee_knob*`, `melodee_rec_fx`, `melodee_comp*`); Pad FX and Flex Beat
(`melodee_punch_bank`, `melodee_engaged`, `melodee_latched`,
`melodee_punch_selected`, `melodee_punch_slots`, `melodee_live`,
`melodee_flex*`); the fader (`melodee_fader_*`, `melodee_wheel`,
`melodee_takeover`); MIDI (`melodee_midi_in`, `melodee_midi_out`,
`melodee_midi_last`, `melodee_clock_*`, `melodee_ext`, `melodee_ext_tempo`,
`melodee_cv_*`, `melodee_mtc*`, `melodee_midi_late_us`; MIDI tracks'
`melodee_midi_track_out`, `melodee_midi_last_out` (its three bytes, hex),
`melodee_midi_last_dest` (1 External, 2 USB-C, 3 All USB),
`melodee_midi_panics`; MIDI Config's rows
`melodee_midi_port` .. `melodee_midi_row`); undo and projects
(`melodee_undo`, `melodee_redo`, `melodee_undo_last`, `melodee_seq_held`,
`melodee_map`, `melodee_gesture`, `melodee_engine`); SD
card access (`melodee_card` 0 home, 1 lending, 2 lent, 3 returning;
`melodee_card_note`, the reason a lend did not start, `CardNote`;
`melodee_card_ejected`, `melodee_card_locked`); the Looper (`melodee_looper`,
`melodee_loop_quantize`, `melodee_loop_then`, `melodee_loop_transport`,
`melodee_loop_latency`, `melodee_loop_memory`, and `melodee_loop1` ..
`melodee_loop4`: state, length, place, bars, layers, undo, source, feedback,
tempo, stretched, fitting, pending); plug-ins (`melodee_plugins`: each
entry in use as entry:state:name:format:load, the load in tenths of a
percent of a block, `none` when there are none). The runtime's own
`card_share=` says the same from the base's side.

## Previews

`build/melodee --melodee-preview DIR [PAGE]` draws every named page at
1× and 2× (the 2× ones line up with the 640 × 480 boards); the names are in
`src/melodee/tools.cpp` (`cardrow`, `cardaccess`, `cardejected`,
`cardlocked`, `cardnocomputer`, `cardnone`, `miditrack` and `midipanic`
among them).
`--melodee-sound FILE.wav` renders two bars of a starter project (its kit's
beat on three drums made for the check; its synths are plug-ins, not loaded
there) and
checks the level. `./build.sh` runs both. The preview also checks text:
anything asked for under 11 px, wider than its box, in a box shorter than its
size, a header whose two sides meet, or a notice of more than three words
(N9-A: a glyph and one to three words, `shell/notice.h`; `tests/test_notices.py`
checks every `notice(...)` call in the source the same way) prints a
`MELODEE_TEXT` line, and any such line fails the run. So does text whose ink overlaps another string's, is
partly covered by a later fill, is cut by the clip or the screen's edge, or is
a word cut short of a longer one measured just before it (the FM-1 render
lint's checks; text a sheet covers whole is not counted). A few moments in
motion are known and print `MELODEE_TEXT_KNOWN` instead (`known_text` in
`src/melodee/tools.cpp`).
It checks the controls too (`shell/controls_rules.h`): the B1-B3 row and
K1-K3 cards each preview drew go into `DIR/controls.tsv` (with all pages), and
a break prints a `MELODEE_CONTROLS` line and fails the run: BACK (or the Back
icon) anywhere but B1; send cards out of SEND, BUS, RETURN order (Motion's
lanes aside); a SEQ hub page (Scenes, Clips, Roll, Motion, Mod) without
SCENES or CLIPS / ROLL or TRIG / MOTION, MOD, MACRO or none, or without dots
under B2; an effect chain page without MIXER / none / FX. The hub
rows count only with nothing over them: Shift, a held key, a sheet, a
question, a picker, the MENU, Name, Exit, a lesson, or a Looper loop's chain.
The marks on B1-B3 (Key and card marks, above), where Melodee draws the row itself:
each page with nothing over it is drawn a second time with Shift held (the
tsv's `shift` column). A break is a key whose label changes with Shift but has
no Shift arrow, an arrow on a key with no Shift job, or arrows that differ with
Shift held; a key with both an LED and a bar, on either row (Stage's FOLLOW,
CLOUD, ARP and CHORD aside); and a key whose glyph, label, LED and arrow are
wider than the key less 4 px (`key_group_max`).
Same idea, same knob ((b) step 7): START anywhere but K1 or END anywhere but
K2 (ZOOM START / ZOOM END too); Q ("Q", "A2 Q", not a plug-in's "Low Q") or
RATIO anywhere but K2, THRESH beside RATIO anywhere but K1; CUTOFF and RESO
shown together but not as CUTOFF / RESO / TYPE or none (Motion's lanes
aside); PREVIEW anywhere but B2 (the stock browser's B3); a VOLUME or KIT
VOLUME card (LEVEL; the stock profile prints VOLUME); an INPUT card
(SOURCE). The host tests check that the Filter insert's and the kit filter's
types are a pad filter's names (LPF2, BPF2, HPF2).

## Installing

`python3 device.py install-sd --app melodee` (see README) starts it from
the card at every boot; leaving it returns to stock until the next boot.

### Updates from the card

Melodee installs a newer release zip from the top folder of the card
(`shell/update.*`). The base's `install/sd-update.sh` and
`drivers/sd_update.*` do the install (base docs/APPS.md, "Updates from the
card"). When the card is mounted or returned from a computer, the service
thread runs the script's `check` on each `*.zip` in the card's top folder.
It offers the newest zip whose `RELEASE.sha256` is signed with the key in
`shell/update.h` (`release_key_pem`) and whose VERSION is newer than
`melodee_version()`. A pre-release is older than its release; a git
describe version is newer than its tag.

When playback is stopped and no other sheet is open, Melodee shows
**Update to v0.2.0?** B1 (LATER) closes it; Melodee asks again when the
card is returned from a computer or at the next start. B3 (INSTALL) stops
playback, saves the project if it has unsaved changes, and starts the
install. The update sheet then fills the screen and ignores the controls.
It shows the steps SAVING PROJECT, CHECKING FILE, COPYING TO CARD and
RESTARTING. When the new version has started, its header shows **Updated
to v0.2.0**. If the install fails, the sheet shows UPDATE FAILED and the
reason (for example SD card is full, Invalid update file, Autorun folder is
not Melodee's), the card is not changed, and B1 closes the sheet. If the
new version does not start within 30 seconds, the script restores the
card and restarts the current version, which shows **Update to v0.2.0
failed**. The previous version stays on the card in `autorun/melodee.prev`.
The update only replaces an autorun set up by Melodee's release zip, or
installs one on a card without an autorun. It does not change a card whose
`autorun.sh` starts something else (`device.py install-sd`, MPC Sample
Plugins, a boot menu).

Releases: `tools/make_release.py` adds `RELEASE.sha256` (the SHA-256 of
every other file in the zip) and `RELEASE.sha256.sig` (its Ed25519
signature). It signs with `~/.config/melodee/release-signing.pem` (or
`$MELODEE_SIGNING_KEY`) using OpenSSL 3, and fails if the key does not
match the public key in `shell/update.h`. Back up the signing key:
installed versions of Melodee only accept updates signed with it, and a
new key means installing the next version by hand.

Remote: `melodee-update [DIR|card]` checks for an update now, in DIR
instead of the card (for device tests). `status` adds `melodee_update`
(UpdatePhase: 0 none, 1 saving, 2 checking, 3 writing, 4 starting,
5 failed) and `melodee_update_offer`. Previews: `updateask`, `updating`,
`updatefailed`.

### Web page

While Melodee runs, a computer connected to the MPC by USB-C opens
**http://melodee.local** or **http://192.168.155.1** (`web/`). The name is
answered by Melodee's own multicast DNS responder (`web/mdns.*`: A, with an
NSEC so a computer asking for AAAA does not wait), beside systemd-resolved,
which keeps answering for `mpc-sample.local`; it goes when Melodee stops.
Melodee stops the stock web server
(`az0x-webserver`, Akai's updater) as the page starts and takes port 80; the
base's `restore-stock.sh` starts it again whenever Melodee stops, a crash
too. If port 80 is still held, the page is on port 8080.
It has five tabs: **Device**, **Files**, **Get more** (above, "Schwung
modules" and "Ellic Studio's plug-in list"), **Quickstart** and **Manual**.
**Files** (`web/card_files.*`) lists the card's folders (hidden files and
System Volume Information left out), plays audio files in the browser,
downloads any file, uploads files by button or drop into the folder open
(one at a time, never over a file of the same name: "Kick 2.wav"), makes
folders and deletes files or folders after the browser asks. `autorun/` and
`sample-base/` are not listed and the server refuses any path into them
(their real place, so a link or another case does not reach them either);
the card's top and `Melodee/` cannot be deleted. Paths are checked to stay on the card (no `..`, no hidden parts,
links followed). A change makes the sample browser and the project list look
again. **Quickstart** and **Manual**
are this repository's `QUICKSTART.md`, `GUIDE.md` and `guide/*.md` with
their images, turned into pages by `tools/web_bundle.py` at build time and
carried in the binary (`web/web_bundle.*`, about 5 MB); they read the same
with no internet. The page's own files are in `src/melodee/web/static/`, in
the device's colours and Rubik. **Device** shows the version running, the
card's free space and the plug-ins in `Melodee/Plugins`, and takes two kinds
of zip:

- **Update**: a Melodee release zip. It is written to the card's top folder
  and the card is checked at once, as above. A newer signed release opens
  **Update to v0.2.0?** on the MPC; nothing installs until INSTALL is
  pressed there. The page follows the install and shows **Updated to** the
  new version once it has restarted. A zip that is not a newer signed
  release is deleted again.
- **Plug-ins**: a plug-in zip (a release's `-mpc-sample.zip`). It is written
  to `Melodee/Plugins` and unzipped at once (`unzip_plugins()`); the header
  shows **Plug-in installed** and an open picker lists it at once, its
  cursor on the same plug-in. A folder of the same name is replaced. A zip that will not unzip
  is deleted again. **Installed** below lists them and scrolls; each row's delete button
  removes that entry from `Melodee/Plugins` (`POST /plugin/delete?file=`,
  one name straight in the folder), the header shows **Plug-in removed** and
  an open picker lists without it.

While the port is a USB host or an adapter is online, every device but the
MPC itself gives a PIN first (`net/page_access.*`, `web_app.h`
`asker_for()`): six random digits, shown on the NETWORK page, in memory only
and another at each start. `POST /pin` answers with a session cookie; five
wrong ones close it for a minute; NEW PIN ends every session. Screen
Mirror's stream asks the same rule (base `set_mirror_access()`), again each
second while it is open. File sharing stays on the USB-C cable's
network, and so does SSH on firmware 1.3 (not tried on 1.4, whose kernel
leaves `usb0` there while the port is a host).

Uploads need the card on the MPC (not mounted on a computer). The server
(`web/web_server.*`) serves one request at a time and refuses a Host that is
not an IP address or localhost and any POST without an `X-Melodee` header,
so a web site in the same browser cannot send files to the MPC. A first
install still goes on the card: the stock web page only takes Akai firmware,
and it is there again once Melodee has stopped.

### File sharing

Settings' AUDIO > **File sharing** (key `file_sharing`, on unless turned
off) makes the card a network drive for the computer on USB-C:
`App::file_sharing()` asks the base's File Sharing (`drivers/file_share.h`)
for it under the name MELODEE, and the base serves the card's mount point as
**SD Card** over SMB 2 and 3 while the card is the MPC's. A Mac finds it as
**Melodee** under Network (the mDNS responder adds a DNS-SD `_smb._tcp`
record, port 445 on `melodee.local`, while `session().file_share` is
`serving`) or at **smb://melodee.local**. The name `guest` logs in as a
guest; any other name with an empty password as a user. While the computer
has **SD Card** open, SD card access shows **OPEN ON COMPUTER** and does not
lend the card. Firmware 1.3.0.12 only: on 1.4 the base's module does not
load and `file_share=failed` in `status`.

Limits that are single constants (`model/limits.h`): 16 tracks, 16
clips a track, 8 mod routes, 8192 motion points a clip. Samples have
no such limit (above, "Sampler").
