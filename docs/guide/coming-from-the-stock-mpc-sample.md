# Coming from the stock MPC Sample

Previous: [Overview](overview.md) · [Contents](../GUIDE.md) · Next: [Basics](basics.md)

Melodee keeps the MPC Sample's printed controls. If you know the stock app,
most of what you do still works. This chapter lists what is the same, what
is different, and how to change your habits.

Melodee starts on **Full**, which shows every page. **Basic** shows the
stock app's pages plus tracks, plug-ins, the mixer and Song (see
[Basic and Full](settings.md#basic-and-full)).

## What stays the same

- The printed button names keep their meaning: **CHOP** chops, **SAMPLE
  RECORD** records a sample, **SAMPLE SELECT** opens the browser, **NOTE
  REPEAT** repeats, **16 LEVELS** spreads a pad over all 16 pads, **MUTE**
  mutes, **LOOP** loops the current pad.
- The printed **SHIFT** jobs work as on the stock app: **SHIFT** + **SAMPLE**
  opens Input Config, **SHIFT** + **SEQ** opens Step Edit, **SHIFT** +
  **ERASE** copies, **SHIFT** + **PAD FX** opens Flex Beat, **SHIFT** +
  **CHOP** sets Note On, **SHIFT** + **LOOP** reverses the pad, **SHIFT** +
  **16 LEVELS** sets the type, **SHIFT** + **TAP TEMPO** sets the metronome,
  **SHIFT** + **PLAY** continues, **SHIFT** + **−** / **+** undo and redo.
- The **SHIFT** + pad jobs printed under the pads work as on the stock app.
  The one change is **Pad 8**: it opens Settings, and MIDI Config is one of
  its pages.
- A kit has 128 pads in 8 banks (A–H). Press **PAD BANK** for the next bank
  and **SHIFT** + **PAD BANK** for the previous one.
- A kit's pad pages are the stock Sample mode pages: Trim, Tune, Amp Env,
  Play, Mix, Filter and Filt Env. The knobs do the same jobs. On Stage they
  are grouped by what they do: Trim, Tune and Amp Env on **B1**; Play on
  **B2**; Mix, Filter and Filt Env on **B3**.
- MPC kits keep their pad colours.
- Hold **SAMPLE** and press a pad to select that pad without playing it.
- **SEQ RECORD** and **PLAY** record a clip. **ERASE** + pad erases a pad
  or its notes, as on the stock app. **ERASE** + **SEQ RECORD** erases the
  selected pad's notes at once; the stock app asks first. **SHIFT** + **−**
  brings them back.
- **SHIFT** + **Pad 12** opens Song. **SHIFT** + **Pad 16** opens Project.
- Press **STOP** twice to stop all notes: the second press, while stopped,
  sends all notes off.
- Hold **TAP TEMPO** and turn the encoder to set the tempo. Held without a
  turn, it opens the Tempo page.
- Push the encoder to move to the next knob card. Melodee adds one thing to
  the encoder: hold it to open the Menu (see [The Menu](basics.md#the-menu)).
- The project saves in the background. **SHIFT** + **Pad 16**, **B1**
  (**SAVE AS**) saves it under a new name.
- Knob FX, Pad FX, Flex Beat and the master compressor work as on the stock
  app, with the stock effects in the stock order.
- The level meters light at the stock app's levels.

## What is different

| On the stock app | In Melodee |
| --- | --- |
| A project is one kit. | A project has 16 tracks. Each track can be a kit, a keygroup, a plug-in instrument, a MIDI track or an audio track. A new project has none: it opens on track 1 with the track types. To start with the MPC's factory kit on track 1, press **B3** (**NEW**) on the Project page, then **B2** (**KIT**). |
| **PAD BANK** held + Pads 1–8 jumps to bank A–H. | **PAD BANK** held + pad selects track 1–16. To jump banks, hold **PAD BANK** and turn the encoder or press **−** / **+**. |
| **SAMPLE** opens Sample mode. | **SAMPLE** opens **Stage**, the selected track's sound pages, from any page. On a kit, Stage has the Sample mode pages. On Stage, **SAMPLE** goes back to **B1**'s first page. Hold **SAMPLE** to see the track's pads: **Pads** on a kit, **Keys** on an instrument. |
| In Sequence mode the pads select sequences. | With Settings > **SEQ** > **Scenes** on (it is off by default: clips only), the same with scenes, Melodee's word for sequences: **SEQ** opens **Scenes**, and the pads launch a scene on every track. **B2** and **B3** open **Roll** and **Motion**. Hold **SEQ** on any page for the selected track's clips; **SHIFT** + pad then launches a scene. |
| A sequence plays every pad of the kit. | A scene keeps one clip for each track. Each track has its own 128 clips, in banks A–H. To put one track on a different clip in the scene, press **B1** again for **Clips**, or hold **SEQ** and press a pad. |
| Song mode is a list of sequences. | **Song** is a timeline with a lane per track. You place clips on it, add markers and tempo changes. A stock project's song opens as clips, one marker a step. |
| Projects are on the internal drive. | Melodee's projects are on the card in `Melodee/Projects`. On the project list, **B2** (**INTERNAL**) shows the internal drive. Stock projects open as copies (see [MPC Sample projects](projects-and-files.md#mpc-sample-projects)). |
| **SHIFT** + **KNOB FX** (FX Select) picks pad effects. | **SHIFT** + **KNOB FX** opens the effect chains: Track, Bus, Master and, on a kit, Pad. |
| **SHIFT** + **SEQ RECORD** brings the last loop into the sequence. | **SHIFT** + **SEQ RECORD** (Recall) puts the last phrase you played on every track into each track's next empty clip. |
| **SAMPLE RECORD** records a sample. | On a kit, the same. On a keygroup, plug-in or MIDI track it records what you play or sing as notes (see [Record an instrument or a voice as notes](instrument-and-midi-tracks.md#record-an-instrument-or-a-voice-as-notes)). On an audio track it opens the track's **INPUT**. |
| No looper. | Press **LOOP** and **16 LEVELS** together to open the **Looper** (in Full). |
| No mixer. | Press **PAD FX** and **KNOB FX** together to open the [mixer](mixer-and-effects.md#the-mixer): every track, submix, bus, the input and the master, with sends, effects, EQ and a compressor. |
| Power off with **POWER**. | A short press of **POWER** opens the Exit screen: stay, power off, or go back to the stock app. |

![Stage on a kit: AMP ENV, as in Sample mode](../images/screens/stagekitampenv.png)

## Change your habits

These are the actions stock users look for first.

1. **Pick a track before you play.** The pads play the selected track. Hold
   **PAD BANK** and press a pad to choose one. The header shows the selected
   track on the right.
2. **Make a kit and use it as before.** In a new project, track 1 shows the
   track types: push the encoder on **Drum**, then on a source. **SAMPLE
   SELECT**, **SAMPLE**, **CHOP**, **SAMPLE RECORD** and **16 LEVELS** work on
   the kit as on the stock app.
3. **Tap SEQ for scenes, hold it for clips.** Scenes are off by
   default: set Settings > **SEQ** > **Scenes** to **On** first (off,
   **SEQ** opens Clips). A tap of **SEQ** opens
   **Scenes** (or Clips, Roll or Motion, if one of them was open last on
   the track). Holding **SEQ** turns the pads into the selected track's
   clips, from any page; **SHIFT** + pad launches a scene on every
   track. A change comes when the clip or scene playing ends, as on the
   stock app, or at once when stopped. To change at the next bar, set
   Settings > **SEQ** > **Launch** to **Next bar**.

   ![SEQ held: the sheet](../images/screens/seqsheet.png)

4. **Use SHIFT + encoder push to go back.** Melodee's pages open from each
   other. **SHIFT** + push goes back one page. **B1** is BACK or CANCEL on
   every sheet. A page you opened with a **SHIFT** + pad job closes when you
   press that job again.
5. **Open your stock projects.** On the Project page, press **B2** (**OPEN**).
   Press **B2** (**INTERNAL**) for the projects on the internal drive, or
   open the **MPC Sample** folder for stock projects on the card.

---

Previous: [Overview](overview.md) · [Contents](../GUIDE.md) · Next: [Basics](basics.md)
