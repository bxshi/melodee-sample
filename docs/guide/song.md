# Song

Previous: [Sequencing](sequencing.md) · [Contents](../GUIDE.md) · Next: [Looper](looper.md)

Press **SHIFT** + **Pad 12** to open **Song**. Press it again on Song to close
it. Song's own keys stay its actions: **B1** (**EXPORT**), **B2** (**MUTE**)
and **B3** (**PLACE**, or **DUPLICATE** on a clip). Each track has a lane.
Each lane holds copies of that track's clips, placed on the timeline. On
this page a placed copy is a clip, and the track's own clip that it plays
(A1 to H16, the ones on Clips) is its source clip. The header shows the
cursor's bar and time, and the loop.

![Song](../images/screens/song.png)

| Control | Action |
| --- | --- |
| Encoder | Move the cursor by a bar. |
| Pads | Select a lane. An empty track opens its [new track cards](tracks.md#make-a-new-track), then comes back to Song. |
| **K1** | Zoom (4–64 bars). |
| **K2** / **K3** | The next clip's source clip and length (1–128 bars), or those of the clip under the cursor. **K2** steps through the track's source clips that hold notes and the next empty one (A1, A2 … H16). |
| **PAD BANK** | Show all 16 tracks at once, or the selected track's lanes again. With all tracks shown, copy, place and erase of a loop range work on every track. |
| **B3** | Place a clip with the source clip on **K2** and the length on **K3** at the cursor. The cursor moves to the clip's end, where the next one goes. On a clip: duplicate it after itself, the cursor on the copy. |
| **B2** (**MUTE**) | Mute or unmute the clip. The key's light is lit while the clip is muted. |
| **SHIFT** + **B2** (**MOTION**) | Open the source clip on the Motion page. |
| **SHIFT** + **B3** (**OWN CLIP**) | Give the clip its own copy of its source clip. |
| **SHIFT** + **B1** (**JAMS**) | The jams you played outside Song, to put after the end of the song (see [Jam capture](#jam-capture)). |
| Encoder push | Open the clip's notes: Roll, or Step Edit on a kit. On empty time, place a clip, as **B3** does. With a part in hand: place it at the cursor. |
| Encoder held | The Menu, with **COPY PART** (see [Sections](#sections)) and, on a clip, **MOVE CLIP** (see [Move a clip](#move-a-clip)). |
| **CHOP** | Split the clip at the cursor. |
| **ERASE** | Delete the clip. With a loop range: take its bars out (see [Sections](#sections)). |
| **SHIFT** + **ERASE** | Copy the clip, placed after itself. With a loop range: copy its bars. |
| **NOTE REPEAT** | Repeat the clip up to the next marker. |
| **LOOP** | Press it at the first bar, move the cursor, press it at the last bar: that is the loop. On a clip, press it twice without moving the cursor to loop the clip's bars. With a loop on, a press turns it off. |
| **SHIFT** + encoder push | Add a marker. On a marker: name it. |
| **−** / **+** | Jump between markers (with no markers, between clip edges). |
| **PLAY** | Play the song from the cursor. |
| **SHIFT** + **PLAY** | After the song stopped: continue it from the bar where it stopped. After the song played to its end: play it from bar 1. |

Each clip edit is one undo step. While the loop plays, each time it comes
round every track's clip plays its source clip from where the song is, so a
loop inside a longer clip stays in time. A clip you change while it plays
is heard from the next bar.

A clip that ends part way through its source clip stops its sounds at its end:
one-shot samples and held notes do not play on into the next bar. A clip
that ends at the end of its source clip lets them ring out. A muted clip after
it stops them.

**Tempo lane**: **SHIFT** + **K1** (**BAR TEMPO**) sets the tempo from the
cursor's bar. Turn it below 30 (**Off**) to remove that point. **SHIFT** +
**K2** (**SHAPE**) makes the change a **Step** at its bar or a **Ramp**
from the point before. Before the first point, the project's tempo plays:
pressing a scene that has its own tempo changes it.
With points, the lane shows over the tracks with the tempo at the cursor.

![The tempo lane](../images/screens/songtempo.png)

## Move a clip

1. Put the cursor on the clip.
2. Hold the encoder to open the Menu and choose **MOVE CLIP**. The cursor
   goes to the clip's first bar and the header shows **MOVE** and its bars.
3. Turn the encoder to the new first bar. **−** and **+** jump between
   markers. The clip shows where it would land.
4. Push the encoder or press **B3** (**PLACE**).

![A clip in hand on Song](../images/screens/songmove.png)

A clip moves on its own track and nothing else shifts. It lands only on free
bars: over another clip it has a red outline, and placing it says **Bars not
free**. **B1** (**CANCEL**) or **ERASE** leaves the clip where it was, and so
does the pad of another track. The move is one undo step.

## Insert a scene

Put a whole scene into the song, on every track at once. This needs
Settings > **SEQ** > **Scenes** on **On**.

1. On [Scenes](sequencing.md#scenes-page), press the scene's pad.
2. Hold the encoder to open the Menu and push **INSERT INTO SONG**. Song
   opens with the cursor at the song's end. The header shows what is in
   hand: **VERSE · 4 BARS**.
3. Turn the encoder to the bar you want, or press **−** / **+** to jump
   between markers. To add it at the end, leave the cursor where it is.
4. Push the encoder, or press **B3** (**PLACE**). What is at the cursor and
   after it moves on to make room, on every track. The cursor goes to the
   part's end: push again to place it once more.
5. Press **B1** (**CANCEL**) or **ERASE** to put it down. Leaving Song does
   that too.

![A scene in hand on Song](../images/screens/songinsert.png)

- The part is as long as the scene's longest clip with notes, in whole
  bars. Shorter clips repeat.
- Each track gets a clip that plays the clip the scene keeps for it. A track
  that is off, or on an empty clip, gets none. A track muted in the
  scene gets a muted clip.
- The scene's own clips are the source clips: edit one and both change.
  **SHIFT** + **B3** (**OWN CLIP**) gives a clip its own copy of its source clip.
- The scene's name, or **SCENE** and its number, becomes a marker. Placed
  twice in a row, it gets one marker.
- The scene's own tempo goes into the tempo lane. What comes after keeps
  the tempo it had.
- A scene without a tempo plays on at the song's tempo. Placed where the
  song has no tempo point yet, it keeps the tempo you hear when you press its
  pad, if another scene has a tempo of its own.
- The loop range moves on with the bars it is on.
- Each placing is one undo step. With no room left (256 clips or 999 bars)
  nothing changes and the screen says **Song full**.

## Sections

**COPY PART** copies the part at the cursor, from its marker to the next one
(or the song's end), on every track:

1. Put the cursor in the part.
2. Hold the encoder to open the Menu and push **COPY PART**. The header
   shows the part's name and bars.
3. Move the cursor and push the encoder, or press **B3** (**PLACE**), as for
   a scene.

The part's markers and tempo changes come with it. In a song without
markers, the whole song is one part.

The loop range marks any other section to copy or take out.

1. Move the cursor to the section's first bar and press **LOOP**. Move
   the cursor to its last bar and press **LOOP** again. The
   header shows **LOOP** with the bars.
2. Press **PAD BANK** to work on all tracks (the header shows **ALL**), or
   leave it to work on the selected track.
3. Press **SHIFT** + **ERASE** to copy the section. The header shows
   **COPY** and its bars.
4. Move the cursor and push the encoder, or press **B3** (**PLACE**). What
   is at the cursor and after it moves on to make room. Push again to place
   another copy after it, for example to make a part longer. Press **B1**
   (**CANCEL**) or **ERASE** to stop.

To take a section out, set the loop range and press **ERASE**. What comes
after it moves back to close the gap. With all tracks shown, markers and
tempo points move too, and a copy brings its own. Each placing and each
erase is one undo step.

Playing from a bar after the loop range, the song plays on to its end and
stops.

## Record into the song

With **SEQ RECORD** on while the song plays, each clip you launch
is placed in the song.

1. Press **PLAY** on Song. The song plays from the cursor.
2. Press **SEQ RECORD**.
3. Launch clips or scenes: on Clips, on Scenes, or with **SEQ**
   held. Each launch places a clip on that track's lane where it starts: at
   the next bar, or with Settings > **SEQ** > **Launch** on **Clip end**
   when the clip playing on the track (for a scene, the longest clip
   playing) ends. Until then the clip playing goes on.
   The placed clip grows a bar at a time while its source clip plays. After 128 bars a
   new clip carries on.
4. Press **SEQ RECORD** again, or **STOP**. Each clip ends with the bar that
   was playing.

Pad FX punches you play while recording are written into the song too.
They end where the song ends.

### Audio tracks

On an audio track's lane, **SEQ RECORD** records the track's input onto the
lane. The input is the one set on Stage's **INPUT** (**B2**).

1. Press the track's pad to select its lane. Move the cursor to the bar to
   start on.
2. Press **SEQ RECORD**, then **PLAY**. After the count-in the take starts
   at the cursor, in a new clip whose source is the track's first empty clip. The clip
   has a red frame and grows a bar at a time.
3. Press **SEQ RECORD** again, or **STOP**. The clip ends with the bar that
   was playing. Its source clip is as long.

- Press **SEQ RECORD** while the song plays: the take starts on the next bar.
- Clips under the take give way to it.
- With a loop on, the take stops when the loop comes round. A take is 128
  bars at most.
- **SHIFT** + **−** (Undo) takes back the clip and its take together.

## Jam capture

Melodee keeps each jam. From **PLAY** to **STOP** outside Song, it notes
for every bar the clip each track plays, the tracks that are muted, the
tempo and the scenes you launch. You do not have to arm anything. Each
run from **PLAY** to **STOP** is a jam of its own. Song shows how many
there are at the bottom right (**3 JAMS**), with a red dot while one is
being written.

1. Play your clips: launch clips and scenes, mute and unmute
   tracks, change the tempo.
2. Press **STOP**.
3. Open Song (**SHIFT** + **Pad 12**) and press **SHIFT** + **B1**
   (**JAMS**).
4. Turn the encoder to pick a jam, and press **B3** (**TAKE**).

**JAMS** shows the picked jam large: the scenes you launched, the bars,
and each track's clips. Under it, each jam has a row with a small picture
and its length, the newest first.

| Control | Action |
| --- | --- |
| Encoder, **−** / **+** | Pick a jam. |
| **K1** (**FROM**) / **K2** (**TO**) | The first and last bar to take. The rest is dimmed. |
| **B2** (**PLAY**), **PLAY** | Play the jam from **FROM** to **TO**, as Song will. Press it again, or **STOP**, to stop. |
| **B3** (**TAKE**), encoder push | Put the bars after the end of the song. |
| **ERASE** | Delete the jam. |
| **B1** (**BACK**) | Back to Song. |

**TAKE** puts the bars after the end of the song, or at bar 1 when the song
is empty, and goes back to Song:

- Each run of the same source clip on a track becomes one clip. A track that
  played nothing, or an empty source clip, gets no clip there.
- Bars where a track was muted (or another track was soloed) become muted
  clips. **B2** (**MUTE**) brings one back.
- Each launched scene gets a marker with its name, or **SCENE** and its
  number.
- Tempo changes become steps in the tempo lane.

**TAKE** and **ERASE** are one undo step each. A jam stays in the list after
you take it. Melodee keeps the newest 8 jams and saves them with the
project. A run shorter than 2 bars is not kept. A jam fills Song up to 999
bars and 256 clips; the message says when some was left out.

## Export

Press **B1** (**EXPORT**):

- **B2** exports. Turn the encoder first to choose what: a **MIXDOWN**
  (32-bit float, 24-bit or 16-bit WAV), **STEMS** (one WAV per track and
  bus, one per submix the tracks play into, each kit pad the song plays, and
  the mix), a **MIDI FILE**, an **MPC 3** project or an Ableton
  **LIVE SET**. The key shows the choice. Then name the export (see
  [Naming](projects-and-files.md#naming)). A **MIDI FILE**, an **MPC 3**
  project and a **LIVE SET** also work with an empty song: they take the
  clips.
- **B3** (**CLIP**) writes the song into a new clip on each track, end to end.
- **B1** (**CANCEL**) goes back to the song.

![Export](../images/screens/songexport.png)

Exports go to `Melodee/Mixdowns`, `Melodee/Stems/<name>/` and
`Melodee/MIDI` on the card. A `.mid` file in the browser loads its notes
onto the selected track's clip.

### Stems of kit pads

**STEMS** also writes each kit pad the song plays as a WAV of its own, in a
folder for each kit beside the kit's own WAV: `03 Drums pads/A01 Kick.wav`
is pad A01 of track 3, named after its sample.

- A pad's WAV is the pad after its own effects, volume and pan, at the kit
  track's level, pan and mute, as its pad sends are taken. The kit track's
  effects, filter and mixer strip are not on it: with none on the kit, its
  pads add up to the kit's WAV.
- The kit's own WAV holds all its pads, as before. Use one or the other, not
  both.
- With a plug-in on in the kit's
  [MIDI FX](instrument-and-midi-tracks.md#midi-fx-on-kits), the pads that only
  the plug-in plays get a WAV too. Melodee then looks at every pad from A01 to
  F12 that has a sound, so the stems can take longer to write.
- A pad that stays silent in the song gets no WAV. A frozen kit's pads are
  not split.
- When there are more stems than one play of the song can write to the card,
  **STEMS** plays the song again for the rest of the pads. The header's job
  pill says which pass runs (**STEMS 2/3**). Each play has the same hits.

### MPC 3 project

**MPC 3** writes `Melodee/MPC 3/<name>.xpj` and its `<name>_[ProjectData]`
folder with the samples. MPC One, Live, Key, X and the MPC 3 software open it.

- Each kit track becomes a drum track. Its pads keep their samples, layers,
  trim, loop, tune, level, pan, mute group, envelope, filter and warp.
- A pad playing an instrument (SFZ, MPC keygroup program, EXS, DecentSampler),
  and a sample pad its clips play at other pitches, becomes a keygroup
  track of its own. Its notes go with it.
- A keygroup track becomes an MPC keygroup track.
- An audio track becomes an MPC audio track. Each clip's take becomes an
  audio region in each sequence that plays it.
- A plug-in track becomes an audio track of its prints. The export prints
  each clip with notes first, skipping prints that are up to date. The
  project needs a file for its prints: save it first.
- Each scene becomes an MPC sequence. Each track plays the clip the
  scene keeps for it, nothing where it keeps the track off, and clip 3
  in sequence 3 where it keeps nothing. The song becomes one sequence,
  **Song**, in the first free number, and MPC 3 opens on it.
- A MIDI track becomes an MPC MIDI track on its channel, with its bank and
  program. Pick its output port on the MPC.
- A track sent to a submix plays into the same submix in MPC 3. Each
  submix a track plays into keeps its level, pan, mute and solo.
- Effects, sends, the mixer's strips (trim, EQ, compressor, width), a
  submix's name, muted buses, the song's tempo changes and samples that are
  not WAV files are left out. The message after the export says what was
  (**MIXER LEFT OUT** for the mixer).

### Ableton Live Set

**LIVE SET** writes `Melodee/Ableton/<name> Project/` with `<name>.als` in
it and a copy of every sample in `Samples/Imported/`. Copy the whole folder
to a computer and open the `.als` in Ableton Live 12.1 or later.

- Each scene becomes a scene in Session View, with its name and tempo.
  A track's clip in it is the clip the scene keeps for it, none where
  it keeps the track off, and clip 3 in scene 3 where it keeps nothing.
- The song is laid out in Arrangement View. Its markers become locators,
  its loop becomes Live's loop and its tempo changes become tempo
  automation.
- Notes play as they do in Melodee: swing, ratchets, the clip's speed
  and each lane's own length are written out.
- Each kit track becomes a Drum Rack with a Simpler on each pad. Pads keep
  their sample, trim, level, pan, tune, envelope, one shot or gate, loop,
  reverse, warp and velocity layers. A mute group becomes a choke group.
- A pad its clips play at other pitches becomes a track of its own with
  a Simpler. A keygroup track becomes a Simpler, or a Sampler for an
  instrument with several zones (Sampler needs Live Standard or Suite).
- A plug-in track becomes a MIDI track of its notes with no instrument,
  plus an audio track of its prints beside it. The export prints each
  clip with notes first, as for MPC 3: save the project first.
- A MIDI track becomes a MIDI track. Each clip sends its program.
- An audio track's takes become audio clips.
- Each track keeps its level, pan, mute, solo and sends. Buses that tracks
  send to become return tracks.
- Effects, Motion, pad filters, pad sends, the mixer's strips, the
  submixes and muted buses are left out: a track sent to a submix plays to
  the master. The message after the export says **MIXER LEFT OUT**
  when the mixer had any of them.

---

Previous: [Sequencing](sequencing.md) · [Contents](../GUIDE.md) · Next: [Looper](looper.md)
