# Tracks

Previous: [Basics](basics.md) · [Contents](../GUIDE.md) · Next: [Kits and sampling](kits-and-sampling.md)

## Select a track

Hold **PAD BANK** and press a pad. This works on any page. Pad 1 is track 1.
To see the tracks side by side, open the [mixer](mixer-and-effects.md#the-mixer):
its pads select tracks too.

While **PAD BANK** is held the pads are the tracks, and the screen stays on
the page you are on. Only the keys change: **TRACKS**, **MOVE** and
**COPY**. Holding **PAD BANK** never changes the bank; only a tap does.
**K1**–**K3** set the selected track's level, pan and send to bus A while
it is held, on any page.

- Press **B1** (**TRACKS**) to open the mixer on the tracks.
- Press **B2** (**MOVE**), then a track, then a pad to move the track there.
  A track already there swaps places with it. The track takes its sound,
  clips and mixer strip, and everything that refers to it: its Song
  clips, Looper sources, Knob FX tracks, sidechain keys, the Pad FX punches
  kept in any clip, and **MOD** and **MACRO** lanes.
- Press **B3** (**COPY**) or **SHIFT** + **ERASE**, then a track, then a pad
  to copy the track there.
- During a move or copy the screen shows the tracks. **B1** (**BACK**) steps
  back.
- Press **ERASE** + pad to clear that track (one undo).
- Turn the encoder or press **−** / **+** to change the kit's bank.

![Moving a track](../images/screens/movetrack.png)

## Track colour

Each track has a colour: track 1 coral, track 2 amber and so on. You can
give a track another colour, for example a watery blue for a pad sound.

1. Select the track.
2. On the mixer, hold the encoder to open the Menu. Push **TRACK COLOUR**.
3. The pads light in the 16 colours. Press a pad, or turn the encoder, to
   pick a colour. The track shows it at once: on the screen, on the pads
   and on the fader light.
4. Press **B3** (**DONE**) or push the encoder to keep it. **B1** (**BACK**)
   keeps the colour the track had. **B2** (**DEFAULT**) gives the track the
   colour of its place again.

A track keeps its colour when you move or copy it, and when you clear it.
Its clips, Song clips and kit pads set to the track's colour take it too.
Undo puts the colour back. The project keeps it; older Melodee versions open
the project with each track in the colour of its place.

## Track speed

A track can play its clips slower or faster: ×1/64, ×1/32, ×1/16, ×1/8,
×¼, ×½, ×¾, ×1, ×1½, ×2 or ×4. Set it on Clips with **SHIFT** + **K3**
(**SPEED**). At ×1/64 one bar of the clip lasts 64 bars. The notes stay as
written. The Clips header and track list show the speed when it is not ×1.

## Track direction

A track can play its clips' steps forward (**FWD**), backward (**REV**) or
in a new order each pass (**RND**). Press **SHIFT** + **LOOP** on Clips to
step through them. A step is one step of the clip's Q; each note keeps its
place in its step and its length.

- **REV** plays the last step first.
- **RND** plays every step once a pass, in an order of its own each pass.
  The orders are the same each time the clip plays from the top.
- Motion and its locks follow the steps. A kit lane of its own length turns
  round on its own length.
- The editors' playhead shows the step that plays.
- An audio track plays forward.

The Clips header shows ◀ or a die beside the speed, and so does the
playing clip's cell.

## Make a new track

A new project has no tracks: it opens on track 1 with the track types.

Select an empty track with **PAD BANK** + pad (on the mixer, then push the
encoder), or press **SAMPLE** on an empty track. Stage shows the track types
as on the MPC: **Drum**, **Keygroup**, **Plugin**, **MIDI** and **Audio**. Turn the encoder to move along the
cards and push it to pick the card in the middle. Making a track is one undo
step.

![An empty track](../images/screens/stageemptytypes.png)

| Type | Push |
| --- | --- |
| **Drum** | Opens the Drum sources (below). |
| **Keygroup** | Makes a [keygroup track](instrument-and-midi-tracks.md#keygroup-tracks): one instrument or sample played across the keys. The Samples browser opens for it. **B1** (**CANCEL**) at the top of Samples leaves the track empty. |
| **Plugin** | Makes a plug-in track. The plug-in picker opens. The track stays empty until you pick a plug-in. |
| **MIDI** | Opens the MIDI ports (below). |
| **Audio** | Makes an [audio track](audio-tracks.md), which records the input into its clips. Stage opens on its **INPUT**. |

Drum and MIDI show their sources next. Push makes the card in the middle.
**B1** (**BACK**) goes back to the types.

![Drum sources](../images/screens/stageemptykit.png)

| Source | Makes |
| --- | --- |
| **DRUM** Card | A kit. The Samples browser opens for its first sample. **B1** (**CANCEL**) at the top of Samples leaves the track empty. |
| **DRUM** Empty | A kit with no samples. |
| **DRUM** Input | A kit. Sample Record opens to record its first sample. |
| **MIDI** Out jack | A MIDI track on the MIDI Out jack. |
| **MIDI** USB-C | A MIDI track on the USB-C port. |
| **MIDI** All USB | A MIDI track on every USB MIDI device. |

Until the track is made, the other buttons wait. **PLAY**, **STOP** and
**TAP TEMPO** still work, and **PAD BANK** + pad selects another track.
**SHIFT** + **Pad 16** opens Project and **SHIFT** + **Pad 8** opens
Settings, as printed. The [Menu](basics.md#the-menu) reaches them too.

On the types, **B1** (**CANCEL**) selects the nearest track that is not
empty. When every track is empty, **B1** has no job.

When you pick an empty track with a pad (on the mixer, with **PAD BANK**
held, or on a Song lane), Stage opens and, once the track is made, you go
back to the page you picked it on.

## Freeze a track

Freezing renders a track's clips to audio files (prints) on the card.
The frozen track plays the prints instead of its sound and its effect
chain. This saves CPU. The pads still play the sound live.

1. Select the track.
2. Press **SAMPLE RECORD** to open the **PRINT** sheet. On a kit, press
   **SAMPLE RECORD** for Record, then **B3** (**PRINT**).
3. The pads are the track's clips. Lit pads are printed. Tap a pad to
   leave its clip out or take it back. **B2** (**ALL**) lights every
   clip with notes. **−** / **+** change the bank of clips.
4. **K1** (**TAP**): **Post FX** prints the sound with its effect chain;
   **Pre FX** prints the sound alone, and the chain runs live.
5. **K2** (**TAIL**): **Loop** (the end wraps into the start), **Ring** (one
   pass and its tail) or **Cut** (one pass).
6. Press **B3** (**FREEZE**).

![The PRINT sheet](../images/screens/print.png)

Beside the pads two bars show the card and the CPU. **CARD**: the card's
used space, with the part the prints take in ice and their size in MB.
**CPU**: the track's load, with the part the freeze saves in ice and how
much that is (**−22 %**). While the prints
are made, **B1** (**CANCEL**) calls them off. The track plays live until the
prints are ready, then switches on a bar line.

To freeze single clips, hold **SEQ** and press **SAMPLE RECORD**: each
clip pad freezes or thaws that clip. The prints are made when you let
go of **SEQ**. The other clips play live.

**SHIFT** + **B3** (**DEEP FREEZE**) freezes every clip with notes and
also unloads the track's plug-ins to save memory; its pads then play
nothing. It works on the PRINT sheet and on a frozen track's Stage.

A plug-in in the track's [MIDI FX](instrument-and-midi-tracks.md#midi-fx) can
play in a clip that has no notes. While such a plug-in is on, **ALL** and
**DEEP FREEZE** also take the clips without notes that the track uses: the one
it is on, and those in its clip chain, a scene or the song (a muted Song clip
does not count). When a deep-frozen track starts to use another such
clip later, Melodee prints it then. The clip is silent until its print is
ready.

MIDI tracks cannot be frozen yet: their sheet says **MIDI TRACKS** Later.

Level, pan, sends, mute and solo stay live on a frozen track. A kit's pad
sends are printed with it and still reach the buses. Stage and the Menu's
header show a snowflake on a frozen track; Stage shows the print of the
clip playing. Cards whose values the print holds are dim with a snowflake.

Changing anything a print is made of (the sound, a pad, the chain, a
frozen clip's notes) asks **Unfreeze track N?** first: **B3**
(**UNFREEZE**) or **B1** (**CANCEL**). A deep-frozen track plays nothing
live, so a change to any of its clips asks, also to one without a print.
On other frozen tracks you can change a clip without a print: it plays
live. **SEQ RECORD** asks on every frozen track. If you arm it on another
track and then press **PLAY** on a frozen one, the clips play, Melodee asks,
and nothing is recorded.

Another track copied onto a frozen one is printed again. A deep-frozen
track takes all the clips that came. A MIDI track, or a kit with pads sent
to submixes, plays live there.

To unfreeze, open the **PRINT** sheet and press **SHIFT** + **B1**
(**UNFREEZE**), or press **B3** (**UNFREEZE**) with no clip lit. A
deep-frozen track shows **THAWING** while its plug-ins load again; the
prints play meanwhile. The prints stay on the card. At the next freeze,
only clips you changed are printed again.

---

Previous: [Basics](basics.md) · [Contents](../GUIDE.md) · Next: [Kits and sampling](kits-and-sampling.md)
