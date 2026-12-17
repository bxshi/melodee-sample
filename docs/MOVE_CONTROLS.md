# Melodee on the Move: every control

Kerem's rule (2026-11-20): **every Ableton Move key and key shortcut does
what Ableton made it do; Melodee's own jobs take the controls left free.**
It is the rule melodee-sample follows for the MPC Sample's printed labels
(its `docs/MELODEE_PARITY.md`), applied to the Move. This file is the map:
one row a control or shortcut, what it does on the Move, what it does in
Melodee, and where it stands. `src/app/bindings.*` holds the same map as a
table, and `build/controls-tests` checks one against the other (below).

Source: Ableton's Move manual (<https://www.ableton.com/en/move/manual/>,
chapters 2 and 5-17, its Control Reference and its controls figure,
`MoveControls.png`, which names each Shift job and hold) and the Move
release notes
(<https://www.ableton.com/en/release-notes/move-1/>), read on 2026-11-20.
The newest firmware Ableton lists is **Move 2.1.5** (2 November 2026);
release-note changes to controls (Shift + turn for banks since 1.5, Shift +
track button since 1.3, Shift + Step 14 since 1.3, time signatures in 2.1)
are folded in. Where only Control Live Mode gives a control a job, the row
says so: Melodee follows it when the standalone Move leaves the control
free.

## Names

The Move's names are used here; the code's names (`src/move/controls.h`,
after Schwung) differ for some buttons:

| The Move | `move::Button` / input | MIDI |
| --- | --- | --- |
| Note/Session toggle | `Menu` | CC 50 |
| Plus, Minus | `Up`, `Down` | CC 55, 54 |
| Sampling | `Sample` | CC 118 |
| Track buttons 1-4 (top first) | `Row1`-`Row4` | CC 43-40 |
| Wheel: turn, push, touch | `MainKnob`, `MainPush`, `Touch` 9 | CC 14, CC 3, note 9 |
| Volume knob, its touch | `MasterKnob`, `Touch` 8 | CC 79, note 8 |
| Knobs 1-8, their touch | `Knob` 0-7, `Touch` 0-7 | CC 71-78, notes 0-7 |
| Record | `Rec` | CC 86 |

## How the map reads

- **Screens.** *Play* is the Move's Note Mode: the selected track's Device
  View. *Loop* is Loop Mode, *Session* the Patterns grid (Session Mode),
  *Overview* the projects (the Set Overview). *Browser* is a list opened by
  the wheel's push, *list* any menu or sheet the wheel walks (Setup, a
  module's menu, Sample Options), *Chop*, *To Pads*, *Sampling*, *Typing*
  *Canvas* (a module's own page, entered), *Tracks* (the sixteen
  tracks, latched), *Mixer* (Shift + Step 4), *Knob FX*, *Pad FX* and
  *Flex Beat* (Shift + Step 4 again) are Melodee's. A row with no
  screen holds wherever no row for that screen says otherwise; Typing
  takes every control but the Volume knob and Shift + Back.
- **Tap and hold.** A button with a hold job (Note/Session, Undo, the
  track buttons) does its tap job when let go within 0.4 s with nothing
  else used; held 0.4 s it does its hold job; used as a modifier (another
  control pressed while it is down) it does neither. A button with no hold
  job acts on its press (Back too: a press goes up a level at once, and
  held on it goes all the way out). *Long* (long Plus, long Left) is a
  press held 0.4 s; a *double press* is two within 0.3 s.
- **Pads never wait.** A pad sounds from `App::audio_event()` in the cycle
  it was read, whatever the table says. The table decides only what the
  MIDI thread does with it and whether it should sound at all: while a
  modifier that gives pads another job is held (Shift on a kit, Copy,
  Delete, Mute, a step), the MIDI thread sets one atomic the audio thread
  reads, and the pad stays quiet.
- **Pads held are played, not held.** A pad held is a modifier only in a
  row that names it (*Pad held + ...*); anything else used while pads
  sound does its own job, as on the Move: the knobs, the Volume knob (but
  a kit's pad held takes it for its gain), the transport, a step (tapped
  with notes held, it takes them).
- **Status.** *done*: works so in the app today. *next*: in the table,
  not yet done by the app. *core*: part of core's tracks and transport. *wave 2: area*: the area that builds
  it (sequencer, sampling, kit depth, instruments, mixer & effects, song &
  export, looper, MIDI/sync/undo/projects). *free*: no job on the Move and
  none given in Melodee yet. *none*: no Melodee counterpart, and why.
  *runtime*: the runtime answers it itself, outside the table, for every
  app (the power button, src/move/power.h).

## Decisions (Kerem, 2026-11-20)

| Control | Decision |
| --- | --- |
| Knobs on the one app | **Knobs 1-3 are the page's K1-K3, knobs 4-6 their Shift cards, knob 7 the fader's job; knob 8 none** (Kerem, 2026-11-30, the Move running melodee-sample's own shell: docs from melodee-move's ONE_MELODEE.md). **A module's own page gets all eight** (Kerem, 2026-12-11). A page holds what the MPC's holds; where this map names eight knobs on a page (the pad pages, the Mixer's eight strips), the MPC's page and its Shift layer take their place. |
| Loop / Chop | **Loop is Loop Mode** (a pattern's bars on the steps). Chop takes the Move's own door to slicing: **Shift + push on the pad's sample** opens Sample Options, Chop where the Move has Slice, beside Reverse (and Melodee's Trim, Normalize, Save). Shift + Loop stayed free, then took Melodee's SEQ pages (below). |
| Note/Session / Load | **Note/Session switches Play and the Patterns grid.** Load is the Device View's: on Play the wheel walks the track's items (the track, its sound: a kit's last pad or a module's preset, its effects), the **push opens that item's browser** (track types, kits and Schwung modules; samples onto the pad; the module's presets, loaded as the wheel turns; Schwung effects). The pad pages go to **Shift + turn** (the Move's parameter banks). **A Schwung module's item is Schwung's chain editor's box** (Kerem, 2026-11-21, revising 2026-11-20): the push enters its pages (Schwung's behaviour in Melodee's look, `docs/UI.md`), Shift + push swaps the module, Delete + push removes it, Mute + push bypasses it; Shift + turn moves a Schwung effect along the chain. |
| Track buttons / 16 tracks | **The track buttons are the four tracks of the bank in view.** Holding a track button and pressing step 1-16 picks any track (core's mockup A); **Shift + Note/Session** opens the 16-track overview (as Control Live's Session Overview); in Session, Plus and Minus move the bank. Shift + track button stays the Move's track options. |
| Capture / Audio Recall | **Capture is Melodee's Recall** (the notes played, into a pattern), Shift + Capture clears it. **Shift + Sampling is Audio Recall**: the last 25 s of the input onto the next empty pad, as Shift + Sample Record on the MPC. |
| Kit pads | **32 kit pads** (two banks of 16) as today; **Plus and Minus move 16 pads** through the kit's 8 banks (as Control Live's Drum mode). **Shift + Step 8** turns the right 16 into **16 Pitches** of the last pad (Melodee's 16 Levels, Tune), the left 16 staying the kit; Plus and Minus are then the pitches' octave. |
| Shift + Steps 4, 12, 13 | No Move job (no icon): **4 the Mixer** (16 tracks, their effects), **12 the Looper**, **13 Song**. |
| Shift held | **Nothing on the screen**, as on the stock Move: the steps with a Shift job light, Melodee's 4, 12 and 13 too (Kerem dropped the on-screen Shift card from the mockups). |
| Pads | **Two layouts, the user's choice**: **Rows**, the Move's eight a row (1-8 the bottom row, up to 25-32), or **Banks**, two MPC 4x4 banks side by side (1-16 the left bank from its bottom left, 17-32 the right). Every pad job follows it: kit pads and banks, Chop's slices, 16 Pitches, notes, typing, the lights. Notes in Banks run **up the scale in pad order** (reading (a): 1-16 the left bank, 17-32 on up the right). The setting is **global, in Setup > PADS > LAYOUT**, kept in `Move.settings`; **no shortcut**; typing follows the banks. 16 Pitches is the left 4x4 kit, right 4x4 pitches in both layouts (docs/UI.md, "Pads"; docs/ui/pads.png). **A note track on Drums is the two 4x4 banks in both layouts** (Kerem, 2026-11-23: a Move kit is played as the drum track's 4x4). |
| Looper (Shift + Step 12) | **A pad row a loop** (layout A of `docs/ui/looper.png`): L1 the top row beside Track 1; its four left pads record / overdub, play / stop on the boundary (Shift: at once), undo / redo, held to clear; **the right 16 keep playing the selected track**. On the Looper **the track buttons are L1-L4** (select, Mute and Shift + Mute with one, held with the Volume knob its level, as the Move's tracks). **Rec records the selected loop** (Ableton: Rec records the selected track); the wheel picks the loop, **its push opens the loop's sheet** (MORE), Shift + the wheel turns to MIX. The screens as drawn (Kerem, 2026-11-20). |
| Undo, quit | **Undo held 0.4 s opens the undo list** (as Melodee's Shift + − hold on the MPC). **Shift + Back goes back to Ableton's Move app**, as today, and Setup (Shift + Step 2) lists it too. |
| Pad pages (kit depth) | **Nine pad pages on Shift + turn**, after the Play screen's own eight knobs (`docs/ui/kit.png`): TRIM, LAYERS (ZONES on an instrument's pad), TUNE (with Warp, Follow and the kit's warp mode), AMP ENV, PLAY, CLOUD, MIX (with kit volume and COLOUR), FILTER (with its envelope), KIT FILT; Back returns to Play. |
| 16 Pitches (kit depth) | **In key**: the right 16 play the last pad up the project's key and scale from its root (Melodee's 16 Levels Scale, the Move's In-Key), the sample counting as its own note; Plus and Minus its octave. |
| Delete + pad (kit depth) | **At once, nothing asked**, as Melodee and the Move do: the pad's notes in the pattern go first; a pad with none is emptied; an empty pad stays as it is (PAD EMPTY). **Shift + Delete + an empty pad closes the gap**, the pads after it moving down one with their notes (a third press of the same keys no longer moves pads). Copy onto a pad that holds a sample is at once too, one undo step; Copy held, Plus and Minus move the banks, the pad picked kept. |
| Kit pad lights (kit depth) | **Dim, with a flare**: a pad with a sample dim in its colour, bright while it sounds; the last pad bright in its colour, white while held or sounding (a press flashes and fades back); a muted pad dark grey (the Move's dim white); an empty pad off. |
| Effects in the Device View | **The wheel walks the track's effects as devices** (the Move's two a Track Preset): the track, its sound, a kit pad's own four, the track's six, then `+`; the knobs follow the item in focus; the push opens the effect browser (Melodee's families and Schwung's audio effects), **Shift + push the effect's options** (bypass, move, copy, paste, remove), as Sample Options on a pad. **A module's own pages are entered with the push and follow Schwung's** (Kerem, 2026-11-21, replacing 2026-11-20's door): inside, the wheel pages, Shift + the wheel jumps a section, the push is Schwung's click, Back goes up one layer at a time and finally out to the Device View; a page the module draws (Webstream's Browse, Schimera's mouth) is one of them, drawn in place, a door only where Schwung makes it one. |
| Effect shortcuts | The manual gives none; Control Live deactivates a device with Mute + push. **Mute held + push bypasses the effect in focus, Delete held + push removes it, Copy held + push copies it** (and, Copy still held, a push on another slot pastes it). |
| Knob FX, Pad FX, Flex Beat | **Shift + Step 4 again** (on the Mixer) opens Knob FX, again Pad FX, again Flex Beat, then out of the Mixer, back where it was opened (an audit, 2026-12-11: the round ends outside, as Shift + Step 12 and 13 close theirs). |
| USB audio | **No USB audio to a computer beyond Ableton's own** (Kerem, 2026-11-21). Ableton's "Ableton Move Audio" belongs to the XMOS, whose firmware fixes it at 2 in and 2 out, and Melodee reaches the XMOS only with one 16-bit stereo stream (the SPI page), so it cannot gain channels. A second device, an 18-channel UAC2 gadget beside the CM4's USB network (kernel modules built to match the stock kernel, eight stereo submixes), was built and seen on a Mac with 18 inputs, then dropped: a separate device, a root step each boot, the Move's kernel added to. In git history (0a65227, 67ad2f2) should it come back. |
| Mixer | **Shift + Step 4**: knobs 1-8 are eight tracks of the page (the wheel: levels, pans, sends A-D, MAIN, then **EQ and COMP of the track in hand**), **Left and Right 1-8, 9-16, then the submixes S1-S8**; the 16 steps are the tracks: a step selects (an empty track too, no new-track sheet), **Mute held + step mutes, Shift + Mute held + step solos** (as with the track buttons), **Copy held + step, then another, copies a track and Delete held + step deletes one**; on the submixes, steps 1-8 are the submixes S1-S8 (select, mute, solo; Copy and Delete nothing). The push opens the page's chain (the track's, a submix's, a bus's, the master's with its compressor); on EQ or COMP it turns that off or on. **Touching the Volume knob shows the main meter**; **Shift + Mute alone lets the solos go when anything is soloed, else every mute** (Melodee's Unmute everything). |
| Step TRIG (sequencer) | Step held + knob stays the Move's per-step automation (locks). **Step held + wheel push turns the knobs to Melodee's TRIG** for the step's notes (chance, condition, ratchet, ramp, pitch ramp, accent, slide, tie); push again, back to the locks. |
| Melodee's sequencer pages | **Shift + Loop (a tap) opens Melodee's SEQ pages**: Pattern (its push: Half and Double Seq and Speed, the variations), Step entry, Roll, Motion, MOD, Macros, Feel, Follow, Lane and Euclid; Shift + turn the page (on Step Edit, Roll, Motion and MOD, from one to the next; Entry and Euclid through Step Edit's cards); Shift + Loop again goes back. **Loop held is the whole pattern** (2026-12-11): Left halves it, Right doubles it, Shift + Left / Right halves or doubles the speed with the length, Plus / Minus transposes it (held: an octave), the wheel its length. Held with the wheel, Shift + Loop stays the Move's fine length. Chop stays on Shift + push. |
| Fill | **Loop held 0.4 s while playing is Fill**, on Play and in Loop Mode, until it is let go or Loop held does another job (FILL conditions play). Loop tapped stays Loop Mode; Loop held + wheel the length. |
| Tap tempo, metronome on Rec | **On Tempo (Shift + Step 5) the steps tap the tempo, Left / Right halve and double it**; **Workflow (Shift + Step 3) has Metronome: Always / Rec only** (Melodee's metronome Rec). The Move has neither. |
| Track options: MIDI | **Shift + a track button shows MIDI IN and MIDI OUT**, as the Move (1.5) does: MIDI IN is AUTO or a channel 1-16 that plays the track whichever is selected (Melodee's track channel); MIDI OUT is AUTO or the channel its notes go out on, kept in a section of the Move's own in the project (the MPC keeps one channel); a MIDI track's MIDI OUT is its DEVICE channel. |
| MIDI Panic | **No Move key**: MIDI Config's PANIC row (push) and `melodee-midi panic`, as Melodee's P4 kept it. Stopping already ends the notes sent. |
| A MIDI track's slots | **Shift + a knob on a CC page is what that slot sends** (the Move's second parameter): touched, the address shows large; turned, it changes (CC, 14-bit CC, NRPN, bend, pressure). |
| Schwung modules' MIDI out | **A module's `midi_send_external` goes out on the Move's MIDI port** with Melodee's own MIDI. |
| Set Overview (Shift + Step 1) | **The Move's way** (Kerem, mockups `docs/ui/projects.png`): the projects of a folder on the 32 pads, each keeping its pad as a Set keeps its slot. **A pad picks** (pulsing); **Back or a track button opens it**, as the Move enters Note Mode with the Set picked; an empty pad, then Back or a track button, makes a new project there. **The wheel's push opens the picked one's options** (Melodee's project sheet: Save, Save as new, Rename, Colour, Duplicate, Move to folder, New folder, Open at start; on another: Open, Load kit, Delete), Shift + a pad too (the Move's Set options). |
| Typing | **The Move's own** (its Wi-Fi password): the wheel walks a strip of characters and its push types the one in the box; the strip ends with SPACE, DEL and OK, and OK finishes. The pads still type letters at once and the steps digits; Back deletes, held cancels; Shift is upper case. Every text: names and a module's page. |
| The Menu | **No Menu on the Move**: Melodee's HERE, GO and its lessons are left out; Shift + the steps are the places. |
| Light show | **Setup > Lights only** (LIGHT SHOW, SHOW STYLE): no key. |
| Song's keys | The Move has no song view (its manual: Session's scenes are launched by hand). On Song the pads are the bank's four lanes over eight bars, laid out as Session lays clips (a row a track), the steps sixteen bars as in Loop Mode. **Plus and Minus move the bank of four lanes**, as in Session; **Shift + Left / Right jump to the previous or next marker**; Left / Right page the pads' eight bars. Copy, Delete and Loop act on the clip under the cursor, as Session's Copy and Delete act on a clip. |
| Export | The Move exports audio only from Move Manager's web page ("Export as Audio"), no key. **Sampling on Song opens EXPORT** (mixdown 32-bit float, 24 or 16-bit, stems, MIDI file, MPC 3 project, song to pattern): the Move's Sampling with Resampling records its whole output, and a mixdown is the song's whole output to a file. Exports go where Melodee puts them on the MPC's card: `/data/UserData/Melodee/Mixdowns`, `Stems/<name>/`, `MIDI`, `MPC 3`, named after the project. |
| Print and freeze | The Move has no freeze. **Track button held + Sampling opens PRINT** for that track, on Melodee's own sixteen-track screen (where Copy and Delete already act on tracks), so no Move key changes meaning. |
| Sampling's input | **The jack decides.** The Move has one input, the mic with no cable and the line in with one (CC 114): SOURCE offers MIC, or LINE, LINE L, LINE R, then RESAMPLE and TRACK n; a hardware source follows the jack as a cable goes in or out, and the mic picked with the speaker on turns Monitor off (no howl). |
| Move drum kits | **No new place: CORE LIBRARY opens `/data/CoreLibrary` itself** (Kerem, 2026-11-23), so the Move's own kits are under Track Presets > Drums > Acoustic, Electronic and Hybrid (and Sliced Loops and Templates, where Ableton keeps theirs), beside its Samples; the User Library's own (Track Presets) under ALL USER DATA, and a kit in any folder the browser opens lists too (`KIT`). **No sheet: the push puts the kit's 16 pads straight into the bank of the pad it loads onto**, that bank's other pads emptied, the other banks kept, as a bank file loads (Kerem, 2026-11-23). The Core Library stays read only. |
| Browser: preview, star, delete | **Each file plays as the wheel lands on it**, as the Move's browser auditions (PREVIEW on or off on Sampling's settings page); **Shift + push stars or unstars** it (Melodee's Shift + B3); **Delete asks, then deletes** the file or folder: in Melodee's folder and the Move's User Library (My Samples, Recordings, as Move Manager may), never the Core Library or what the project plays. |
| Sampling and Chop's free controls | As docs/ui/sampling.png draws them: **Shift + turn in Sampling, its SAMPLING settings** (Melodee's Settings rows); **Shift + push in Chop, slice options** (Extract, Split, Merge, Remove all cuts); **Shift + turn in Chop, the cut from hit to hit**; **Plus and Minus in Chop, slices 33-128, 32 a press**. |
| Tester feedback (Kerem, 2026-11-24) | **A step is put on its press and cleared by its tap**, as on the Move and Push: an empty step pressed gets its note at once, so held, a knob locks it (a tester: "steps deactivate after holding, I'd like to steplock"); a step with notes is cleared only when let go within 0.4 s with nothing else used. A screen whose steps tap a job of their own (Loop Mode's bars, the Mixer's tracks, Knob FX, the Looper) keeps Play's step press and let-go from them. **16 Pitches is sequenced at its pitches**: a step writes the last pitch played, a step held + a pitch pad puts that pitch beside the others; **Shift + Plus / Minus move the left 16 a bank** with 16 Pitches on (four pads without). **SAVE KIT** joins the browser's options: the kit alone as a project, `Kits/<name>.mldp`; the browser lists any project as KIT, its push loading the project's kit whole, as the Set Overview's LOAD KIT. **On an audio track the wheel's push opens the samples browser**: a sound file pushed becomes the playing pattern's take, the pattern its whole bars at the tempo found in it, WARP on; Sampling still opens INPUT. |
| Instruments | **The instruments mockups are built as drawn** (`docs/ui/instruments.png`). **AUTO SAMPLE is a row of the Module page, last of a module track's pages** (Kerem, 2026-11-21; it was the end of Melodee's own module menu), not Shift + Step 11, which stays the Move's Repeat and Arp; the Arp styles there turn Melodee's arpeggiator on. **Keys & Scale (Shift + Step 9) lists the Move's scales** in Ableton's order (Live 12's and Push 3's 35, kept in Melodee's scale table after its own 13 so the MPC opens them: melodee-sample branch `move-scales`). **ARP and CHORD are MIDI effects before the module in the Device View** (Kerem, 2026-11-21: Schwung's chain shape), the push shows the page whole and Mute + push turns it on or off. **A module track's knobs are the module's own; no MACRO page** (Kerem, 2026-11-20: Melodee's FILTER, ECHO and SPACE were the MPC Sample's; Schwung's controls take the knobs). |

Followed from the rule without a choice: Left and Right become the
pattern's bars, so pages move to Shift + turn; in Typing, Back deletes a
character as on the Move, and holding Back cancels; in Chop the wheel sets
the amount, as the Move's wheel sets the number of slices. Delete + a knob's
touch deletes its motion, as on the Move; where the knob has none, it does
Melodee's Erase + pot (the value back to its start). In the overview, Delete
alone asks to delete the project picked (Melodee's Erase tapped), Plus and
Minus page through the folder's 32-pad pages and the wheel walks the pads,
none of which the Move uses there; a track held with Shift + Copy, a step,
then another moves a track (Melodee's Move).

## The map

### Pads

A pad's job comes from its number in the layout chosen in Setup > PADS >
LAYOUT (Rows or Banks, the decision above; `src/app/pad_layout.h`): "pad
n", "the right 16" and "slice n" below are in that layout's numbering. The
bindings table matches pads by where they lie (16 Pitches' right 4x4), the
screens and the audio thread turn the pad into its number; `audio_event()`
does it once for every note a pad plays or writes (Seq Record, Capture,
Repeat, the arp go through the track and key it works out). The Move's
grids keep where the pads lie in both layouts (the decision above):
Session (a row a track of the bank, a column a pattern) and the Overview.

| Control | On the Move | In Melodee | Status |
| --- | --- | --- | --- |
| Pad (Play, kit) | Plays the Drum Rack's pad (the left 16), by velocity | Plays the kit pad and makes it the last pad; 32 pads, two banks of 16 | done |
| Pad (Play, synth) | Plays notes, In-Key or Chromatic, in octaves or 4ths (Shift + Step 9) | Plays the track's notes as Keys & Scale lays them out (In-Key in octaves at first, C2 bottom left), with Melodee's Prog and Drums, CHORD's chords and the arp | done |
| Pad, right 16 (16 Pitches) | The selected drum pad's sample at 16 pitches of the key and scale | The last pad up the project's key from its own note (Melodee's 16 Levels Scale), from the audio thread in the cycle it was read | done |
| Pad pressure | Polyphonic aftertouch (Drift, Wavetable) | Polyphonic aftertouch to the Schwung module; a kit pad's pressure waits for its job | done |
| Shift + Pad (Play, kit) | No job (Control Live's Drum mode: selects a pad without playing it) | Makes the pad the last pad without sounding it (the MPC's Sample held + pad) | done |
| Pad (Browser) | Picks the drum pad the browser loads onto; the browser stays where it is | Plays the pad and makes it the one a sample loads onto | done |
| Pad (Chop) | In Slicing Mode, picks the slice the third knob moves | Plays the slice and selects it, 32 at once; while Rec runs, written as a slice hit (the chopped pad's note with its slice, melodee-sample's issue 24) | done |
| Pad (Typing) | (Text is typed with the wheel) | A key: letters, space, backspace | done |
| Pad (Canvas) | No job | A module's pages entered: the pad to its page too, as Schwung's shim forwards it (a note, 68-99); while Schwung's keyboard has the pads, its keys, lit in its colours, to the page alone (they play nothing; their pressure too). Answered before the table (MoveLayer::page_input()); the table's Play rows still play the track | runtime |
| Knob touch (Canvas) | No job | A module's pages entered: the touch to its page, as Schwung's knob overlay takes it. Answered before the table (MoveLayer::page_input()) | runtime |
| Shift held + Pad (Typing) | (Text is typed with the wheel) | A key as a capital, Shift held or locked (Kerem, 2026-11-21) | done |
| Pad (Sampling) | Records into that pad (pulsing red); the pad again, any pad or Sampling stops; held, records until let go; another pad while recording carries on onto it from there | Melodee's Record onto the pad; a pad hit while recording starts the next part there; with Melodee's own sound as the source the pads play it once the take is armed | done |
| Pad let go (Sampling) | A pad held while recording: the recording ends as it is let go | The same: held 0.4 s or more, the take ends as the pad is let go; tapped, it records on | done |
| Pad (Session) | Launches the clip (a row a track, a column a scene); an empty slot is selected for a new clip; sliding down a column plays the scene | Launches the track's pattern, kept in the sequence in hand (melodee-sample's sequence links); a column is a scene; stopped, the transport starts with it. The playing pattern's pad again, while playing: the track off from the next bar, kept off | done |
| Pad held + Pad (Session) | Sliding down a column launches each clip, the scene | A pad of another row launches its pattern, as a pad alone (the Move's slide down a scene); pads of the held pad's row chain its pattern with them: each plays once, then round again (Melodee's CHAN) | done |
| Shift + Pad (Session) | With an audio clip copied: pastes it bounced into an audio clip slot | Pastes the copied pattern printed to audio | wave 2: song & export |
| Pad (Overview) | Selects a Set; Play previews it | Picks a project (pulsing), a folder or an empty pad; Back or a track button opens it | done |
| Shift + Pad (Overview) | The Set's options: colour, Ableton Cloud | The project's options: colour, and Melodee's project sheet (save as new, rename, duplicate, move, load kit...) | done |
| Pad held + Volume knob | The sample's gain | The pad's level | done |
| Pad held + Volume knob (Overview) | The Set's volume, all four tracks at once | The open project's volume, all its tracks at once | done |
| Copy held + Pad (Play, kit) | No job (Control Live's Drum mode: copies the pad's devices onto the next pad pressed) | Copies the pad's sound onto the next pad pressed (its sample and values, chain, mute), at once and one undo step, onto a pad that holds a sample too; Copy held, Plus and Minus move the banks, the pad picked kept | done |
| Copy held + Pad (Session) | Copies the clip, then pastes it on the next pad pressed (asks before replacing) | Copies the pattern | done |
| Copy held + Pad (Overview) | Copies the Set onto the next pad (asks before replacing) | The same for the project | done |
| Delete held + Pad (Play, kit) | Deletes the pad's notes in the clip | Deletes its notes; a pad with none is emptied (as Control Live's Drum mode and the MPC's Erase + pad); an empty pad, nothing (PAD EMPTY) | done |
| Shift + Delete held + Pad (Play, kit) | No job | An empty pad closes the gap, the pads after it down one with their notes (Melodee's Close a gap); a pad with a sound, nothing (PAD NOT EMPTY) | done |
| Delete held + Pad (Session) | Deletes the clip at once | Deletes the pattern | done |
| Delete held + Pad (Overview) | Deletes the Set, the pad again to confirm | The same: the question, the pad again (or push) deletes it | done |
| Delete held + Pad (Chop) | No job (Control Live's Slicing mode: deletes the slice) | Takes the slice's cut out, on all 32 pads in view | done |
| Shift + Pad (Chop) | No job | Selects the slice and splits it in two (the slice options' SPLIT), quiet | done |
| Mute held + Pad (Play, kit) | Mutes or unmutes the drum pad (dim white) | Mutes or unmutes the kit pad, saved with the kit (dim white) | done |
| Shift + Mute held + Pad (Play, kit) | No job (Shift + Mute + a track button solos a track) | Solos the kit pad: every other pad with a sound muted; the same pad again, the kit back | done |
| Pad (Knob FX, kit) | (No Knob FX on the Move) | Knob FX on or off for that kit pad (lit white while on); quiet | done |
| Pad (Pad FX) | (No Pad FX on the Move) | A punch while held, pressure its depth; up to four at once, a fifth takes the oldest's place | done |
| Delete held + Pad (Pad FX) | (As above) | Takes that punch's kept punches out of the pattern | done |
| Pad (Flex Beat) | (No Flex Beat on the Move) | Pads 1-16: pad 1 Empty, 2-16 the fifteen time effects over the master | done |
| Copy held + Pad (Mixer) | (No Mixer on the Move) | Nothing: the Mixer's pads play the track, a kit's pads are not copied from here | free |
| Delete held + Pad (Mixer) | (As above) | Nothing, as above | free |
| Mute held + Pad (Mixer) | (As above) | Nothing, as above | free |
| Shift + Mute held + Pad (Mixer) | (As above) | Nothing, as above | free |
| Step held + Pad (Mixer) | (As above) | Nothing, as above | free |
| Step held + Pad | Adds or removes that note on the step | The same on the pattern, a kit's pad or a note track's note; 16 Pitches' right 16: the pad at that pitch, beside the others | done |
| Step held + Pad (Loop) | The note on every step of the bar | The same | done |
| Shift + Step 16 held + Pad | Quantizes that drum pad's notes | Time Correct on that pad | done |

### Steps

| Control | On the Move | In Melodee | Status |
| --- | --- | --- | --- |
| Step (Play) | Puts the last pad's note (or the held pads') on the step as it is pressed, so held, a knob locks it | The same; 16 Pitches: the last pitch played, the pad at that pitch | done |
| Step let go (Play) | A step with notes tapped is cleared; held, or used with another control, it keeps them | The same: let go within 0.4 s with nothing else used | done |
| Delete held + Step | Deletes the step's notes | The same: the step's notes on the lane (a kit's: the last pad's), one undo step | done |
| Step held + Volume knob | The notes' velocity | The same | done |
| Step held + Wheel turn | The notes' length, a tenth of a step a detent | The same | done |
| Step held + Step | The note's length up to that step | The same | done |
| Step held + Plus or Minus | Transposes the notes a semitone | The same | done |
| Step held + long Plus or Minus | Transposes the notes an octave | The same | done |
| Step held + Left or Right | Nudges the notes a tenth of a step | The same | done |
| Shift + Step held + Left or Right | Nudges a hundredth of a step | The same | done |
| Step held + long Left or Right | Nudges a whole step | The same | done |
| Step held + Knob | Per-step automation, the LEDs after it red for its range | Per-step motion | done |
| Step held + Wheel push | No job | The knobs turn to Melodee's TRIG for the step's notes (chance, condition, ratchet, ramps, accent, slide, tie); again, back to the locks | done |
| Step (Loop) | Selects the bar (its steps on the step buttons) | The pattern's bar | done |
| Step held + Step (Loop) | The loop from the first bar to the second (or both pressed at once) | The pattern's loop | done |
| Step double press (Loop) | A one-bar loop | The same | done |
| Step held + Wheel turn (Loop) | The bar's note lengths | The same | done |
| Step held + Volume knob (Loop) | The bar's velocities | The same | done |
| Step held + Plus or Minus (Loop) | Transposes the bar | The same | done |
| Step held + Left or Right (Loop) | Nudges the bar | The same | done |
| Step held + long Plus or Minus (Loop) | No job | Transposes the bar an octave | done |
| Shift + Step held + Left or Right (Loop) | No job | Nudges the bar a hundredth of a step | done |
| Step held + long Left or Right (Loop) | No job | Nudges the bar a whole step | done |
| Copy held + Step | Copies the step (hold the first and press the last for a range), then pastes where the next step is pressed | The same | done |
| Copy held + Step (Loop) | Copies the bar | The same | done |
| Delete held + Step (Loop) | Clears the bar's notes | The same | done |
| Step (Chop) | No job | Plays the sample from that sixteenth (the steps are the sample in 16 parts, lit where a cut falls) | done |
| Step (Typing) | (Text is typed with the wheel) | A digit, steps 1-10 | done |
| Shift held + Step (Typing) | The same | The same | done |
| Step (list) | (A menu takes no steps) | Nothing: a menu or sheet over Play leaves the pattern under it as it is; a question a step asked is still answered by that step (with what it was held with) | free |
| Delete held + Step (list) | (A menu takes no steps) | Nothing to the pattern under it; a track's clear asked by a step (Delete + a step on the Mixer) is answered yes by that same step | done |
| Copy held + Step (list) | (A menu takes no steps) | Nothing: no step copied under a menu or sheet | free |
| Track button held + Step | No job | Picks track 1-16; an empty one opens the new-track sheet | done |
| Track button held + Mute held + Step | No job | Mutes or unmutes track 1-16 | done |
| Track button held + Shift + Mute held + Step | No job | Solos or unsolos track 1-16 | done |
| Step (Mixer) | (No Mixer on the Move) | Selects that track, an empty one too (no new-track sheet); on the submixes, steps 1-8 pick a submix | done |
| Mute held + Step (Mixer) | (As above) | Mutes or unmutes that track; on the submixes, that submix | done |
| Shift + Mute held + Step (Mixer) | (As above) | Solos or unsolos that track; on the submixes, that submix | done |
| Copy held + Step (Mixer) | (As above) | Copies a track: the first step the source, the next the copy, as on the sixteen tracks (one undo step, nothing asked); on the submixes, nothing | done |
| Delete held + Step (Mixer) | (As above) | Deletes that track, as on the sixteen tracks; on the submixes, nothing | done |
| Step (Knob FX) | (No Knob FX on the Move) | Knob FX on or off for that track | done |

### Shift + steps

The Move prints an icon under the steps that have a Shift job and lights it
while Shift is held.

| Control | On the Move | In Melodee | Status |
| --- | --- | --- | --- |
| Shift + Step 1 | The Set Overview | Projects, 32 to a page, each keeping its pad; again, it closes (nothing opened) | done |
| Shift + Step 2 | Setup: battery, Wi-Fi, update, Cloud, Control Live, Link, MIDI and MIDI Sync, USB-C audio, Move Manager, brightness | Setup: Melodee's settings (pads, lights and brightness, the usage log, About), MIDI and sync, the web page, Back to Move | done |
| Shift + Step 3 | Workflow Settings: quantize amount, step grid, count-in, autoload, time signature, maximum recording length | The same for Melodee's patterns | done |
| Shift + Step 4 | No job | The Mixer: 16 tracks, their effects; on the Mixer, Knob FX, then Pad FX, then Flex Beat; on Flex Beat, out of the Mixer | done |
| Shift + Step 5 | Tempo (the wheel; Shift for fine; push confirms) | The Tempo screen, the wheel on the tempo; again, it closes; from Step 7's, the tempo on the wheel | done |
| Shift + Step 6 | Metronome on or off | The same (today a push on the Tempo screen) | done |
| Shift + Step 7 | Groove: triplet sixteenth swing, 0-100 % and beyond | The Tempo screen with the swing large, on the wheel (knob 2 its card too); again, it closes; from Step 5's, the swing on the wheel | done |
| Shift + Step 8 | Layout: 16 Pitches on or off (drums) | 16 Pitches on the right 16 pads, the left 16 one bank of the kit as the MPC lays it | done |
| Shift + Step 9 | Keys & Scales: In-Key or Chromatic, octaves or 4ths, key, scale | Keys & Scale: the project's key and scale (the Move's scales), a note track's mode (In-Key, Chromatic, Prog, Drums), rows, transpose; Prog's progression; STORE CHORD | done |
| Shift + Step 10 | Full Velocity on or off | Full Level: every pad at 127; its step bright while Shift is held | done |
| Shift + Step 11 | Repeat and the Arpeggiator (rate; Repeat, Up, Down, Random) | Note Repeat and Arp, on a tap: one rate, the ARP page's too; never both on (ARP turned on there turns Repeat off, Repeat turned on the arp) | done |
| Shift + Step 11 held + Wheel turn | The rate | The rate, Repeat's and the arp's at once | done |
| Shift + Step 12 | No job | The Looper; on it, back to Play | done |
| Shift + Step 13 | No job | Song; again on Song, back | done |
| Shift + Step 14 | A new clip for the selected track, selected | The track's next empty pattern | done |
| Shift + Step 15 | Doubles the loop with its notes and automation | Double Seq | done |
| Shift + Step 16 | Quantizes the clip by Workflow's amount | Time Correct | done |

### Track buttons

| Control | On the Move | In Melodee | Status |
| --- | --- | --- | --- |
| Track button | Selects the track (and Note Mode, from the Overview or Session) | Selects that track of the bank in view, as it is let go (today on the press) | done |
| Track button held | Shows that track while held, without selecting it | The sixteen tracks on the screen, the steps picking (core's design A; it selects the track on the press today) | done |
| Track button held + Volume knob | The track's volume, in dB on the screen | The track's level | done |
| Shift + Track button | The track's options: colour, MIDI In and Out channel | Shows its options, the track selected staying so: its colour, MIDI IN and MIDI OUT (docs/UI.md, MIDI and sync) | done |
| Mute held + Track button | Mutes or unmutes the track (its LED dims) | The same | done |
| Shift + Mute held + Track button | Solos or unsolos the track (its LED blue) | The same | done |
| Copy held + Track button | No job (Control Live: duplicates the track) | Copies that track: Copy still held, the next track button pressed is where it goes (one undo step, nothing asked); Copy let go first calls it off | done |
| Delete held + Track button | No job (Control Live: deletes the track) | Deletes that track (its sound and patterns; its mix strip stays), one undo step; asked first where Melodee asks, that button again says yes, any other no | done |
| Track button held + Copy held + Step | No job | Copies that track onto the step's (one undo step, nothing asked) | done |
| Track button held + Delete held + Step | No job (Control Live: Delete + a track button deletes the track) | Deletes that track, asked first: the step again says yes (as the Move's Delete + pad, the pad again; the wheel's push too), any other step no; the step asked about lit red | done |
| Step (Tracks) | (No Melodee screen of tracks on the Move) | In the sixteen tracks latched by Shift + Note/Session: picks that track | done |
| Copy held + Step (Tracks) | (As above) | Copies a track: the first step the source, the next the copy (one undo step, nothing asked); Copy let go first calls it off | done |
| Delete held + Step (Tracks) | (As above) | Deletes that track, asked first: the step again says yes | done |
| Mute held + Step (Tracks) | (As above) | Mutes or unmutes that track | done |
| Shift + Mute held + Step (Tracks) | (As above) | Solos or unsolos that track | done |
| Track button held + Shift + Copy held + Step | No job | Moves that track: then a step, where it goes; a track there trades places (Melodee's Move) | done |
| Shift + Copy held + Step (Tracks) | (As above) | Moves a track: the first step the track, the next where it goes; a track there trades places | done |

### Knobs

| Control | On the Move | In Melodee | Status |
| --- | --- | --- | --- |
| Knob | The item in focus's parameters; while recording, written as automation (its LED red) | The screen's eight: a pad page, a module's page; motion with the sequencer | done |
| Knob touch | Shows the parameter | The knob large | done |
| Shift + Knob | Fine (Transpose detunes, Sample Start zooms) | Fine | done |
| Shift + Knob touch | The knob's second parameter (Length, Velocity > Vol, LFO Rate) | On a kit, the knob's fine view: TUNE's cents, START and END close up (the Move's Sample Start zoom), a page's value in full; Shift + turn moves it finely | done |
| Delete held + Knob touch | Deletes the parameter's automation | Deletes its motion | done |
| Mute held + Knob touch | Turns the parameter's automation off or on | The same for its motion | done |
| Knob (Chop) | Slicing Mode: knob 1 and 2 the region's start and end, knob 3 the pressed slice's start | Knob 1 and 2 the selected slice's start and end, 3 the chop type, 4 the amount | done |
| Knob (Session) | The Set's two main effects (the wheel picks one) | The main effects (the compressor and the master chain) | wave 2: mixer & effects |

### Volume knob

| Control | On the Move | In Melodee | Status |
| --- | --- | --- | --- |
| Volume knob | The main output, a meter on the screen | Main volume | done |
| Volume touch | Shows the output level | The main meter, left and right, in dB | done |

### The wheel

| Control | On the Move | In Melodee | Status |
| --- | --- | --- | --- |
| Wheel turn (Play) | Device View: walks the Track Preset, its instrument, sample and effects | Walks the track, its sound (a kit's last pad, a module; on a synth track ARP and CHORD before the module) and its effects; on an empty track, the new-track sheet's types, then a type's sources (with Shift held or locked too); Back on it goes a step back | done |
| Wheel push (Play) | Opens the browser for the item in focus | Opens its browser: a synth's track its Schwung modules, a kit's track (KIT) and pad Load (kits, banks, samples); on an empty track, the new-track sheet's pick (a type's sources, then the source made; with Shift held or locked too); an audio track the samples browser, a file the playing pattern's take; on a Schwung module or effect, into its pages (as Schwung's click on a chain box); on ARP or CHORD, the page whole; Melodee's effects, the effect browser | done |
| Shift + Wheel push (Play, kit) | Sample Options for the sample in focus: Slice, Reverse | Sample Options: Chop, Reverse, Trim, Normalize, Save | done |
| Shift + Wheel push (Play, synth) | No job (in the browser, Shift opens Options: Save Preset) | On the module: swaps it (the modules, a REPLACE question first), as Schwung's Shift + click on a box | done |
| Shift + Wheel turn (Play) | The parameter banks of the instrument or sample in focus | The pad pages; on a Schwung effect, moves it along the chain (Schwung's Shift + jog on a box); a module's pages are entered with the push; on Melodee's SEQ editors, the next or previous one (Step Edit, Roll, Motion, MOD) | done |
| Wheel touch (Play) | Highlights the sample (audio track) | No job: the screen already shows the item in focus (Kerem, 2026-11-21) | none |
| Mute held + Wheel push (Play) | No job (Control Live: deactivates the device) | Bypasses the effect or module in focus (it still takes its notes), or brings it back; ARP or CHORD off and on; on a kit's pad, mutes or unmutes the pad | done |
| Delete held + Wheel push (Play) | No job | Removes the effect in focus (the rest close up) or the module (the track stays, empty) | done |
| Copy held + Wheel push (Play) | No job | Copies the effect in focus; Copy still held, a push on another slot pastes it | done |
| Copy held + Wheel turn (Play) | No job | Walks the items as without Copy, to the slot to paste on | done |
| Wheel turn (Mixer) | (No Mixer on the Move) | The page: levels, pans, sends A-D, MAIN, EQ, COMP | done |
| Wheel push (Mixer) | (As above) | The page's chain: the selected track's (a submix's on the submixes), the bus's, the master's; on EQ or COMP, that off or on | done |
| Wheel turn (Knob FX) | (No Knob FX on the Move) | Walks the MPC's 28 and Melodee's 15 | done |
| Wheel push (Knob FX) | (As above) | Loads the one turned to | done |
| Shift + Wheel push (Knob FX) | (As above) | Every track (or the bank's kit pads) on, or all off | done |
| Mute held + Wheel push (Knob FX) | (As above) | Bypasses Knob FX, or brings it back | done |
| Wheel turn (Pad FX) | (No Pad FX on the Move) | The other bank of punches | done |
| Wheel push (Pad FX) | (As above) | KEEP: the take laid into the pattern playing | done |
| Shift + Wheel push (Pad FX) | (As above) | Its options: latch, master or track, quantize, snap, tail | done |
| Wheel turn (Browser) | Moves through the list, loading each preset (Autoload) | Moves through the list; a module's presets load as it turns | done |
| Wheel push (Browser) | Opens a folder; loads (Autoload off); leaves with the preset chosen | Opens a folder, loads onto the pad or the track; a Move drum kit (Track Presets > Drums) into the bank of the pad it loads onto; a project (KIT, a saved kit among them) its kit whole; on an audio track, a file the playing pattern's take | done |
| Shift held (Browser) | Options: Save Preset (Shift held) | Options: STAR / UNSTAR the file under the cursor (first, so a slow Shift + push still stars), Save Sample, Save Bank (the two banks in view, as `.mldb`), Save Kit (the whole kit, `Kits/<name>.mldp`); a module's preset waits for the instruments | done |
| Shift + Wheel push (Browser) | No job | Stars or unstars the file under the cursor (Melodee's Shift + B3); STARRED and RECENT lead the places | done |
| Wheel turn (list) | Moves through a menu; turns a value | The same | done |
| Shift + Wheel turn (list) | Fine (tempo, groove) | Fine | done |
| Shift + Wheel push (list) | As the push | As the push alone, never Play's Shift + push under the list | done |
| Wheel push (list) | Opens an entry, switches it, confirms | The same | done |
| Pad held + Wheel push (list) | No job | As the push alone; on Keys & Scale's STORE CHORD the pads held are the chord stored | done |
| Wheel push (Tracks) | (No Melodee screen of tracks on the Move) | Says yes to a track's question (delete, copy onto a used one), as the step asked about pressed again; latched, no job | done |
| Wheel long push | Confirms a factory reset | Melodee never resets the Move | none |
| Wheel turn (Chop) | Slicing Mode: the number of slices | The chop's amount: slices, beat division, threshold | done |
| Wheel push (Chop) | Confirms the slices onto a new Drum Rack | To Pads: Poly, Mono, Thru, Kit | done |
| Shift + Wheel push (Chop) | No job | Slice options: Extract, Split, Merge, Remove all cuts | done |
| Shift + Wheel turn (Chop) | No job | The selected slice's start, from hit to hit (Melodee's Shift + wheel) | done |
| Wheel turn (To Pads) | (Slicing Mode places at once) | Picks Poly, Mono, Thru or Kit | done |
| Wheel push (To Pads) | (Slicing Mode places at once) | Places the slices on the first empty pads | done |
| Wheel turn (Sampling) | Picks gain, monitoring or source | Melodee's input rows: source, gain, monitor, start (threshold), length; Shift + turn its SAMPLING settings | done |
| Wheel push (Sampling) | Switches the source (Mic, Line in, Line in mono, Resampling, USB-C) or the setting | The row's next value (gain and start: push, then the wheel); while a take runs, ends it | done |
| Wheel touch (Sampling) | Shows the input source | No job: the screen already shows the source (Kerem, 2026-11-21) | none |
| Wheel turn (Canvas) | No job | A module's pages entered: the next page, or inside an entered door (its presets, a menu, a list, a drawn page) its cursor, as Schwung's jog | done |
| Wheel push (Canvas) | No job | A module's pages entered: Schwung's click (a held knob: that parameter, a text one the keyboard; none: the Sections picker; a door: in, then its row) | done |
| Shift + Wheel turn (Canvas) | No job | A module's pages entered: the next section, as Schwung's Shift + jog | done |
| Shift + Wheel push (Canvas) | No job | A module's pages entered: the Sections picker from anywhere, as Schwung's Shift + click | done |
| Wheel push (Typing) | Types the character, or Enter | Done | done |
| Shift held + Wheel push (Typing) | The same | The same | done |
| Wheel turn (Session) | No job | Moves the playhead by the pattern's Q (Melodee's Shift + wheel on Patterns); stopped, Play continues from it | done |
| Wheel push (Session) | No job (a scene launches by sliding down a column) | The selected pattern's column as a sequence: its sheet shows what it keeps for the bank's tracks; push launches each track's kept pattern (off where it keeps off; one that keeps nothing: the column), with its tempo; Capture keeps what every track is on, Delete clears it | done |
| Loop held + Wheel turn | The loop's length in bars | The pattern's length, longer or shorter, on a Play screen and in Loop Mode alike | done |
| Shift + Loop held + Wheel turn | The loop's length, fine | The same | done |
| Wheel turn (Typing) | Moves through the characters | The same: the strip of characters, SPACE, DEL and OK at its end | done |
| Shift held + Wheel turn (Typing) | The same | The same | done |
| Wheel turn (Overview) | No job | Picks the next or previous pad's project | done |
| Wheel push (Overview) | No job | The picked project's options (as Shift + its pad); on a folder, goes in | done |

### Transport

| Control | On the Move | In Melodee | Status |
| --- | --- | --- | --- |
| Play | Starts or stops; stops a recording too | The same | done |
| Shift + Play | Restarts every playing clip | Restarts every pattern from its top | done |
| Play (Overview) | Previews the selected Set | Opens the project picked and plays it, the overview staying (the open one: Play) | done |
| Rec | Records into the selected track (count-in first); again stops, playback goes on | Melodee's Seq Record: a bar's count-in from stopped (Workflow), at once while playing, overdub, Rec Quantize; a free pattern grows a bar at a time | done |
| Rec (Sampling) | On an audio track: records into the clip | Arms the audio track's take (again: lets go; while it records: ends it, kept); Play records one pass of its pattern | done |

### Capture and Sampling

| Control | On the Move | In Melodee | Status |
| --- | --- | --- | --- |
| Capture | Keeps the notes (and knob moves) played without recording, in a clip; stopped, sets the tempo from them (the wheel picks one of three) | Melodee's Recall | done |
| Shift + Capture | Clears what Capture would keep | The same | done |
| Sampling | Sampling Mode: press the pad to record into; again or Back leaves; on an audio track, arms it | Melodee's Record (Sampling again ends a take, then leaves); on an audio track its INPUT | done |
| Shift + Sampling | No job | Audio Recall: the last 25 s of the input onto the next empty pad | done |

### Loop, Mute, Undo, Copy, Delete

| Control | On the Move | In Melodee | Status |
| --- | --- | --- | --- |
| Loop | Loop Mode: the clip's bars on the steps | The pattern's Loop Mode | done |
| Shift + Loop | No job | Melodee's SEQ pages (Pattern, Roll, Motion, MOD, Macros, Feel, Follow, Vary, Lane); Shift + turn the page; again on a SEQ editor or Scenes, back to where it was | done |
| Loop held | No job (held with the wheel: the length) | Fill while playing, on Play and in Loop Mode: FILL conditions play until it is let go, or until Loop held does another job | done |
| Mute | Mutes or unmutes the selected track | The same | done |
| Shift + Mute | No job (Shift + Mute + a track button solos) | Let go alone: with anything soloed (a track, a submix, a kit pad), only the solos go (`SOLOS OFF`), a pad's solo giving the kit its pads back; with none, every mute goes, the tracks', the submixes' and the kit pads' | done |
| Undo | Undoes (a preset just loaded too) | Melodee's undo: the last step, named on the screen (`UNDO TUNE A05`) | done |
| Shift + Undo | Redoes | The same | done |
| Undo held | No job | The undo list: the steps with their track and age, back or forward to any one | done |
| Copy | Duplicates the selected clip into the next slot; again clears the clipboard | Duplicates the pattern | done |
| Shift + Copy | No job | None given | free |
| Delete | Deletes the selected track's clip | Deletes the pattern | done |
| Delete (Typing) | (Back deletes on the Move) | A backspace | done |
| Delete (Browser) | No job (Move Manager deletes samples) | Deletes the file or folder under the cursor, asked first; what the project plays and the Core Library are kept | done |
| Shift + Delete | No job | None given | free |
| Delete (Overview) | No job (Delete + a pad deletes) | Asks to delete the project picked (Melodee's Erase tapped) | done |
| Copy (Session) | (As above) | Duplicates the selected pattern into the track's next empty one, launched and kept in the sequence in hand | done |
| Shift + Copy (Session) | No job | Copies the selected column into the next empty column: the sequence (name, tempo, colour, mutes) and each track's pattern it keeps, into the track's next free pattern | done |
| Delete (Session) | (As above) | Clears the selected pattern | done |
| Shift + Delete (Session) | No job | Clears the selected column: its sequence (what it keeps, its name, tempo and colour) | done |

### Note/Session, Back, Shift

| Control | On the Move | In Melodee | Status |
| --- | --- | --- | --- |
| Note/Session | Switches Note and Session Mode; from the Overview, Session | Switches Play and the Patterns grid (today it opens Load, which moves to the wheel's push) | done |
| Note/Session held | Shows the other mode while held | The same | done |
| Shift + Note/Session | No job (Control Live: the Session Overview) | The sixteen tracks (today a track button held) | done |
| Back | Leaves a menu, the browser or Sampling Mode; up a folder; from the Overview, the mode before | The same, on the press | done |
| Back held | Leaves the menu or view altogether | Back to Play from any depth (after the press's own job) | done |
| Back (Overview) | Enters Note Mode with the Set selected; up a folder | The same, as it is let go (a tap): the project picked opened, an empty pad's new one made, into a folder; held, Back held's Play with nothing opened | done |
| Back (Chop) | Confirms and leaves Slicing Mode, the slices on the pads | Leaves Chop keeping the chop; the pads change only by To Pads | done |
| Back (Canvas) | No job | A module's pages entered: up one layer at a time (the peek, the picker, an entered door), then out to the Device View, as Schwung's Back | done |
| Back (Typing) | Deletes a character | The same | done |
| Back held (Typing) | Leaves the text entry | Cancels the typing | done |
| Shift + Back | No job | Back to Ableton's Move app (the runtime takes it) | done |
| Shift held | Lights the icons under the steps with a Shift job; fine turns | The steps with a Shift job and their icons light, 4, 12 and 13 too; the screen stays as it is | done |
| Shift double press | Locks Shift on until pressed again (Shift + Play then does not retrigger) | The same, Shift's light blinking while locked; Back stays Back (a way up), a kit's pads still sound (Shift + a pad by hand picks quietly) and Chop's slices still play, typing's letters are capitals, and a module's pages read Shift as held (Kerem, 2026-11-21) | done |
| Shift held (Typing) | Uppercase while held | The same | done |

### Plus and Minus, Left and Right

| Control | On the Move | In Melodee | Status |
| --- | --- | --- | --- |
| Plus or Minus (Play, synth) | The octave | The same, on a plug-in's and an effect's pages too | done |
| Plus or Minus (Play, kit) | No job without 16 Pitches (Control Live's Drum mode: the next or previous 16 pads) | The next or previous 16 pads of the kit's 8 banks | done |
| Copy held + Plus or Minus (Play, kit) | No job | The next or previous 16 pads, the pad picked to copy kept: Copy, a pad, Plus, a pad of another bank copies across banks | done |
| Plus or Minus (16 Pitches) | The pitches' octave | The same | done |
| Shift + Plus or Minus (Play, synth) | No job (Control Live: a scale degree) | The pads a note of the key up or down (a semitone on Chromatic); a note track's, not kept | done |
| Shift + Plus or Minus (Play, kit) | No job (Control Live: four pads) | The kit's pads in view four pads up or down; with 16 Pitches, the left 16 a whole bank (A-H); the bank they start in kept with the kit | done |
| Plus or Minus (Session) | No job (Control Live: the session ring a scene) | The bank of four tracks | done |
| Plus or Minus (Chop) | No job | Slices 33-128, 32 a press | done |
| Left or Right (Play) | The clip's previous or next bar (or page of steps) | The pattern's previous or next page of sixteen steps (its bar), saying it ("Page 2/4"); at the first or last page nothing. Play's rail shows the pages (a box a page, the one in view filled, the playhead's ticked under; past six, "2/12") (Kerem, 2026-12-11) | done |
| Shift + Left or Right | No job (Control Live: 16 bars) | 16 bars | done |
| Loop held + Left | No job | Half Seq: the pattern's first half; in Loop Mode too | done |
| Loop held + Right | No job | Double Seq, as Shift + Step 15: twice as long, the notes repeated; in Loop Mode too | done |
| Shift + Loop held + Left or Right | No job | Left Half Speed: twice the length, every note twice as far apart, none lost (at 128 bars it says so and does nothing); Right Double Speed: the notes twice as close, the pattern half as long | done |
| Loop held + Plus or Minus | No job | Transposes every note of the pattern a semitone (a kit's: the pads' pitch), one undo step | done |
| Loop held + long Plus or Minus | No job | Transposes every note of the pattern an octave | done |
| Left or Right (Session) | No job (Control Live: the session ring a track) | The patterns' page, eight at a time | done |
| Left or Right (Chop) | No job | The slice before or after | done |
| Left or Right (Mixer) | (No Mixer on the Move) | Tracks 1-8, 9-16, then the submixes S1-S8 | done |
| Plus or Minus (Pad FX) | (No Pad FX on the Move) | The other bank of punches | done |
| Plus or Minus (Overview) | No job | The folder's next or previous 32 pads | done |

### Outside the surface

| Control | On the Move | In Melodee | Status |
| --- | --- | --- | --- |
| Power button | On; off after a push of the wheel; held 10 s, off at once | As on the Move: a press asks SHUT DOWN? (the battery's charge in the rail), the wheel's push saves and shuts down, Back keeps it on; held 10 s, off at once (the XMOS's own) | runtime |
| Control Live (Setup) | Makes the Move a control surface for Live | Melodee plays itself; Ableton's app does this | none |

### The Looper

Shift + Step 12 (docs/UI.md, "Looper"; `docs/ui/looper.png`). The Move has
no looper: its controls keep their meaning for the four loop tracks L1-L4
(a track button selects one, Mute mutes one, Rec records into the
selected one), and a pad row is a loop, L1 the top row beside Track 1.
What has no row here holds as on Play (Play, Shift + Play, the knobs and
their touch, Plus and Minus, Back, a track button held and a step).

| Control | On the Move | In Melodee | Status |
| --- | --- | --- | --- |
| Pad, left 16 (Looper) | (No Looper on the Move) | A loop's row, L1 on top: record, close, overdub and play again (as Rec); play or stop on the boundary, again cancels; undo then redo the last overdub; held 0.6 s, clear. By the pad map: Rows L1 pads 25-28 to L4 1-4; Banks the left bank, L1 13-16 to L4 1-4 | done |
| Shift + Pad, left 16 (Looper) | (As above) | The play / stop pad at once; the rest as without Shift | done |
| Pad, right 16 (Looper, kit) | (As above) | The selected kit's bank of 16 (the last pad's), A01 bottom left (Banks: the right bank, 17-32); the pad played is the last pad | done |
| Pad, right 16 (Looper, synth) | (As above) | 16 notes up from C at the track's octave | done |
| Track button (Looper) | Selects the track | Selects the loop track, L1 the top button | done |
| Track button held + Volume knob (Looper) | The track's volume, in dB | The loop track's level, in dB | done |
| Mute (Looper) | Mutes the selected track | Mutes the selected loop | done |
| Mute held + Track button (Looper) | Mutes that track | Mutes that loop | done |
| Shift + Mute held + Track button (Looper) | Solos that track | Solos that loop | done |
| Rec (Looper) | Records into the selected track | Records the selected loop: record, close, overdub and play again; one at another tempo is fitted first; stopped, Play starts it | done |
| Wheel turn (Looper) | (Moves through a list) | Picks the loop; on the loop's sheet, its item | done |
| Wheel push (Looper) | (Opens, confirms) | The loop's sheet (MORE); on it, its item; the Looper off, turns it on | done |
| Shift + Wheel turn (Looper) | The parameter banks | LOOPS and MIX | done |
| Shift + Wheel push (Looper) | Options for the item in focus | Nothing yet: the loop's sheet is the push | free |
| Step (Looper) | (Step Edit) | Nothing: the steps show the selected loop's place | free |
| Delete held + Pad, left 16 (Looper) | (As above) | Clears that pad's loop, at once (as its clear pad held 0.6 s, or the sheet's CLEAR) | done |
| Delete held + Pad, right 16 (Looper) | (As above) | Nothing: the kit's notes are not deleted from the Looper | free |
| Copy held + Pad (Looper) | (As above) | Nothing | free |
| Mute held + Pad (Looper) | (As above) | Nothing | free |
| Shift + Mute held + Pad (Looper) | (As above) | Nothing | free |
| Step held + Pad (Looper) | (As above) | Nothing | free |

### Song

Melodee's own screen (Shift + Step 13): the Move has no song view, so its
controls take Session's and Loop Mode's meanings where they have one.

| Control | On the Move | In Melodee | Status |
| --- | --- | --- | --- |
| Pad (Song) | (Session: launches the clip, a row a track) | The cursor to that lane (the bank's four, a row each, Track 1 of the bank on top) and bar (the eight bars in view), where the pad lies in both pad layouts, as Session's grid | done |
| Copy held + Pad (Song) | (Session: copies the clip, then pastes it on the next pad pressed) | The clip there, then a copy of it where the next pad is pressed | done |
| Delete held + Pad (Song) | (Session: deletes the clip at once) | Deletes the clip there | done |
| Mute held + Pad (Song) | (Note Mode: mutes the drum pad) | Mutes or unmutes the clip there | done |
| Step (Song) | (Loop Mode: selects the bar) | The cursor to that bar of the sixteen in view | done |
| Step held + Step (Song) | (Loop Mode: the loop from the first bar to the second) | The song's loop brace from the first bar to the second | done |
| Wheel turn (Song) | (No song view) | The cursor a bar | done |
| Wheel push (Song) | (No song view) | On a clip: its jobs (open its notes, duplicate, split, own pattern, repeat to the next marker, loop its bars, mute, delete); on empty time: places the pattern and length on knobs 1 and 2 | done |
| Shift + Wheel push (Song) | (No song view) | A marker at the cursor; on one, its next name (INTRO, VERSE, CHORUS ...), past the last it goes | done |
| Shift + Wheel turn (Song) | (No song view) | The marker under the cursor through the names, either way, round | done |
| Delete held + Wheel push (Song) | (No song view) | Removes the marker under the cursor | done |
| Copy (Song) | (Session: duplicates the clip into the next slot) | Duplicates the clip under the cursor after itself | done |
| Delete (Song) | (Deletes the selected clip) | Deletes the clip under the cursor | done |
| Loop (Song) | (Loop Mode) | The loop brace on the clip's bars; again, or on empty time, off | done |
| Mute (Song) | Mutes or unmutes the selected track | The same | done |
| Plus or Minus (Song) | (Session in Control Live: the ring) | The bank of four lanes | done |
| Left or Right (Song) | (The clip's previous or next bar) | The pads' eight bars, a page | done |
| Shift + Left or Right (Song) | (Control Live: 16 bars) | The previous or next marker (clip edges with none) | done |
| Play (Song) | Starts or stops | The song from the cursor; again stops | done |
| Shift + Play (Song) | Restarts the playing clips | The song from the cursor again | done |
| Rec (Song) | Records into the selected track | Patterns launched while the song plays written as clips (stopped: the song starts from the cursor) | done |
| Sampling (Song) | Sampling Mode; its Resampling source records the Move's whole output | EXPORT: a mixdown (32-bit float, 24 or 16-bit), stems, a MIDI file, an MPC 3 project, the song to a pattern | done |
| Capture (Song) | Keeps the notes played without recording, in a clip | TAKE JAM: the bars played outside Song laid after the song's end, as clips, markers and tempo steps (melodee-sample's jam capture); lit while there is a jam | done |

### Print and freeze

| Control | On the Move | In Melodee | Status |
| --- | --- | --- | --- |
| Track button held + Sampling | No job (the Move has no freeze) | PRINT for that track | done |
| Note/Session held + Sampling | No job (held, Session peeks) | PRINT for the selected track from the patterns grid (Melodee's Seq held + Sample Record): its pads are the track's patterns to freeze | done |
| Pad (Print) | (No PRINT on the Move) | The pattern of the pad's number in the pad layout (Rows or Banks), printed or left out | done |
| Plus or Minus (Print) | (As above) | The patterns' bank of 32 | done |
| Wheel turn (Print) | (As above) | FREEZE, DEEP FREEZE, ALL, NONE, UNFREEZE | done |
| Wheel push (Print) | (As above) | Does it; while printing, Back calls it off | done |

## Lights

Not checked by the tests: they follow from the screens.

| Light | On the Move | In Melodee | Status |
| --- | --- | --- | --- |
| Pads, a kit | The Drum Rack's pads in their colours; a muted pad dim white | The two banks in view: each pad dim in its colour (COLOUR, or the track's), bright while it sounds; the last one bright in its colour, white while held; muted dark grey; empty off | done |
| Pads, a synth | Roots in the track's colour, the scale's notes light grey, the rest dark | The same on every note track (a synth, a keygroup, MIDI), as Keys & Scale lays them out; Prog: chords dim, the file's root chord bright; Drums: dim, the last hit bright; a held pad white | done |
| Pads, 16 Pitches | The right 16: roots in the track's colour, the scale light grey | The same | done |
| Pads, Session | Clips in the track's colour; the selected one pulsing white; one waiting to start pulsing green, one about to stop pulsing in its colour | The same for patterns | done |
| Pads, Overview | Sets in their colours, the selected one pulsing; an empty slot dark, white when selected | The same for projects; folders grey | done |
| Pads, Browser | All pulse while browsing presets; the target pad pulses while browsing samples | The target pad blinks while browsing samples; presets wait for the instruments | next |
| Pads, Sampling | The pads that can take a sample pink; the one recording pulsing red | The empty pads pink, the kit's in its colour (recorded over), the one taking pulsing red, the parts taken red; with Melodee's own sound as the source, the source's pads | done |
| Steps, Play | White with notes; the track's colour dim where empty; grey dim past the loop; the playhead green; brighter under a long note; red over a step's automation | The same | done |
| Steps, Loop | The selected bar white; bars in the loop the track's colour; the rest dim | The same | done |
| Steps, Shift held | The icons under the steps with a job | The places (1-5, 7, 9, 12, 13) dim, the one open bright white (5 Tempo, 7 Tempo opened on the swing); the switches (6 metronome, 8 16 Pitches, 10 Full Velocity, 11 Repeat and Arp) bright when on, dim off; the pattern's actions (14-16) in the track's colour; the screen stays as it is (Kerem) | done |
| Steps, Chop | No job | The sixteenths where a cut falls; the selected slice's white | done |
| Step icons | Setup's flashes while open; groove's and the metronome's stay lit while on | The same, on the icon lights as Schwung lists them (CC 16-31, lights only); Shift held lights every icon under a step with a job | done |
| Track buttons | Each track's colour; while playing, its level (white when loud); a solo blue; a mute dim | The same for the bank in view | core |
| Play | Lit while playing | The same | core |
| Rec | Dim when it can record, flashing in the count-in, solid red recording, dark when it cannot | The same | done |
| Sampling | Pulses red in Sampling Mode | Red in Sampling Mode, pulsing while it records; dim where it can record (a kit or audio track) | done |
| Capture | Lit while there is something to keep, dark once cleared | The same | done |
| Brightness (Setup) | The lights dimmer; Play, Rec and Sampling keep their colours | Pads, steps and track buttons go down their own colour's darker versions (the palette's dim and dark rows, the greys' ramp), or stay where a colour has none; white lights dimmer; Play, Rec and Sampling as they are | done |
| Steps, Mixer | No Mixer | The sixteen tracks: each its colour, the selected one white, a muted one grey, a soloed one blue, an empty one dark; on the submixes steps 1-8, the picked one white, a soloed one blue, a muted one dark grey, one a track plays into light grey | done |
| Pads, Knob FX | No Knob FX | A kit's pads with Knob FX white, the rest dim; the steps the tracks with it bright | done |
| Pads, Pad FX | No Pad FX | The MPC's sixteen orange, Melodee's cyan, a sounding one white; the steps where the kept punches fall | done |
| Pads, Flex Beat | No Flex Beat | Pads 1-16 violet, pad 1 (Empty) grey, the one playing white | done |
| Looper, pads | (No Looper on the Move) | A loop's row: record red (blinking armed), orange overdubbing, its colour dim otherwise; play / stop its colour, white on the bar, dim stopped, blinking with a change waiting; undo white, redo grey; clear dim red, red while held | done |
| Looper, track buttons | (Tracks) | L1-L4 in their colours (mint, yellow, purple, sky), the selected one bright, an empty one dark; muted grey, soloed blue | done |
| Looper, steps | (The playhead) | The selected loop across its length, its place white; a take running, the bar's sixteenths red | done |
| Looper, Rec | (Recording) | Red while a loop records or overdubs, blinking while one is armed | done |
| Knob LEDs | Red with automation; with Mute held, red active, white off, dark none; green for a macro; all pulse while browsing effects | Lit for the knobs the screen uses; motion's colours with the sequencer | done |
| White buttons | Lit where they do something | The same | done |
| Left and Right, Play | Lit where they do something | Dim while there is a page of sixteen steps before (Left) or after (Right) the one in view, dark at the first or last page; in Loop Mode and on the other screens lit where they do something | done |
| Shift | Lit while held | Bright while held, blinking while locked (a double press) | done |
| Pads, Song | (No song view) | The bank's four lanes over eight bars: a clip's first bar bright in its track's colour, the rest dim, a muted clip grey, the cursor white, the playhead's bar green | done |
| Steps, Song | (No song view) | Sixteen bars: the loop's bright, the lane's clips dim, the cursor white, the playhead green | done |
| Buttons, Song | (No song view) | Copy, Delete and Loop lit on a clip; Sampling lit (EXPORT), red while exporting; Rec red while recording into the song | done |
| Pads, Print | (No PRINT) | The track's patterns of the bank: with notes dim in its colour, to print ice, the one playing pulsing; while printing done ice, printing pulsing | done |
| Steps, a track button held | (No job) | A frozen track's step ice | done |

## How the app runs the map

Every control goes through the table. `MelodeeApp::surface()` hands each
input to a `bindings::Gestures`, looks each use up with `bindings::find()`
(the screen on top's `screen_kind()`, the track's kind) and does its job:
the app's own (the track buttons, transport, the Volume knob, mute and
solo, typing), else the job of the screen on top (`Screen::job()`), else
that of the track's Play screen under it, else the sequencer's
(`src/app/sequencer.*`: the steps, bars and patterns, Rec, Capture), else
it opens the screen whose `Trigger` names the job (Tempo, Metronome,
Groove, Workflow, Repeat, Loop Mode, Session, the SEQ pages). Screens never read
buttons; `Screen::input()` only shows what is held. Holds come due in
`lights()`. The audio thread keeps a pad quiet while `pad_sounds()` says it
has another job (`Studio::quiet_pads()`).

What changed for the hands, from the app before the rule:

| Before | Now |
| --- | --- |
| Loop: Chop | Shift + push on the pad's sample: Sample Options, Chop |
| Note/Session (`Menu`): Load | The wheel's push on the Device View's pad (samples) or module (modules) |
| A synth's push: its menu | Shift + push |
| The wheel on a synth: its presets | The wheel to the preset, push, then the wheel (loaded as it turns) |
| Left / Right: a module's pages, a kit's pad | Shift + the wheel: the pages; Left / Right wait for the bars (wave 2) |
| Shift + Play: Tempo | Shift + Step 5; Shift + Play restarts the playing patterns |
| A track button: selects at once | Selects as it is let go; held, the sixteen |
| Typing: Back or Menu cancels | Back deletes a character; held, it cancels |

`docs/PARITY.md`'s Move controls column holds proposals from before the
rule (Shift + Step n as the MPC's Shift + Pad n, Menu to load, Shift +
Capture for Recall, Left / Right for pages): this map wins where they
differ.

## Undo steps

Undo needs nothing from a job but its name. The studio keeps a copy of the
project as the last step left it (`src/app/history.*`): Melodee's
`Project` (its bytes, the parts that changed), the sample and chop slots,
the patterns, the Move's own part (`MoveExtras`: colours) and each Schwung
module's values set through `Studio::synth_set()`. The app closes a step
(`Studio::close_step()`) after every press's job, and after a turn's: the
same knob or wheel turning on is the same step, until another control is
used or it rests two seconds (Melodee's rule); the service thread closes
its own after a sample or a module is loaded. Whatever changed since the
last close is the step.

A screen marks a step by changing the project as it does today (and
calling `Studio::changed()` for the autosave). It may:

- name it, for the screen and the undo list: `studio.name_step("CLEAR
  P3", track)` in its `job()`; else a knob's turns are its name and owner
  (`TUNE A05`, from `Screen::knob()` and `knob_owner()`), the rest the
  job's name spelled out (`DUPLICATE PATTERN`);
- say a change is no step (performance, as Melodee leaves out mutes,
  solos, the octave, the pad played, the pattern launched):
  `studio.not_a_step()`, or add the job to `no_step()` in
  `melodee_app.cpp`; the next close takes the change in without a step, and
  no undo touches it later;
- hold a step open past its press (a take): `studio.hold_step("TAKE",
  track)`, then `studio.release_step()`.

An undo puts the changed parts back and tells the engine: a `TrackLoad`
for each track it touched, the tempo and swing by their commands, and
anything else of the project (a bus, the master, the song) by rebuilding
the engine with the audio thread parked (`Studio::rebuild()`, the
transport going on from the top). A module comes back with its values, or
the module replaced is loaded again as it was. A project opened or made
forgets the steps, as in Melodee.

## The tests

`build/controls-tests` (`tests/controls_tests.cpp`, run by `./build.sh`)
reads the tables under "The map" above and, for every row not marked
*none*: finds the bindings table's entry carrying the same Control text and
status, and feeds that entry's input (the screen, the track, the held
modifiers, the control, the gesture) through `bindings::resolve()`,
expecting the entry's job back. Every entry in the table must have its row
here, so the doc and the code cannot drift. The gesture tracker (tap, hold,
long, double, used as a modifier) has tests of its own.

## Mockups

`build/melodee-move --ui-mockups DIR` draws the screens this map moves or
adds (`src/ui/mockups_controls.cpp`): `docs/ui/controls.png`; the
sequencer's (`src/ui/mockups_sequencer.cpp`): `docs/ui/sequencer.png`; Song,
its exports and PRINT (`src/ui/mockups_song.cpp`): `docs/ui/song.png`;
sampling's (`src/ui/mockups_sampling.cpp`): `docs/ui/sampling.png`.
