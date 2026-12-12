# Audio tracks

Previous: [Instrument and MIDI tracks](instrument-and-midi-tracks.md) · [Contents](../GUIDE.md) · Next: [Sequencing](sequencing.md)

An audio track records what comes into the MPC Sample, as an audio track
does on the MPC 3. Each take goes into the clip you record it in, and
plays wherever that clip plays: from the pads' pages, on **Clips** and
in the **Song**. The pads play nothing on an audio track.

## Make an audio track

1. Select an empty track with **PAD BANK** + pad. Stage shows the
   [track types](tracks.md#make-a-new-track). A new project opens on track 1
   with the track types.
2. Turn the encoder to **Audio**, the last card, and push it. Stage opens on
   **INPUT**.

![The Audio card](../images/screens/stageemptyaudio.png)

The project must have been saved once before you record: its takes are kept
beside it, in the folder `<project> Audio`.

## Input

Press **SAMPLE RECORD** on an audio track, or **B2** on Stage, to open
**INPUT**. The frame shows the clip in hand, numbered by its bars, and the
bars under it show the input's level, left over right.

![INPUT](../images/screens/stageaudioinput.png)

| Control | Action |
| --- | --- |
| **K1** (**SOURCE**) | What the track records: Rear L+R, Rear L, Rear R, Mic, USB L+R, USB L or USB R. |
| **K2** (**MONITOR**) | **Auto**: you hear the input while the track is armed or recording. **On**: you always hear it, also while you play or stop, and while a track that is not an audio track is selected (the first audio track set to On). **Off**: you never hear it. |
| **K3** (**GAIN**) | The input's gain, −12 to +24 dB (the same gain as Input Config's). |

With the built-in mic as the source, the speaker goes quiet while you hear
the mic, so it does not feed back. The header then shows **SPEAKER OFF**.
Plug in headphones to hear yourself.

While a MIDI track uses the other input (the rear inputs for Mic, the mic
for Rear), or a Looper loop records or overdubs from it, the source shows **IN USE**, is silent and does
not record.

### Hear the track's effects

The input you hear plays through the track, as its takes do: the track's
effects, EQ and compressor, level, pan and sends. **MUTE** on the track
silences it too.

- Takes are recorded without the track's effects, so you can change the
  effects later.
- Effects on the mixer's Input channel come before the track's. With
  **RECORD** on **WET** there, takes have those effects, and the track's
  effects are added when the take plays.
- An effect with latency on the track delays the input you hear. An effect
  with latency on another track does not. One on a submix the track plays to,
  on a bus or on the master does.
- A USB source with **USB-C in** set to **Direct** plays without effects, at
  the track's level and pan. Set it to **Tracks** (Settings, **AUDIO**) to
  hear them.

## Record

1. Select the clip to record into. An empty clip is **Free**: the take
   sets its length (see [Free length](#free-length)). A clip with a
   length set on **Clips** (**K1**), or with a take, records one pass of
   that length. **INPUT** says which: **RECORDS A1 BAR BY BAR** or
   **RECORDS A1 ONCE**.
2. Press **SEQ RECORD**. The clip's chip turns red: the track is armed.
   It shows **FREE** for an empty clip, and **REPLACES** when the clip
   already has a take. On other pages the header shows a red **FREE**,
   **1 PASS** or **REPLACES TAKE**.
3. Press **PLAY**. After the count-in (when Count-In is on), the take starts
   at the clip's top. For one pass: at the end of the pass recording
   stops, **SEQ RECORD** turns off and the clip plays on with its new
   take.

![Armed](../images/screens/stageaudioarmed.png)

![Recording](../images/screens/stageaudiorec.png)

- Press **SEQ RECORD** while the clip plays: the take starts the next
  time the clip comes round.
- On Song, **SEQ RECORD** records into a new clip at the cursor. See
  [Record into the song](song.md#audio-tracks).
- Press **STOP** to end a take early. What was recorded is kept.
- Recording into a clip that already has a take replaces it. Press
  **SHIFT** + **−** (Undo) to bring the old take back.

### Free length

An empty audio clip grows while you record, as a clip of notes does
(see [Free length](sequencing.md#free-length)).

1. Select an empty clip and press **SEQ RECORD**, then **PLAY**. The take
   starts at the clip's top, and the clip grows a bar at a time. The
   frame shows the bars so far and **BAR 3**.
2. Press **SEQ RECORD** again, or **STOP**. The clip ends at the end of
   the bar that is playing, and the take with it. A notice gives the
   length: **A1 · 3 BARS**.

![A Free take](../images/screens/stageaudiofree.png)

- Pressed in the first eighth note of a bar, the clip ends at the bar
  line just passed. The take plays to that line; what was recorded after it
  stays in the file, and **END** on **CLIP** brings it back.
- When other tracks play clips with notes, the clip takes the length
  of the longest of them, and records one pass of it.
- A take with nothing recorded leaves the clip Free. One undo removes the
  take and makes the clip Free again.

### Record a Looper loop

**COMMIT** on the Looper's sheet puts the loop into the clip in hand of
the selected audio track, as its take; the sheet names it: **TO 13 · A1**.
The clip takes the loop's length in whole bars, and the loop plays on.
A loop cannot be committed while it records or overdubs. **SHIFT** + **−**
(Undo) puts the clip back as it was. See [Looper](looper.md).

## Edit the take

**B1** (**CLIP**) edits the take of the clip in hand. The take always
plays from the top of its clip; **START** and **END** set which part of
the recording it plays. Turn the encoder for fine steps.

![CLIP](../images/screens/stageaudioclip.png)

| Page | K1 | K2 | K3 |
| --- | --- | --- | --- |
| **CLIP** | **START** | **END** | **LEVEL** (−60 to +12 dB) |
| **FADES** (**B1** again) | **FADE IN** | **FADE OUT** | **REVERSE** |
| **WARP** (**B1** a third time) | **WARP**: Off, Stretch or Repitch | **BPM** | **SEMI** (**SHIFT**: **FINE**) |

**B3** opens **FX**, as on other tracks: **−** / **+** move through the
effects, the encoder push edits one, **MUTE** turns it off or on and **ERASE**
removes it (see [Instrument and MIDI tracks](instrument-and-midi-tracks.md)). The track's level, pan and sends are on the
[mixer](mixer-and-effects.md#the-mixer).

## Clips and the Song

A take belongs to its clip. Copy the clip, or the whole track, and the
take comes with it. On the Song, place the clip on the track's lane like
any other clip: each clip shows the take's wave, and plays it each time
the clip starts.

![Takes on the Song](../images/screens/songaudio.png)

## Warp

A take plays at the speed it was recorded at. To have it follow the tempo,
turn **WARP** on (**B1** three times, **K1**), as with Warp on the MPC:

- **Stretch** plays it faster or slower and keeps its pitch. **SEMI** and
  **FINE** move its pitch without changing its length.
- **Repitch** plays it faster or slower, and its pitch moves with it.

**BPM** is the tempo the take was recorded at. Melodee sets it when you
record; change it if the take was played to another tempo.

![WARP](../images/screens/stageaudiowarp.png)

## Files

Each take is a 24-bit WAV file at the sample rate Melodee runs at, named
`Take 001.wav`, `Take 002.wav` and so on, in `<project> Audio` beside the
project. A `.peaks` file beside each take holds its overview for the screen.
**Save As** copies the folder with the project.

When a project opens, take files that no clip plays any more (takes you
undid or recorded over) are deleted.

When you [export to MPC 3](song.md#export), each audio track becomes an MPC 3
Audio track, and each clip's take an audio region in its scene.

When you open an MPC 3 project, each of its Audio tracks becomes an audio
track: the region at the start of each scene becomes that clip's take,
with its level, fades, warp and tune. A clip plays one take from its top,
so other regions are left out (the note after opening says so). Until you
save the project, its takes wait in a hidden folder beside the projects;
the first save copies them into the project's own Audio folder.

---

Previous: [Instrument and MIDI tracks](instrument-and-midi-tracks.md) · [Contents](../GUIDE.md) · Next: [Sequencing](sequencing.md)
