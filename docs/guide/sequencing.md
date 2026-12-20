# Sequencing

Previous: [Audio tracks](audio-tracks.md) · [Contents](../GUIDE.md) · Next: [Song](song.md)

## Scenes

A clip is one track's notes and Motion. A scene is a set of clips, one for
each track. Up to version 0.14.2, Melodee called a clip a pattern and a scene
a sequence.

Scenes are off by default: each track plays the clip you put it on, and
nothing else changes it. To use scenes, set [Settings](settings.md) >
**SEQ** > **Scenes** to **On**. With **Scenes** off:

- **SEQ** opens Clips. There is no Scenes page, and **B1** stays on
  Clips.
- A clip you launch and a mute you set are not kept in any scene. The
  Clips header shows no scene, the cells show no **S1** and the track
  list shows no ≠.
- **SHIFT** + pad with **SEQ** held launches a clip, as a pad does.
- Turning **Scenes** off leaves every track where it is. What the
  project's scenes keep stays in the file and comes back when you turn
  **Scenes** on.

The rest of this section is for **Scenes** on.

A scene keeps one clip for each track, or keeps the track off.
Launching a scene puts every track on its clip when the scene
playing ends, as on the stock app (see [When a launch starts](#when-a-launch-starts)).

- The scene you launched last is the scene in hand. When you launch a
  clip on a track (on Clips, or with **SEQ** held), the scene in
  hand keeps it.
- A new scene keeps nothing: launching it changes no clips, and every
  track plays on. The first clip you launch in it keeps the clips of
  all the tracks as they play now.
- **SEQ** + **STOP** turns the selected track off in the scene in hand.
  It stops where a launch would start. Press **SEQ** + **STOP** again, or launch one of
  its clips, to turn it back on.
- A scene keeps track mutes. Mute a track (**MUTE** + pad) and the
  scene in hand keeps it muted. Launching a scene mutes and unmutes
  its tracks as it keeps them, when its clips start. A track the scene keeps
  nothing for keeps its mute.
- Clips are shared. When two scenes keep the same clip, an edit
  changes both. To change one of them, copy the clip (hold a pad and
  press another) and launch the copy. A scene copy (**SHIFT** + **ERASE**
  on Scenes) gets copies of the clips.
- Follow actions, chains and the song do not change what a scene keeps.

### When a launch starts

While playing, [Settings](settings.md) > **SEQ** > **Launch** sets when a
launch starts:

- **Clip end** (the default, as on the stock app): a clip you launch
  starts when the clip playing on its track ends. A scene starts when
  the longest clip playing on any track ends. All its tracks start
  together, with the scene's tempo and mutes. A track turned off with
  **SEQ** + **STOP** stops there too.
- **Next bar**: the launch starts at the next bar.

A launch always starts on a bar line. When a clip's length is not whole
bars, the launch starts on the first bar line after the clip ends. While a
launch waits, its cell or pad blinks, the place bar is amber and the notice
has a clock. Press another pad to change what comes next. When stopped, a launch starts at once.

Chains, VARY's result, a new take, a capture, an undo and a clip opened on
Song start at the next bar. While the song plays, Seq Record writes a launch
where it starts (see [Song](song.md)).

Press **SEQ** to open the scene pages. **B1**–**B3** are **SCENES**
(**CLIPS** with Settings > SEQ > **Scenes** Off), **ROLL** and
**MOTION**. **SEQ** opens the page last open on the selected
track (Scenes, or Clips with **Scenes** off, until you open
another). On one of these pages, **SEQ** goes to Scenes (Clips with
**Scenes** off). **SHIFT** + **SEQ** opens Step Edit (see
[The clip editors](#the-clip-editors)).

**Scenes** shows the bank's 16 scenes, laid out as the pads: pad 1
bottom left, pad 13 top left. Press a pad to launch its scene at the next
bar (at once when stopped). See [Scenes page](#scenes-page) for the
rest of the page.

![Scenes](../images/screens/scenes.png)

## Clips

Press **B1** again on Scenes to open **Clips**. The long dot under **B1**
shows which of the two pages is open. Clips is the page for one track: use
it to pick the clip the track plays in the scene in hand.

**Clips** shows the selected track's 16 clips of the bank in view, laid
out as the pads. Press a pad to launch the clip in that cell on the
selected track only. The scene in hand keeps it. The header shows the
scene in hand (**SCENE 2**), with its name when it has one. When there is
room, the header also shows the bank
(**BANK A**) and Rec Quantize: a magnet with **ON** or **OFF**. A track at
another speed shows its speed (**×2**) on the right.

![Clips](../images/screens/patterns.png)

Each cell shows:

- The clip's name: its bank and pad, **A1** to **H16**. Every page and
  notice names a clip this way. ▶ when it plays. A clock and a blinking
  ring when it is queued (see [When a launch starts](#when-a-launch-starts)).
- A tint when the clip has notes.
- An arrow when the clip has a follow action.
- The scenes that keep the clip: **S1 S2**, or **S1 +2** for more. An
  edit to the clip changes all of them.

The right side lists the eight tracks in view: the track's direction (▶
forward, ◀ **REV**, a die **RND**), the clip each one plays, the track's
speed when it is not ×1, and a progress bar (– when nothing plays). **OFF** marks a track that is off
in its scene. A ≠ mark shows a track that is not on the clip the
scene in hand keeps for it (a follow action, a chain or Song moved it).
Push the encoder to put every track back. The pads light as the cells.

| Control | Action |
| --- | --- |
| Pad | Launch the selected track's clip (see [When a launch starts](#when-a-launch-starts); at once when stopped). |
| Hold a pad + pad | Copy the clip. Press **PAD BANK** between the two to copy to another bank. |
| **ERASE** + pad | Clear the clip: its notes and Motion (one undo). |
| **ERASE** alone | Clear the selected track's clip the same way. |
| **SHIFT** + **ERASE** | Copy a clip: press the clip, then where it goes (on this or another track). |
| **SHIFT** + pad | The printed **SHIFT** jobs. |
| Encoder | Select the previous / next track. |
| **SHIFT** + encoder | Move the playhead by one grid step. Stopped, this sets where **SHIFT** + **PLAY** continues from. |
| Encoder push | Launch the scene in hand again: every track goes back to the clip it keeps. |
| **PAD BANK** | Clip bank A–H. The bank LEDs show it. |
| **−** / **+** | Select the previous / next track. |
| **K1** | Clip length: Free, 1 to 16 bars one bar at a time, then 24, 32, 48, 64, 96 and 128 bars. **Free** is there for an empty clip: the first take sets the length (see [Free length](#free-length)). **SHIFT**: the length in 16th notes, 1 to 64 (up to four bars of 4/4). The card shows a length that is not whole bars as 16ths: **7/16**. Notes past a shorter length are kept and play again when the clip is longer. |
| **K2** | Grid (Q): 1/4 to 1/64, with triplets. **SHIFT**: time signature: the project's, or with a tempo for each clip the selected clip's own (see [Tempo](#tempo)). |
| **K3** | Swing of the selected track's clip (50–75 %, 50 % is straight): each note nearest every second step of the grid plays that much later. Time Correct's **K3** sets the same swing. The swing for every track is on [Tempo](#tempo). **SHIFT**: the track's speed, ×1/64 to ×4 (see [Track speed](tracks.md#track-speed)). The metronome level is on [Tempo](#tempo). |
| **SHIFT** + **LOOP** | The track's direction: **FWD**, **REV** or **RND** in turn (see [Track direction](tracks.md#track-direction)). |
| **SHIFT** + **B1** | **SCENE**: the tempo and name of the scene in hand. Not with **Scenes** off. |
| **SHIFT** + **B2** | **FOLLOW**: the selected clip's follow action. |
| **SHIFT** + **B3** | **VARY**: the variation sheet. |

**SHIFT** + **B1** or **B2** again goes back to the clip cards. **B1**
goes to Scenes (with **Scenes** off, **B1** stays on Clips).

**SHIFT** + **PLAY** continues from where playback stopped: the selected
track's place in its clip, also on a track at another speed.

**VARY**

![VARY](../images/screens/patternsvary.png)

- Turn the encoder to pick Thinner, Busier, Humanised, Reversed, Octave up
  or Octave down. Octave up and Octave down are not available on a kit.
  The sheet's title names the clip the result goes into (**Into A3**).
- **K1** sets the amount of Thinner, Busier and Humanised. Its card stays in
  view under the sheet.
- Push the encoder or press **B3** (**DO IT**) to write the result into the
  next empty clip. It plays from the next bar. **B1** (**BACK**) closes
  the sheet.

## Hold SEQ

Hold **SEQ** on any page. The pads become the selected track's clips, as
on Clips:

- The playing clip is bright, a queued clip blinks, clips with
  notes are dim.
- Press a pad to launch that clip on the selected track (see
  [When a launch starts](#when-a-launch-starts); at once when stopped). The other tracks play on. An empty clip starts
  as long as the one playing. The scene in hand keeps it.
- Each pad you press launches its clip: the last one pressed plays.
- To make a **chain** of clips (up to eight), hold the first pad and
  press the others in order. Each plays once, then the next. A pad you
  press later launches its clip and ends the chain.
- **SHIFT** + pad launches that **scene** on every track, as on
  Scenes. While **SHIFT** is held, the pads and the sheet show the
  scenes. Hold the first scene's pad and press others for a
  chain of scenes. Each scene plays as long as the selected track's clip in
  it, then the next one starts.
- To copy a clip, use **SHIFT** + **ERASE** (below), or hold a pad and
  press another on Clips without holding **SEQ**.
- **ERASE** + pad clears the clip's notes and Motion (one undo).
  **SHIFT** + **ERASE** copies a clip: press the clip, then where it
  goes.
- **−** / **+** launch the previous / next clip.
- To launch scenes with **SEQ** + pad and clips with **SEQ** +
  **SHIFT** + pad, set **Seq + pad** to **Scenes** in
  [Settings](settings.md) > **SEQ**. A chain of clips is then **SEQ** +
  **SHIFT** + held pad + pad.
- **STOP** turns the selected track off where a launch would start (with
  **Scenes** on, in the scene in hand). Press it again to turn the
  track back on.
- **K1**–**K3** set the length, grid and swing of the selected track's
  clip. The encoder sets the tempo.
  Push it to switch between whole BPM and tenths.
- **B1**–**B3** open Scenes (Clips with **Scenes** off), Roll and
  Motion.
- **PAD BANK** steps the bank A–H (**SHIFT**: back).
- **SEQ RECORD** starts a new take in the track's next empty clip. While
  playing, recording starts at once and the take starts at the next bar.
  Notes you play before that bar land in the take's last bar.
- **SAMPLE RECORD** freezes or thaws clips. See
  [Freeze a track](tracks.md#freeze-a-track).

After 0.3 seconds the sheet shows the selected track's clips and the
tempo. The clip that plays is lit, the one that plays next blinks, and
with a chain a small number on a pad shows its place in the chain. With
**SHIFT** held the sheet shows the scenes, and **OWN** shows a track that
is not on the clip the scene in hand keeps for it. **NOW** **OFF**
shows a track that is off in the scene in hand.

![SEQ held: the sheet](../images/screens/seqchain.png)

## Record

1. Select a track and a clip.
2. Press **SEQ RECORD**. When stopped, this arms recording.
3. Press **PLAY**. Recording starts. When playing, **SEQ RECORD** records at
   once.
4. Press **SEQ RECORD** again to stop recording. Playback continues.

![Recording armed](../images/screens/recarmed.png)

Recording adds to the notes already in the clip. Each take is one undo
step. Turn a knob while recording to record it as Motion. On Chop, the slice
pads record too (see [Recording slices](kits-and-sampling.md#recording-slices)).

- **SHIFT** + **Pad 4**: count-in on or off. A pad hit in the last
  sixteenth of the count-in records at the start of the take, as long as
  you held it.
- **SHIFT** + **TAP TEMPO**: metronome Off, On, or Rec (only while
  recording).
- **SHIFT** + **Pad 10**: **Rec Quantize** on or off, as on the stock MPC.
  Notes land on the clip's Q (**K2** on Clips). While recording is
  armed, the header shows it in red: a magnet and **Q 1/16**
  (the clip's Q), or **Q OFF**. The Clips header also shows a magnet
  with **ON** or **OFF** when there is room. Mutes and solos have their own
  setting, **Mute quantize** (see [Mute and solo](basics.md#mute-and-solo)).
- Hold **PLAY** while playing: Fill. Notes with a FILL condition play.
- **ERASE** + **SEQ RECORD** on a kit: erase all notes of the selected pad
  (one undo).

### Free length

A new clip is **Free**: you do not set its length before you record. The
**K1** card shows **Free**.

1. Select an empty clip. **K1** shows **Free**.
2. Press **SEQ RECORD** and play. The clip grows a bar at a time. The
   card shows **A1 FREE** and the bars so far.
3. Press **SEQ RECORD** again, or **STOP**. The clip ends at the end of
   the bar that is playing, and loops from there.

- Pressed in the first eighth note of a bar, the clip ends at the bar
  line just passed. What you played after the line moves to the start.
- When other tracks play clips with notes, a new clip takes the length
  of the longest of them, and **K1** shows that length. To record it
  Free instead, turn **K1** below 1 bar: the card shows **Free**, and
  the take grows from the bar that is playing. The clip stays Free when
  you launch it again.
- A clip you launch on Clips or with **SEQ** held takes the length of
  the clip playing, as before.
- Turn **K1** to a number of bars, or use Half or Double Seq, to set the
  length yourself. On an empty clip, turn **K1** below 1 bar for Free
  again.
- A take with nothing recorded leaves the clip Free. One undo removes
  the take and makes the clip Free again.
- A clip grows to 128 bars at most. While the song plays, takes do not
  grow.

**Recall** (**SHIFT** + **SEQ RECORD**): Melodee always keeps the notes you
play, recording or not. Recall puts the last phrase into clips: every
track that played goes into the clip it plays when that one is empty,
else into its next empty clip, and those clips start playing. In a
new project, a jam lands in A1. This is one undo step. In [Settings](settings.md) (**SEQ**),
**Capture bars** sets how many bars Recall takes and **Capture quantize**
how it places the notes.

While the song plays, **SEQ RECORD** also writes the clips you launch
into the song. See [Record into the song](song.md#record-into-the-song).

## The clip editors

**B2** (**ROLL**) and **B3** (**MOTION**) open the clip editors. Press
**SHIFT** + **SEQ** for **Step Edit**, on any page.

The header of Roll, Motion and Step Edit names the clip they edit
(**B4**). While the track plays another clip (a launch waits for the
clip's end), it is amber, and beside it ▶ and the clip you hear:
**B4** **▶A1**. On a track that is off the chip has no ▶ part and is drawn
as an outline. The cards
that belong to one clip name it too: **B4 LENGTH**, **B4 Q**.

A MIDI keyboard playing the track writes notes on Roll and Step Edit as the
pads do: on Roll with **SEQ RECORD** armed, on Step Edit always.

**Roll**

Roll is a piano roll. On a kit, each row is a pad.

![Roll](../images/screens/roll.png)

- Turn the encoder to walk through the notes of a step, low to high, then
  on to the next step. **−** / **+** walk the chord in the step, then move
  the cursor's pitch a semitone.
- The note under the cursor is white and named in the header. The ruler shows
  the cursor's place in the track's colour: bar, beat and step (**3.4.2**).
- To write notes with the pads, stop and press **SEQ RECORD** (its light
  flashes). A pad then writes a note at the cursor, one step long. Press
  **SEQ RECORD** again when you are done. **PLAY** while it flashes starts a
  recording.
- With **SEQ RECORD** off, stopped or playing, a pad only plays its sound and
  moves the cursor to its row. On a note that starts at the cursor, it picks
  that note.
- **PAD BANK** moves the pads up an octave (**SHIFT**: down).
- **K1** length, **K2** velocity, **K3** chance of the note under the cursor.
  **SHIFT** + **K1**: nudge the note early or late.
- Hold a pad on the note under the cursor and turn **K1**–**K3** to lock
  Motion lanes on it. Hold **ERASE** too and turn a knob to clear that
  knob's lock. The note stays.
- **ERASE** pressed alone deletes the note under the cursor. **ERASE** + pad
  deletes every note of that pad's key (one undo).
- Push the encoder for the note sheet: accent, slide, tie and delete as
  cards. A light after a card's word is lit while the note has it. Turn the
  encoder to pick one and push it. **B1** closes it.
- Press **B2** (**ROLL**) again for the note's **TRIG** cards: **K1**
  ratchet, **K2** ramp, **K3** trig condition, as on Step Edit. The key then
  reads **TRIG**. Press it again to go back. The Menu's **HERE** has the same
  switch: **TRIG CARDS** and **NOTE CARDS**. Roll keeps the cards you left it
  on: while those are the **TRIG** cards, **B2** reads **TRIG** on Scenes,
  Clips, Motion, MOD and MACRO too.
- On a kit with 16 Levels on, Roll shows the 16 Levels pad, a row for each
  pitch. The rows are named from the sample's own note when it has one.

**Marked notes**: hold **SHIFT** and turn the encoder to mark notes one by
one. The header shows how many (**4 SEL**). To mark every note of a pad,
hold the pad, then press **SHIFT**: all its notes in the clip are marked,
added to the notes already marked. Hold more pads to mark theirs too. The
same again takes them out. With **SEQ RECORD** armed, a pad pressed on an
empty place writes no note when **SHIFT** follows while it is held. On a chopped pad whose note under
the cursor plays a slice, the first **SHIFT** marks that slice's notes, the
second all the pad's notes, the third none. Let go of **SHIFT**, and the
controls act on all the marked notes:

![Marked notes on Roll](../images/screens/rollmarks.png)

- The encoder moves them a step. **SHIFT** + encoder moves them a row.
- **−** / **+** move them an octave.
- **K1** and **K3** set their length and chance.
- **SHIFT** + **K1** (**NUDGE**) moves them all early or late by the same
  number of ticks, off the grid. The card shows how far the note under the
  cursor sits from its grid line (or the first marked note). When a note
  would leave the clip or land on another note of its row, nothing moves.
- **K2** moves their velocities together: 60, 85 and 100 turned up by 10
  become 70, 95 and 110. The card shows the lowest and the highest
  (**60-100**). It stops when the highest reaches 127 or the lowest 1.
- **SHIFT** + **K2** (**VEL RAMP**) ramps their velocity from the first to
  the last. At 0 they all take the first note's velocity, so **K2** then
  sets them all to one value.
- **ERASE** + encoder pulls them towards the grid, a quarter of the way
  for each click.
- **ERASE** deletes them. **MUTE** mutes them (drawn hollow); press it again
  to play them.
- **NOTE REPEAT** steps their ratchet: 2, 3, 4, 6, 8, off.
- **SHIFT** + **ERASE** copies them. Move the cursor and push the encoder
  to paste them there.
- Tap **SHIFT** to clear the marks.

**SELECT**: to mark notes that are not next to each other, tap **SHIFT**
twice quickly. The header shows **SELECT**, and the marks you had stay.
The encoder and **−** / **+** move the cursor and leave the marked notes
where they are; push the encoder to mark the note under the cursor, or to
unmark it. Tap **SHIFT** once to leave **SELECT**: the marked notes then
take the controls as above.

The printed buttons act on the marked notes, or else on the note under the
cursor. They work on Step Edit too:

- **CHOP** splits each note in two.
- **SHIFT** + **CHOP** makes the notes legato: each one lasts until the
  next.
- **SHIFT** + **LOOP** reverses them (with none marked, the notes in view).
- **SHIFT** + **NOTE REPEAT** writes the track's arp over each chord as
  notes. Not on kit pads.
- **LOOP** plays only the bars in view over and over (on Roll with notes
  marked, their bars), also on a track at another speed. It stops when you
  press **LOOP** again, leave the editor, or select another track or
  clip.

**Follow**: with **Follow** set in [Settings](settings.md) (**SEQ**),
Step Edit and Roll move with the playhead while the clip plays:

- **Off**: the view stays where you left it.
- **Page**: when the playhead leaves the bar in view, the next bar comes into
  view. The caret keeps its place in the bar.
- **Step**: the caret goes to each step as it plays.

While it follows, the encoder does not move the caret. Stop to move it. While
you hold a step or a note, or a sheet is open, the view stays still.

**Note preview**: with **Note preview** on in [Settings](settings.md)
(**SEQ**, on at first), a note you write or move without playing it is heard
once:

- Step Edit in STEPS mode: a step you set with a pad, and a held step after
  you turn the encoder (its new pitch, or on a kit the pad it moved to).
- Roll: the marked notes after you move them up or down (**SHIFT** + encoder,
  **−** / **+** an octave) or paste them (push the encoder).

A move with the encoder is heard when the encoder stops. Pads and MIDI keys
are heard as you play them, with the setting on or off.

**Step Edit**

Press **SHIFT** + **SEQ** to open **Step Edit**, the step editor. It shows the
caret's bar: each step's notes stack by pitch and grow taller with velocity.
Ratchet hits sit side by side. A step can show an accent dot, a tie arc, a
slide sign, a lock square, a condition ring and the playhead tick. The caret's
step is amber. The clip's bars are blocks at the foot. The panel below
shows the pads held, or the step's notes and the next step. The header shows
**STEP** and **BAR**.

![Step Edit](../images/screens/stepedit.png)

The pads have two modes. **SHIFT** + **B1** (**PADS**) switches between them.
The LED on **PADS** is lit in **STEPS** mode. Each track keeps its mode:
Step Edit opens in the mode you left it in on the selected track. Loading a
project starts every track in PLAY mode.

PLAY mode (step entry):

- Play a pad or a chord. It is written at the caret. The caret moves on when
  you release the pads.
- **B2** (**REST**) moves on without writing. **B3** (**BACKSPACE**) goes back
  and removes that step.
- The encoder moves the caret through every bar.
- **K1** length, **K2** velocity (Played uses your velocity), **K3** chance
  of what a pad writes.
- After a pad writes, **K1**-**K3** set that pad's note on its step, its own
  length, velocity and chance: a piano at 100 % and a voice at 50 % can share
  a step. The next pad starts from the values above again. Moving the caret
  with the encoder, **REST** or **BACKSPACE** brings those values back.
- **ERASE** + pad erases all of that pad's events (one undo). **ERASE**
  pressed alone deletes the note at the caret.

STEPS mode:

![STEPS mode](../images/screens/stepeditsteps.png)

- The pads are the 16 steps of the caret's bar for one sound. On a kit or
  Drums track this is the last pad you hit; hold **SAMPLE** and press a pad
  to pick another. On a synth it is the last note. The header shows
  **STEPS** and the sound's name.
- Press a pad to set or clear a step. The pads light the bar's steps.
- **Hold a step** and turn **K1**–**K3** to lock Motion lanes on it (a
  parameter lock). Turn the encoder to change its pitch; on a kit this moves
  the note to the next pad.
- **Clear a lock**: hold the step, then hold **ERASE** and turn the knob of
  the lock. The step's notes and its other locks stay. **SHIFT** + **−**
  brings the lock back.
- **K1** length, **K2** velocity, **K3** chance of the step. On a kit,
  **SHIFT** + **K1** (**LANE**) sets the pad's lane length. See
  [Lanes of their own length](#lanes-of-their-own-length).
- **ERASE** + pad clears the step. **ERASE** pressed alone clears the
  caret's step.

![A step lock](../images/screens/stepslock.png)

In both modes:

- **B1** steps through the card sets: **NOTE**, **LOCK** (the Motion lanes
  locked on the caret's step; **ERASE** + knob clears one), **TRIG**, on a
  kit or keygroup **SOUND** (see **A step's own sound**, below) and,
  on a kit or Drums lane, **EUCLID**.
- **TRIG**: **K1** ratchet (1–8 hits), **K2** ramp, **K3** trig condition
  (Always, n:m, Fill, First, Pre, Nei and their opposites). On a kit,
  **SHIFT** + **K2** sets a pad's pitch ramp.
- **EUCLID**: **K1** hits, **K2** steps, **K3** rotation. **SHIFT** + **K1**
  sets the lane length.
- **SHIFT** + **B2** (**TIE**) ties the caret's notes into the next step.
  Press it again to untie.
- **SHIFT** + **B3** (**INSERT**) puts an empty step at the caret and moves
  the rest later. The last step's notes fall off the end.
- Otherwise **SHIFT** + **K1**–**K3** set the clip length in sixteenths
  (the **STEPS** card, up to 64), Q and time signature.
- **−** / **+** change the octave (on a kit, the bank).
- Encoder push, **SEQ** or **SHIFT** + **SEQ** go back to Scenes,
  Clips, Roll or Motion, whichever was open last on the track.

![SHIFT held on Step Edit](../images/screens/stepeditshift.png)

**A step's own sound**

On a kit or keygroup track, **B1** on Step Edit has a fourth card set,
**SOUND**. It sets what the caret's step plays, or the held step in STEPS
mode. On a kit it acts on the lane's note (the last pad's).

| Card | Values |
| --- | --- |
| **K1** **SOUND** | **PAD** (the pad's own sample), or any sample on a kit or keygroup pad of the project. The step plays it through its own pad: the pad's tune, envelope, filter, Pad FX and sends. |
| **K2** **SLICE** | **PAD** (the whole region), a slice of the sample's chop, or **RND** (a slice at random each hit). |
| **K3** **PLAY** | **PAD** (as the pad plays it), **FWD**, **REV**, or **RND** (forward or reversed at random each hit). |

- **ERASE** + knob sets that card back to **PAD**.
- A step with a sample of its own has a ring round its note. A note's ends
  show **PLAY**: pointed back for **REV**, forward for **FWD**, both for
  **RND**.
- The panel shows where the sound comes from (its track and pad), its name,
  and the whole sample with the step's slice lit.
- **RND** picks the same way each time the clip plays from the top, so a
  print or a render plays as you heard it.

**SAMPLE SELECT** on Step Edit with a step held (or on the **SOUND** cards)
puts the sounds on the pads:

| Control | Action |
| --- | --- |
| Pad | The step plays that pad's sample. It is heard once. |
| **−** / **+** | The track whose pads are shown (kits and keygroups). |
| **PAD BANK** | The bank A–H (**SHIFT**: back). |
| Encoder | The next or previous sound of all the tracks. |
| **B1** (**CLEAR**) | The step plays its own pad again: **SOUND**, **SLICE** and **PLAY** back to **PAD**. |
| **B2** (**SLICES**) | The pads become the slices of the step's sample. Press a pad to set **SLICE**. |
| **SAMPLE SELECT** or encoder push | Back to the steps. |

A step keeps the sample, not the pad: a pad loaded with another sample later
leaves the step as it is.

**Make the clip longer**: when the caret is on the last bar, a **+** and
an arrow show at the right edge. The clip can grow.

1. Turn the encoder past the last step, or press **REST**, or keep writing.
   The caret goes on into a new bar. Its steps are outlines and the header
   shows **NEW BAR**.
2. Write a step there: a pad in PLAY mode, a pad in STEPS mode, or a key
   on a MIDI keyboard. The clip grows to the end of that bar. The step
   and the new length are one undo.

- Leave the new bar empty and the clip stays as it was. Turn on past it
  and the caret goes back to step 1.
- In STEPS mode, the pads past the clip's end light faint, as empty
  steps do. Press one to grow the clip.
- A clip grows to 128 bars at most.

![A new bar on Step Edit](../images/screens/stepeditspare.png)

![The TRIG cards](../images/screens/stepsratchet.png)

![The EUCLID cards](../images/screens/stepseuclid.png)

**Motion**

Motion lists every lane of the clip that holds recorded knob
movements, one row each: the lane's name on the left, its line across
the clip on the right. The header shows how many lanes the clip
holds. A lane whose effect slot has since been emptied is listed too,
by its slot and parameter (**FX 2 PARAM 1**), so its points can be
erased. To record Motion, turn a knob while **SEQ RECORD** is on, on any
page. A move recorded over an older one replaces it: the old points go
while the knob moves, and stay where you leave it alone. On a plug-in or MIDI track, pad pressure records too, one
**PRESSURE** lane for each note (**PRESSURE C4**). A clip with none
shows **No motion**.

The lane in hand has the tall row. **K1**–**K3** are its group of three
lanes (lanes 1–3, 4–6 and so on), each marked in its knob's colour; the
other rows are grey. Seven rows show at a time. With more, the list
follows the lane in hand, and an arrow with a number shows how many
lanes are below.

| Control | What it does |
|---|---|
| **−** / **+** | The lane before or after. Past **K3** the next three lanes come onto the knobs. |
| **K1**–**K3** | Turn: that lane in hand. With **SEQ RECORD** on, the move is recorded into it. A kit pad's lane selects that pad. |
| Pad (kit) | Plays the pad and puts its first lane in hand. Pads with Motion are lit, the pad of the lane in hand white. |
| Encoder | Walks through the points of the lane in hand. The header shows where the point under the cursor is and its value. |
| **ERASE** (stopped) | Erases the point under the cursor. |
| **ERASE** held (playing) | Erases the points of the lane in hand as the playhead passes them, shown in red. Let go to stop. One undo. |
| **ERASE** + **K1**–**K3** | Erases that knob's lane at once. **SHIFT** + **−** brings it back. |

To erase one point:

1. Pick the lane with **−** / **+**, its knob or its pad.
2. Turn the encoder to walk through the lane's points. The point under
   the cursor is white.
3. Press **ERASE**. The point goes, and the cursor moves to the next one.

On a kit, pad mutes are recorded too. With **SEQ RECORD** on, hold **MUTE**
and press a pad: the mute goes into the clip on the pad's **MUTE** lane,
on or off, with no steps between. Each pass of the clip starts with the
mutes as you set them, and **STOP** puts them back. The lane shows on
Motion as **A05 MUTE**; turn its knob to mute or unmute the pad there.

A whole track's mute is recorded the same way, on any kind of track. With
**SEQ RECORD** on, open the mixer, hold **MUTE** and press the track's pad.
The mute goes into the clip that track plays, whichever track is selected,
and shows on that track's Motion as **TRACK MUTE**. One undo takes back the
whole recording, with the mutes on every track. The mixer and the pads show
the mute you hear, and **MUTE** + pad turns that. Frozen tracks and empty
clips take no mutes, and solos are not recorded.

Flex Beat is recorded too. With **SEQ RECORD** on, press a pad on Flex Beat
(**SHIFT** + **PAD FX**): the effect goes on the selected track's **FLEX
BEAT** lane, and **K3** on its **FLEX MIX** lane. Each pass of the clip
starts with Flex Beat on Empty and the mix as you set it, and **STOP** puts
both back. With Loop on, an effect still playing as the clip comes round
gets a point at the start, so it plays on. A One Shot plays to the end of its
bar. Both lanes change the master, so use them on one track at a time: when
two tracks have them, the latest point counts. A pad you press by hand plays
until the lane's next point.

![Motion](../images/screens/motion.png)

You can also draw Motion by hand, as points joined by straight lines,
without **SEQ RECORD**. Hold **SHIFT** and press **B3** (**DRAW**) to turn
draw mode on or off. While it is on, the header shows **DRAW** and where
the cursor is, and the key's light is lit while you hold **SHIFT**.

Points go on the lane in hand. To start a new lane, turn its parameter
first, on any page: with draw mode on, Motion lists it as an empty row,
and **SHIFT** + **B3** puts it in hand. On a clip with no Motion yet,
the first lane offered is the kit's last pad's tune, else the track's
first favourite.

| Control | What it does in draw mode |
|---|---|
| Encoder | Moves the cursor one step of Q at a time. It stops on each point of the lane on the way, and goes as far as the end of the clip: a point there is the value the lane reaches as the clip comes round. |
| **PUSH** | Adds a point at the cursor, at the value the lane has there. The lane goes in a straight line from it to the next point. Before the first point the lane holds the first point's value, after the last point the last one's. |
| **PUSH** on a point | Switches it between a line to the next point and a step that holds (recorded points hold). Points on a **MUTE** or **FLEX BEAT** lane always hold. |
| **K1**–**K3** | With **SEQ RECORD** off: sets the value of the point under the cursor. The card shows the point's value. The fader does the same when it follows that knob. |
| **SHIFT** + encoder | Moves the point under the cursor along the clip. |
| **ERASE** | Erases the point under the cursor. |

Filled dots are points with a line, ringed dots points that hold. Each edit
is one undo step.

![Motion points](../images/screens/motionpoints.png)

**B3** has three pages: **MOTION**, **MOD** and **MACRO**. Press **B3** again
to step through them. The long dot under the key shows which one is open.
**B1** and **B2** stay **SCENES** (**CLIPS** with Scenes Off) and **ROLL**
(or **TRIG**) on all three.

- **MOD**: eight modulators. Each is an LFO (synced or free) or an
  envelope follower of a track or bus. It moves up to four parameters
  anywhere in the project.
- **MACRO**: eight macros. Each turns up to eight parameters at
  once, each between its own low and high value.
- **SHIFT** + **B3** (**ADD**) assigns the last knob you turned to the
  modulator or macro in view.
- **−** / **+** select the modulator or macro. Turn the encoder to pick a
  target. Push the encoder or press **ERASE** to remove it.

| Page | **K1** | **K2** | **K3** |
| --- | --- | --- | --- |
| **MOD** | Modulator 1–8 | Rate (a follower: rise) | The target's depth |
| **MOD**, **SHIFT** | Off, LFO or Follow | LFO shape, or the follower's source | Free or Sync (a follower: fall) |
| **MACRO** | Macro 1–8 | Its value | The target's high end |
| **MACRO**, **SHIFT** | | | The target's low end |

![An LFO modulator](../images/screens/modlfo.png)

## Lanes of their own length

On a kit, each pad's lane can loop at a length of its own, shorter than the
clip. A hi-hat lane of 6 steps in a 16-step clip goes round on its
own against the other pads.

![A lane of 6 steps](../images/screens/stepslane.png)

1. Press **SHIFT** + **SEQ** to open Step Edit.
2. Press **SHIFT** + **B1** (**PADS**) for STEPS mode.
3. Hold **SAMPLE** and press the pad whose lane you want to set.
4. Hold **SHIFT** and turn **K1** (**LANE**) to set the lane's length in
   steps. **All** is the clip's length.

The header shows the lane's length (**LANE 6**). The steps past its end are
dark, and the playhead goes round with the lane.

| Control | Action |
| --- | --- |
| **SHIFT** + **K1** in STEPS mode | Set the lane's length: 1 step to **All**. |
| **SHIFT** + **K1** on the **EUCLID** cards | The same. |

- The lane starts with the clip, then loops on its own. Trig conditions
  count the lane's own passes.
- **SEQ RECORD** and Note Repeat write the lane's notes where the lane plays
  them.
- Time Correct and the clip's feel keep the lane's notes inside the
  lane.
- Notes past the lane's end are kept but not played.

## Clips of odd lengths

Each track's clip loops at its own length. A clip of 7 16ths on one
track against 16 on another goes round against it: a polymeter across
tracks.

1. On Clips, select the track.
2. Hold **SHIFT** and turn **K1** to set the length in 16ths, 1 to 64. The
   card shows **7/16**.

- The clip starts on the bar it is launched on, then loops on its own.
- For whole bars, turn **K1** without **SHIFT**.

## Time Correct

Press **SHIFT** + **Pad 14**. Time Correct changes how the clip plays
without moving the notes, until you apply it.

![Time Correct](../images/screens/timecorrect.png)

- **K1** strength, **K2** grid (**Q**, on **K2** as on Clips), **K3**
  the clip's swing, the same swing as **K3** on Clips. Strength moves
  the notes toward the grid; the swing plays at any strength.
- **SHIFT** + **K1** humanize, **SHIFT** + **K2** velocity humanize,
  **SHIFT** + **K3** groove amount.
- **ERASE** + a knob sets that value back to its default.
- The pads play the track's sounds, so you hear the timing as you turn.
- **−** / **+** go to the previous or next clip of the track.
- **B3** (**QUANTIZE**) turns it off and on, to compare.
- **SHIFT** + **B2** (**ALL**) applies the same settings to the track's
  other clips.
- **B1** (**APPLY**) moves the notes to where Time Correct plays them, with
  the velocities you hear, and sets Time Correct back to off. The clip
  sounds the same, and Roll and Step Edit show the notes on the grid. Undo
  takes it back. **APPLY** shows while Time Correct changes the clip.
- Press **SHIFT** + **Pad 14** again to close it.

### Take the groove from another clip

![Time Correct with B2 held](../images/screens/timecorrectgroove.png)

1. Hold **B2** (**GROOVE**). The pads and the screen show the track's
   clips: the groove's clip lit, the clip you are correcting
   white, clips with notes dim.
2. Press a pad. Its clip's timing and accents play on your notes at
   once. Press the same pad again for no groove.
3. Press **PAD BANK** for the next bank of clips, **−** / **+** for
   another track's clips.
4. Let go of **B2**. The pads play the track's sounds again, and the
   screen shows **GROOVE** with the clip's name.

A clip written on the grid (step entry, or recorded with Rec Quantize
on) gives a groove of accents only: its notes have no timing to take.

## Half and double

| Control | Action |
| --- | --- |
| **SHIFT** + **Pad 2** (Half Seq) | Halve the clip's length. What lies in the second half is removed. |
| **SHIFT** + **Pad 3** (Double Seq) | Double the clip's length. The new half is a copy of the first, or empty: **Double Seq** in [Settings](settings.md) (**SEQ**). |
| **SHIFT** + **Pad 6** (Half Speed) | Each note twice as far from the start and twice as long. The length stays: notes moved past the end are removed. |
| **SHIFT** + **Pad 7** (Double Speed) | Each note half as far from the start and half as long. The length stays. |

Motion and kept Pad FX punches go with the notes. Each is one undo step.

## Scenes and follow actions

A scene keeps a clip, or off, for each track (see
[Scenes](#scenes)). Clips shows the scene in hand in its header.

- On Clips, push the encoder to launch the scene in hand again: every
  track goes back to the clip it keeps, at the scene's tempo.
- **SHIFT** + **B1** (**SCENE**): **K1** sets the tempo of the scene
  in hand (below 30 is None), **K2** its colour. Push the encoder to name
  the scene. Press **ERASE** to clear the scene (one undo). The header
  shows **SEQ** and the scene's number, and its name.

![SCENE](../images/screens/patternsscene.png)

**SHIFT** + **B2** (**FOLLOW**) sets the **follow action** of the selected
clip: what the clip does after it has played for a while.

![FOLLOW](../images/screens/patternsfollow.png)

- **K1** (**FOLLOW**): Next, Previous, Any, Again, Stop or Return.
  **Return** goes back to the clip the track played before this one,
  wherever it is: set it on a fill, launch the fill, and the track goes back
  by itself. A fill launched from another clip set to Return goes back to
  the clip before both. If the track was off or stopped before, it goes
  silent again. With nothing played before, the clip plays on.
  Next, Previous and Any go through the track's clips with notes. An empty
  clip counts too when it has a follow action of its own: the track is
  silent for as long as **AFTER** says. With **Scenes** on, Next and
  Previous also stop at an empty clip that a scene keeps beside other
  tracks' clips with notes. Without a follow action of its own, the track
  stays silent there until you launch a scene or a clip.
- **K2** (**AFTER**): after 1–64 bars, or 1–64 plays.
- **K3** (**CHANCE**): the chance of the first action. **SHIFT** + **K1**
  (**OR**) sets the second action.
- Push the encoder to put the follow action on the clip each other track
  is on.

### Scenes page

With **Scenes** on, **SEQ** opens **Scenes**. On Clips, press **B1**.

- The pads are the bank's 16 scenes, laid out as the pads. Press a pad
  to launch its scene (see [When a launch starts](#when-a-launch-starts)). **PAD BANK** steps the bank.
- A cell is tinted when the scene keeps clips, and plain when it keeps
  nothing (it is new). A dash marks a scene that keeps only silence: every
  track off or on an empty clip.
- **ERASE** + pad clears the scene: it keeps nothing again and loses its
  name, tempo and colour. Undo brings it back.
- **SHIFT** + **ERASE**, then two pads: copy the first scene onto the
  second. The copy gets the name, tempo, colour and mutes. Each clip the
  scene keeps is copied into the track's next free clip (empty, kept
  by no other scene and not in the song), so the two scenes can be
  edited apart. A track with no free clip keeps the same clip in both:
  the notice says how many (**2 CLIPS SHARED**). One undo. Press **ERASE** to
  stop.
- The scene launched last is the scene in hand. The encoder sets its tempo
  (below 30 is None). **SHIFT** + encoder sets its colour: its cell and its pad
  light in it. Push the encoder to name it. **ERASE** clears it.
- **Into the song**: hold the encoder to open the Menu and push **INSERT INTO
  SONG**. Song opens with the scene in hand, to place with a push (see
  [Insert a scene](song.md#insert-a-scene)).
- **Scene colour**: hold the encoder to open the Menu and push **COLOUR**
  (on Clips: **SCENE COLOUR**). The pads light in the 16 colours.
  Press a pad, or turn the encoder, to pick a colour for the scene in
  hand. **B3** (**DONE**) or a push keeps it (one undo). **B1** (**BACK**)
  keeps the colour it had. **B2** (**NONE**) takes its colour away.
- **K1**–**K3** set the selected clip's follow action, as on **FOLLOW**.
  **SHIFT** + **K1** sets the second action. **SHIFT** + **B3** (**ALL**)
  puts the follow action on the clip each other track is on. In Basic
  there are no follow actions: **K1**–**K3** set the length, grid and swing
  of the selected track's clip, as on Clips.
- **−** / **+** select the track. The marks on the right are the tracks:
  bright on the clip the scene in hand keeps, dim on another clip,
  red when muted, a square when off, a red ring when stopped by a follow
  action.
- **SHIFT** + **B2** (**CAPTURE**), then a pad: that scene keeps the
  clips playing now (a stopped track is kept off), as one undo. No notes
  are copied. **B1** (**CANCEL**) stops before a pad.

## Tempo

Tap **TAP TEMPO** to set the tempo by tapping. With **BPM per clip** on,
the taps set the BPM of the clip that plays, and the screen shows which:
**A2 · 128.5 BPM**. Hold **TAP TEMPO** and turn
the encoder to set it by a whole BPM, as on the stock app: the **Tempo** page
shows while you hold, and goes back when you let go.

Hold **TAP TEMPO** for half a second without turning to open the Tempo page
and keep it open. Hold **TAP TEMPO** again there to close it.

![Tempo](../images/screens/tempo.png)

- **K1** tempo, **K2** swing for every track, **K3** click level. It adds
  to each clip's own swing (Clips **K3**).
- The header shows the project's key (root and scale). Set it on
  [Keys](instrument-and-midi-tracks.md#keys) (**K1**, **K2**) or with
  [16 Levels](kits-and-sampling.md#16-levels) of type Scale (**K2**, **K3**).
- **B1** halves, **B3** doubles the tempo. **B2** (**CLICK**) sets the
  metronome Off, On or Rec. Its sound is in Settings > **SEQ** > **Metronome**.
- The encoder changes the tempo by 0.1 BPM, **−** / **+** by 1 BPM.
- Push the encoder to switch between one tempo for the project and a tempo
  for each clip.
- With a tempo for each clip, each clip can also have its own time
  signature: **SHIFT** + **K2** on Clips sets it for the selected clip
  on every track (the card reads **A3 TIME SIG**). The clip
  launched last sets the metronome's beats and bars. A clip you never set
  plays in the project's time signature, and the Song counts its bars in the
  project's.

![SHIFT on Clips: A2 STEPS and A2's own TIME SIG](../images/screens/patternssteps.png)

Each tempo change is one undo step: a turn of **K1** or the encoder, or a
press of **B1**, **B3**, **−** / **+** or **TAP TEMPO**.

---

Previous: [Audio tracks](audio-tracks.md) · [Contents](../GUIDE.md) · Next: [Song](song.md)
