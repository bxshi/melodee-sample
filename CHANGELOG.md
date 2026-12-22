# Changelog

Changes in Melodee for the Akai MPC Sample. Install and update steps, and the notes of earlier versions, are on the [releases page](https://github.com/keremimo/melodee-sample/releases).

## 1.1.0 (2026-12-22)

### New

- **Plug-in effects hear a sidechain.** A plug-in effect with a sidechain input has one more page after its own, **SIDECHAIN**, with **KEY** on **K1**: **Off**, a track 1-16 or a bus A-D. What keys it plays into that input, as a keyed Compressor hears its key, so a dynamic EQ on track 3 can follow the kick on track 1. This works with CLAP plug-ins (their second audio input) and VST2 effects with four inputs (inputs 3 and 4), 32-bit ones too. VST3 and LV2 plug-ins do not get it yet.

### Fixed

- **A loop held in a plug-in effect plays on.** With nothing played into it, an effect such as MoodRing was put to sleep in the first gap of its loop longer than half a second, and the loop stayed silent. An effect that does not report how long it rings now stays awake for 2 minutes after its last sound, and one that reports a longer tail than 10 seconds, such as Driftz or Springz, keeps all of it.
- **STOP ends the tails of plug-in effects.** Press **STOP** while stopped, and loops, echoes and reverbs in plug-in effects fade out at once and are cleared. **MIDI panic** does the same. Schwung effects fall silent, but cannot be cleared.

## 1.0.4 (2026-12-20)

### New

- **FREE beside other tracks.** On an empty clip, turn **K1** below 1 bar to record it Free, also while other tracks play clips with notes. The take grows from the bar that is playing. A new clip still starts at the length of the longest one playing (#204).

### Changed

- **Roll shows a kit's pads in their own colours.** Pads without a sample are dark, as on Stage. A note on the cursor's step is bright, and the note in focus is white (#215).

### Fixed

- **NEXT and PREV stay with the scene.** With Scenes on, they now stop at an empty clip that a scene keeps beside other tracks' clips with notes. Before, the track passed over it and played a clip of another scene, or its own clip again. It is now silent there until you launch a scene or a clip. The scene in hand follows the tracks that play (#212).
- **Tap Tempo shows whose BPM it changes.** With **BPM per clip** on, tapping now shows the clip and its BPM, for example **A2 · 128.5 BPM** (#214).
- **An iPhone's pairing is kept on the card**, in `Melodee/iPhone`. Before, it was on the MPC's internal storage, in `/data/melodee-iphone`. Tap **Trust** on the phone once more after this update.

## 1.0.3 (2026-12-19)

### Fixed

- **A renamed, moved or copied project leaves other folders alone.** A project's loops, prints, audio takes and samples are in folders beside it, for example `Night Loops`. When only such a folder was left, without its project, a rename to **Night** deleted what was in it. A rename now says **A folder has that name**. A move, a copy or a new save takes the next free number.
- **A project in use is not deleted.** Deleting a project deletes its folders of samples and takes too. When the open project plays a sample from one of them, Melodee now says **In use**. The question names what goes.
- **Audio takes recorded onto the song stay in the song.** Any change between **STOP** and the end of writing the file could leave an empty clip without a notice. The take now goes into its clip whatever is done meanwhile, and undo and redo keep it. When there is no clip left for it, Melodee says **Take not kept**.
- **Pad FX recorded into the song move with the bars.** Bars placed or erased on all tracks moved the clips, the markers and the tempo, but not the Pad FX. Pad FX in erased bars are erased with them, and one that lies across the cut is cut there.
- **Erased song bars leave one marker and one tempo point on a bar.** Two could end up on the bar of the cut. The one that comes after the erased bars stays.
- **A clip that SEQ RECORD writes into the song is written to its end.** Bars placed or erased meanwhile stopped it without a notice. Melodee now says **Take running**, and the song stays as it is.
- **INSERT keeps Motion at the clip's end in order.** Points that moved past the end were all put on the clip's last moment. They now go, as notes do, and a line ends at the value it has there.
- **FLATTEN keeps its result.** It could say **A15 changed** and drop a finished render of a pad that nobody had changed.

## 1.0.2 (2026-12-19)

### Fixed

- **A kit or bank file finds samples that moved.** When a kit or a bank file loads and a sample is not where it was, for example because the project it came from was renamed, Melodee looks for a file of that name on the card, as it does when a project opens. Before, the pad said **cannot open**.

## 1.0.1 (2026-12-18)

### Fixed

- **Schwung modules use only the card.** Modules have `/data/UserData` written into their code, which is the MPC's internal storage. Melodee now rewrites those paths in the module's copy in RAM, so everything a module reads and writes is in `Melodee/Schwung` on the card. Anything that still names `/data/UserData` is refused. Nothing of `/data` is covered, linked or used for modules any more.
- Modules no longer stay unloaded with **Schwung's folder is not set up**.

## 1.0.0 (2026-12-17)

### Added

- **Get more plug-ins.** Melodee installs plug-ins from Ellic Studio's signed list: the Melodee synths, MPC Plaits, Neural Amp Modeler and GreasyCratez's effects with their panels.
  - On the MPC: **Get more**, at the end of the plug-in picker's main list. **B3** installs, updates and loads, **B2** removes.
  - In the browser: the **Get more** tab of **http://melodee.local**. It holds Schwung's modules too.
  - It needs a card and the internet, through your computer, a USB Ethernet adapter or an iPhone. Files you added to a plug-in's folder stay when it is updated.
  - A plug-in that a track uses opens again after its update, with its settings. The track is silent for a moment.
- **Schwung modules.** Synths, audio effects and MIDI effects made for [Schwung](https://github.com/charlesvestal/schwung) on Ableton Move play in Melodee.
  - Install, update and remove them on the web page's new **Get more** tab, under **Schwung**. Share your computer's internet with the MPC first: the page shows how on macOS, Windows and Linux. **Install from a file** takes a module's archive without the internet.
  - Or on the MPC itself: **Get more**, at the end of the plug-in picker's **Schwung** folder, lists the modules for the slot you opened the picker for. **B3** installs one while the song plays, its row showing how far it is, then loads it into that slot. **B2** removes one, once you confirm. Without the internet it lists the catalog it last read and says how to share your computer's internet.
  - They are in the plug-in picker's **Schwung** folder: synths as instruments, audio effects in effect chains, MIDI effects in the MIDI FX list.
  - Their own pages and **My Presets** work with the MPC's controls. The project keeps each module's settings.
  - Modules and everything they save are in `Melodee/Schwung` on the card.
  - Tools and overtake modules are Move only, and the page says which few others cannot run on the MPC, and why: Structor, StreamRTSP and AirPlay. Radio Garden runs, with the computer's internet.
  - Webstream searches and plays: installing it installs a Python of its own with it, into its folder on the card (about 26 MB more to download, 41 MB on the card). A Webstream installed before says so on its row: **Install again**.
  - A module's keys and tokens are typed in its settings on that page (**Details**, **Settings**) and kept on the card; one saved is used from the next time the module is loaded. Webstream's Crate Dig needs a free Discogs token, and its Freesound source a free Freesound key.
  - A module that listens to the input hears the source chosen on Record (Mic, Rear or USB) at its gain, at 44.1 kHz only. With Resample or a track as the source it hears silence.
  - A slot whose module is no longer on the card says **NOT INSTALLED**; **WON'T OPEN** is for a module that is there but does not open. Install it again and load the project again.
  - The plug-in picker opens where you last left it for instruments, effects and MIDI FX, each with its own folder. After a restart it starts at the top.
  - A module that starts a program of its own, such as Radio Garden, no longer makes the sound drop out.
  - A Mac can be left without an address on the cable when it stops sharing its internet. When nothing on the cable answers the MPC after sharing stops, Melodee turns the MPC's USB network off for five seconds and on again, once, as unplugging the cable would, within about half a minute and with nothing to press. If melodee.local still does not open, unplug the USB-C cable and plug it back in.
- **Record to notes.** **SAMPLE RECORD** on a plug-in, keygroup or MIDI track records what you play or sing and writes it as notes into a clip of that track.
  - **SHIFT** + **B1** (**NOTES**) sets what plays (**Voice**, **Guitar**, **Bass**, **Piano** or **Other**), **Mono** or **Poly**, and what happens to bends.
  - After a take, **SENSITIVITY**, **PLAY** and **BENDS** change the clip it made.
  - **BENDS**: **Off**, **Steps** (each semitone a bend holds is its own note) or **Bend** (one note, with the bend in the clip's pitch bend lane).
  - **SHIFT** + **SAMPLE RECORD** (Audio Recall) does the same with the last phrase you played.
  - Chords in **Poly** are a draft: expect to correct some notes on Roll.
  - With **Guitar** and **Piano**, a network trained on that instrument finds the notes, on the MPC itself. It gets more chord notes right and takes about as long as the take. You can go on working meanwhile, and push the encoder to stop it.
  - **LIVE**: **SHIFT** + **B3** on Record plays the track from a guitar or a bass as you play it, one note at a time. **SEQ RECORD** keeps the notes. It works with **SOUND** on **Guitar** or **Bass**.
- **USB Ethernet.** A USB Ethernet adapter in a powered hub puts the MPC online, with **USB HOST** On.
  - Plug-ins and modules download without a computer.
  - Any device on the network can open **http://melodee.local** with the PIN the MPC shows: **Settings** > **SYSTEM** > **NETWORK**. **B3** (**NEW PIN**) signs every browser out.
- **An iPhone's internet.** An iPhone in a powered hub puts the MPC online through its Personal Hotspot, with **USB HOST** On. Tap **Trust** on the phone the first time. It uses the phone's mobile data.
- **Two more loops for kit pads.** **LOOP** now goes through On, Ping-pong, Quantum and Off.
  - **Ping-pong** plays to the end, back to the loop point and up again (issue 167).
  - **Quantum** holds the tail of the sound at its level, so a bass note, a chord or a cymbal sustains for as long as the pad plays. **END** sets where it is held.
- **Light pad response.** **Pad response** in Settings' **PADS** has a fifth choice, **Light**, before **Soft**: gentle taps play louder and the faintest is still heard.

### Changed

- **Save Sample keeps the pad's settings.** **SHIFT** + **SAMPLE SELECT** on a kit asks for a name and saves the pad as a new sample, with its tune, warp, envelopes, filter and effects in the file, for use in any project (issue 203). The pad does not change. Before, it saved the sample without its settings under its own name.
- **A project opens in SEQ or SAMPLE**, whichever it was saved in (issue 201). A project saved before this opens in SAMPLE.
- **Roll shows where the cursor is** on its ruler at every zoom, as bar, beat and step (issue 198).
- **Type names without T9.** Pad 8 (**T9**) on the Name sheet switches T9 off. Tap a key again to go through its letters, as on a phone; letters typed this way are never changed to a word.
- **The PRINT sheet on a plug-in or keygroup track is on Record's B3.** Before, **SAMPLE RECORD** opened it at once.
- **File sharing is off until you turn it on**, in **SETTINGS** > **SYSTEM** > **FILE SHARING** (firmware 1.3.0.12). While it is on, anyone on the connected computer can change every file on the card. It is off after this update too, even if you used it before.

### Fixed

- The web page refuses a change sent by another website open in the computer's browser, by the page it names (`Origin`). It already needed a header that only Melodee's page sends.
- **USB HOST** on firmware 1.3: the MPC no longer restarts by itself while USB HOST is On (issue 170).
- A save the card refuses (card full, locked or taken out) no longer loses your changes. The project stays open and **UNSAVED**, a notice says why (**Unsaved · card full**), and the background save tries again. **NEW**, **LOAD**, **REVERT** and the Exit screen wait until the project is saved, or until a **SAVE** still on its way has ended, even with Autosave off; if the card refuses, they ask, so you can leave without saving or stay. A project with no changes stays saved as it was.
- **POWER OFF** and **MPC APP** on the Exit screen work over an empty track's track types and its plug-in list. Before, only **STAY** answered there.
- A track that is the input's source, with **MONITOR** on, can be muted. Before, it kept playing through the input with **Mute** on **Audio**, and with another track soloed. A take still records it while it is muted (issue 199).
- **FOLLOW** set to Next, Previous or Any no longer skips an empty clip that has a follow action of its own: the clip stays silent for as long as its **AFTER** says. Putting the follow action on all tracks includes the empty clips that the scene keeps (issue 190).
- The pad of the scene that plays blinks when you launch it again, until it restarts (issue 195).
- Roll's header shows how many notes are selected, and **SELECT**, **COPY** and **LOOP** (issue 198).
- Roll's rows have a line between them, and the groups of four pads on a kit can be told apart, in every palette (issue 198).

## 0.18.1 (2026-12-17)

### Fixed

- A zip with a companion screen installs in the right place, from the web page or copied into `Melodee/Plugins`. Before, MoodRing Panel's zips left a folder in **Plugins** that did not open as a plug-in.

## 0.18.0 (2026-12-15)

### Added

- **MOVE CLIP in Song.** Hold the encoder on a clip for the Menu, then choose **MOVE CLIP**. The encoder picks the bar and **B3** (**PLACE**) puts the clip there, on free bars of its own track (issue 121).
- **STARRED and RECENT in the project list.** **SHIFT** + **B3** (**STAR**) stars a project, and **RECENT** has the last 16 you opened or saved. They lead `Melodee/Projects` and the card's top folder. **ERASE** in them takes a project off the list and keeps its file (issue 182).
- **Pad colours: Normal or Vivid.** In Settings, under **PADS**. **Vivid** takes the white out of the pads' colours, so they are stronger and easier to tell apart. Grey, and the colours an MPC kit brings, stay as they are (issue 145).
- **6 dB marks in the mixer.** Every meter has a mark each 6 dB, and a track's and a submix's fader has one at 0 dB (issue 112).

### Changed

- **SAVE AS asks when a project already has the name.** **B3** (**REPLACE**) saves over it, **B2** (**KEEP BOTH**) puts a number after the name as before, and **B1** (**CANCEL**) goes back to the name (issue 183).
- **LOAD KIT opens on an empty kit too.** It opens on **WHOLE KIT**: push again to load all banks, or pick the banks you want. An MPC kit with one filled bank still loads at once (issue 181).
- **A project opens on the track it was saved on.** Before, it always opened on track 1 (issue 187).

### Fixed

- **The scene's highlight follows a follow action when another track is empty.** Before, it stayed on the scene before (issue 186).

## 0.17.1 (2026-12-14)

### Added

- **MIDI FX on kits.** A kit's Stage has a **MIDI FX** page, the last one on **B2**. Its chain is the whole kit's, with **STRUM**, **ECHO**, **RANDOM** and MIDI FX plug-ins.
  - Pads A01 to F12 go through the chain, and a plug-in can play them with notes 36 to 127. Pads F13 to H16 play past it.
  - **STRUM**, **ECHO** and **RANDOM** keep a hit's pitch, filter, slice and step sound. On a kit **ECHO** has no **PITCH**, **RANDOM** has no **OCTAVE** and **RANGE**, and there is no **SCALE**.
  - A song's stems also have the pads that only a plug-in plays. They can take longer to write.
  - Melodee 0.17.0 and earlier opens such a project without the kit's MIDI FX, and saving it there removes them.
- **An example MIDI FX for kits.** Plug-in makers: [MIDI FX](https://github.com/keremimo/sample-plugin-sdk/blob/main/docs/midi-fx.md) in the Sample Plugin SDK has a third example, Drum Euclid, a drum sequencer with three lanes.

### Changed

- **A track that becomes a kit loses its MIDI FX.** Before, they stayed in the project and did nothing.

### Fixed

- **Renaming the open project to a name another project has no longer overwrites that project.** The rename was refused, but the next save, also an automatic one, went into the other project's file. Now the open project keeps its name and its file. A save right after a rename or a move, and two projects saved under one name in quick succession, also keep to their own files.
- **A frozen track keeps its prints when the project's samples move.** A save copies the samples into the project's folder, and the next load then made every print again. A deep-frozen track with a missing plug-in went silent. This works for prints made from now on.
- **A print made right after a project opens waits for its samples.** Before, it could be made without those still loading.
- **A renamed project keeps its own loops and samples.** A rename while the Looper's loops were still being written left some of them under the old name. And a renamed or duplicated project not saved since could open with the samples of another project that has the old name.
- **A deep-frozen track plays a MIDI FX plug-in's own notes in clips without notes too.** Before, those clips were silent. A project from 0.17.0 gets the missing prints after you open it.
- **Changing any clip of a deep-frozen track asks Unfreeze track N? first.** Before, notes you added to a clip without a print stayed silent until you froze the track again, and nothing said so.
- **A track copied onto a deep-frozen one plays all its clips.** Before, the clips the frozen track had no print of stayed silent. Undo brings back the track and its prints. A track that cannot be frozen, such as a MIDI track, plays live there.
- **PLAY with SEQ RECORD armed asks Unfreeze track N? on a frozen track.** Before, when you armed **SEQ RECORD** on another track first, it looked like it recorded but kept no notes. Now the clips play, and nothing is recorded until you unfreeze the track.
- **A sequencer plug-in can keep its beat 1 in a Song loop.** Plug-ins now get the loop's start and end (CLAP, VST2 and VST3). Before, they numbered the step on the loop's end as the one after it, so Drum Euclid lost beat 1 from the second pass when **STEPS** did not fit the loop. The plug-in must read the loop for this: build Drum Euclid again from the SDK.
- **SHIFT** + **K1**–**K3** now turn a MIDI FX plug-in's second values, on its strip and its full page. Before, they turned nothing there. A plug-in with no second values keeps its knobs, as on an instrument track.
- **A project's samples folder no longer fills up with earlier trims.** Each save also copied the files that only **UNDO** could bring back, so every trim of a sample stayed in `<name> Samples`. Now a save copies only what the project plays (issue 185).
- **MPC projects keep each sequence's time signature with a global tempo too.** Before, every clip took the first sequence's. When the sequences differ, **BPM per clip** is now on, with every clip at the global tempo (issue 159).

## 0.17.0 (2026-12-14)

### Added

- **MIDI FX.** A plug-in, keygroup or MIDI track can have a chain of up to four effects that change its notes as they play, from clips, pads and MIDI in. Press **B2** on Stage until **MIDI FX** shows, then push the encoder on the **+**. Kits have no MIDI FX.
  - **STRUM** plays a chord's notes one after another. **DIR** at Alternate also turns on single notes.
  - **ECHO** repeats notes at the tempo, softer by **DECAY**, and can move each repeat in pitch.
  - **SCALE** plays the track in another key and scale. In **Steps** each key plays the next note of the scale. **Convert** takes notes from the project's key and scale to another. **Nearest**, **Up**, **Down** and **Drop** change only the notes that are not in the scale. **MOVE** goes along the scale. On the Drums layout it does nothing.
  - **RANDOM** changes velocity and octave at random, and can leave notes out.
  - MIDI FX never change a clip, and **SEQ RECORD** writes the notes before MIDI FX, with those of **ARP** and **NOTE REPEAT**. MIDI file, Live Set and MPC exports write notes without MIDI FX. A plug-in track's prints in a Live Set or MPC export have the sound with MIDI FX. A frozen track has the sound with them.
  - MIDI out sends the result of the chain. On a MIDI track with MIDI FX, a note you play by hand goes out up to 3 ms later.
  - Melodee 0.16.0 and earlier opens such a project without MIDI FX, and saving it there removes them.
- **MIDI FX plug-ins.** A slot can also hold a CLAP or 64-bit VST2 plug-in that changes notes or plays its own. On **MIDI FX**, push the encoder on the **+** and pick **Plug-ins**. VST3, LV2 and 32-bit VST2 plug-ins do not work there yet.
  - The list has the plug-ins that say they are MIDI FX. **ALL PLUG-INS** opens the `Plugins` folder, and one you pick there is added to the list with a pin. **ERASE** takes it off the list again and keeps the file.
  - A plug-in that draws its own screen shows it under the slots. Any other shows its parameters. Push opens its full page, and its sheet has **PRESETS** and **TRANSPORT**.
  - A plug-in that sends no notes silences the track. One that is not on the card lets the notes through and keeps its settings.
  - Plug-in makers: [MIDI FX](https://github.com/keremimo/sample-plugin-sdk/blob/main/docs/midi-fx.md) in the Sample Plugin SDK has two examples.

### Changed

- **The plug-in lists remember what they found.** Melodee opens each plug-in once to see what it is and keeps the result on the card. A plug-in that stops Melodee while a list looks at it says **Stopped Melodee** and is not opened again until you pick it.

### Fixed

- **Replacing a plug-in on a track could crash Melodee.**
- **Adding a plug-in effect is one undo step.** Before, it could take two.
- **The plug-in list for an effect closes when you select another track.** Before, it stayed open, and the plug-in went to the track you came from.
- **The plug-in list shows only the folder you opened.** Before, the old rows stayed until the new ones were read, and a second push acted on them.

## 0.16.0 (2026-12-13)

### Added

- **Record track mutes.** With **SEQ RECORD** on, hold **MUTE** on the mixer and press a track's pad. The mute goes into the clip that track plays, on any kind of track, and shows on Motion as **TRACK MUTE** (issue 179).
- **Foot pedals for the Looper.** **MIDI** has four new rows: **Remote loop record CC**, **Remote loop play CC**, **Remote loop undo CC** and **Remote next loop CC**. The pedals work on every page. A CC that you learn now leaves the row that had it (issue 151).
- **A kit brings its send effects.** A kit from another project or from a bank file comes with the buses and submixes its pads use. **B2** (**SEND FX**) on **LOAD KIT** leaves them out. Bank files have the effects if you save them with this version or later (issue 109).
- **SAVE AS picks the folder.** **K3** (**FOLDER**) sets where a project is saved, or makes a new folder (issue 168).
- **Find a project by name.** Press **SHIFT** + **B2** (**FIND**) in the project list and type a part of the name on the pads (issue 94).
- **STEMS makes only what you need.** **K1** (**MAKE**) sets it: four stems, vocals and an instrumental, only one of those two, or the drums and the rest (issue 144).

### Changed

- **The input's effects open from Record.** Press **B2** (**FX**) on Record. Before, they were only on the mixer's Input channel. Its light is lit while the input has effects (issue 176).
- **MONITOR and REC WET are on the input's effects.** **B2** is **MONITOR**, **B3** (**REC WET**) records takes with the effects, and **B1** goes back to Record or to the mixer, where you came from. Monitor's Auto is now heard on this page too.
- **Record's KNOB FX is now on SHIFT + B2.** It was on **B2**.
- **The Name sheet types like a phone.** Tap each key once for each letter, and Melodee finds the word. Pads 1 and 3 step through the other choices. Melodee keeps the words of the names you save and shows them first the next time.
- **The project list opens on the project you loaded last** (issue 178).

### Fixed

- **A Motion move recorded over an older one replaces it.** Before, the old and new points mixed (issue 123).
- **SD card access works with audio tracks and frozen tracks.** Melodee closes their files before the computer gets the card. If a file is still open after 5 seconds, the page says **IN USE**.

### Faster

- **Expansions open faster in the browser.** Their rows show before their folders are read.

## 0.15.3 (2026-12-13)

### Changed

- **You hear an audio track's effects while you play and record.** The live input of an audio track now plays through the track: its effects, EQ and compressor, level, pan, mute, solo and sends. Before, you heard them only when the take played back. Takes are still recorded without the track's effects. The live input is now as loud as its take, which is 3 dB louder than before.

## 0.15.2 (2026-12-12)

### Added

- **An effect chain on the input.** Play a guitar or a microphone through up to six effects and plug-ins. On the mixer's Input channel, press **B1** again for **FX**. **RECORD** on **INPUT** sets whether takes have the effects (**WET**) or not (**DRY**).

### Changed

- **Record's INPUT FX is now KNOB FX.** It puts Knob FX on the input, and now also turns Knob FX on if it is off. Its light is lit only while Knob FX is heard on the input.
- **SHIFT** + **KNOB FX** on the mixer's Input channel opens its effect chain. It opened Record before; Record is still on **SHIFT** + **SAMPLE**.
- **Keys show their SHIFT job.** A key on **B1**–**B3** with a second job has an up arrow after its name, as the cards have. With **SHIFT** held, the arrow is filled and the key names that job (issue 120).
- **Three SHIFT jobs now have a name.** **SHIFT** + **B2** is **ALL** on Time Correct and on Knob FX, and **SHIFT** + **B3** is **OPTIONS** on the effect chains of tracks, submixes, buses, loops and the master. They worked before but were not on the screen (issue 120).
- **A bar over a key means where you are.** It marks the page, view, mode or value in use. Keys that do a job, such as **SAVE**, **OPEN** and **TO PADS**, no longer have one. On the effect chains, the bar is now over **FX** (issue 120).
- **Dots show a key's pages.** The page in view has a long dot. On Scenes, Clips, Roll, Motion, MOD and MACRO, every key with more than one page has dots (issue 120).
- **B2 on Roll reads TRIG while the TRIG cards are shown.** On the other **SEQ** pages it reads **TRIG** when a press opens those cards. The Menu on Roll has **TRIG CARDS** and **NOTE CARDS** (issue 120).
- **Lights for on and off.** **MUTE** on Song (**UNMUTE** before), **DRAW** on Motion, **AUTOSAVE** on Project and **Aa** on the Name sheet have a light that is lit while on (issue 120).
- **An arrow before a name means another place.** For example **INTERNAL** and **CARD** in the browser, **EDIT** on a MIDI track and **TRACKS** with **PAD BANK** held. **REST** on Step Edit no longer has one (issue 120).
- **An orange frame round the cards while Knob FX has the knobs** (issue 120).
- **Cards stay bright with SHIFT held** when they have no **SHIFT** job. Before, they dimmed although the knobs worked (issue 120).

### Fixed

- **SHIFT** + **B1** tunes a keygroup of one sample on **TUNE**, as on a kit pad. The press did nothing on a keygroup (#127).
- **Shimmer** no longer gets louder by itself. With a low **SIZE**, or a high **DECAY** or **SHIMMER**, it fed back until the output was at full level.
- **Tape echo** always dies away. With **FEEDBACK** above 83 it rang for ever. Above 75, its repeats are now a little quieter.
- `device.py install-sd` works on a card with a space in its name, such as **MPC Sample**. It stopped with "Expected one SD card in the MPC".
- The cards on **USB DEVICE** say **OUT TO**, **OUT LEVEL** and **IN GAIN** again. All three said **VALUE**.

## 0.15.1 (2026-12-12)

### Fixed

- **MPC kits with linked pads play all their velocity layers.** Some MPC kits (`.xpm`) spread a sound's velocity layers over linked pads, and only the first pad's layers played. A linked pad in the same bank is now the pad's **Pad Link**, and linked pads in other banks give their layers to the first pad. Kits whose layers each name a slice of one shared WAV now play that slice (issue 62). Contributed by dave (@davecosec) in #175 and keremimo/ellic-core#6.
- **MIDI tracks pass program changes on.** A program change from a controller now goes to the MIDI track's instrument, on the track's port and channel, as notes and CCs do. With **Receive program change** on **Scene**, it launches the scene instead.
- **The waveform follows Normalize.** After **SHIFT** + **B2** on Trim the sound got louder but its waveform stayed the same size, for loaded samples and recorded takes. It is now drawn as loud as the pad plays it on Trim, Chop, Pads and Step Edit, zoomed in too, so quiet parts are easier to see. **UNDO** brings both back.

## 0.15.0 (2026-12-12)

### Added

- **Seven new metronome sounds.** Settings > **SEQ** > **Metronome** picks what the metronome and the count-in play: **Beep** (as before, the default), **Woodblock**, **Claves**, **Sticks**, **Side stick**, **Cowbell**, **Shaker** or **Pendulum**, a wind-up metronome with a bell on the bar. Each is heard once as you pick it, and the first beat of the bar stands out on all of them.
- **Flex Beat records to Motion.** With **SEQ RECORD** on, the pads you press on Flex Beat and its mix go into the selected track's clip, on two new Motion lanes: **FLEX BEAT** and **FLEX MIX**. You can also draw, move and erase their points on Motion. Melodee 0.14.2 and earlier opens such a project without these two lanes, and saving it there removes them.
- **Put a whole scene into Song.** With Settings > **SEQ** > **Scenes** on, open Scenes, press a scene's pad, hold the encoder and push **INSERT INTO SONG**. Song opens with the scene in hand: a push of the encoder or **B3** (**PLACE**) places it at the cursor, on every track at once, and another push places it again. It brings its muted tracks, its name as a marker and its own tempo, and what comes after moves on to make room. On Song, hold the encoder and push **COPY PART** to copy the part at the cursor, from its marker to the next, without setting **LOOP** (issue 129).
- **Follow action Return.** A clip's **FOLLOW** can now be **Return**: after its bars or plays, the track goes back to the clip it played before, wherever that is. Set it on a drum fill and launch the fill from any clip. Fills launched one after another go back to the clip before them, and a track that was off goes silent again. Melodee 0.14.2 and earlier opens such a clip with **FOLLOW** Off (issue 156).

### Changed

- **Patterns are now clips, and sequences are now scenes.** The pages, buttons, messages, settings and the manual use the new words: **PATTERNS** is **CLIPS**, **SEQUENCES** is **SCENES**, and **SEQ 3** is **SCENE 3**. On Song, **OWN PATTERN** is **OWN CLIP**. Nothing else about them changes, and your projects and settings open as before. The **SEQ** and **SEQ RECORD** buttons, **Double Seq** and **Half Seq** keep the names printed on the MPC.
- **Roll writes notes only with SEQ RECORD on.** With **SEQ RECORD** off, a pad or a MIDI key on Roll now only plays its sound and moves the cursor to its row, stopped or playing, so you can play without adding notes. To write at the cursor, stop and press **SEQ RECORD** (its light flashes), then press the pads as before. A pad still picks the note that starts at the cursor. Step Edit works as before.
- **Eight layers on a pad.** A kit pad holds up to eight samples (four before), as MPC 3's pads do. **K1** on **LAYERS** goes through all eight; the page shows four at a time. MPC 3 pads of five to eight layers now load as the pad's own layers, so you can set each layer's tune, level and velocities. Projects you have open as before. A project with more than four layers on a pad opens in 0.14.2 and earlier without layers 5 to 8, and saving it there removes them.
- **Copied bars on Song are placed with PLACE too.** After **SHIFT** + **ERASE** on a loop range, **B3** is **PLACE** and **B1** is **CANCEL** until you put the bars down, and the header shows how many they are. With all tracks shown, the copy now brings its markers and tempo changes. A marker's name is shortened when the next marker is close.

### Fixed

- **An idle loop no longer blocks the mic.** A Looper loop set to a rear input kept Mic **IN USE** even when the loop was empty. A loop now holds its input only while it waits for, records or overdubs a take. If a loop does hold it, the notice names it: **L1 has Rear**. During a take from Mic, a loop on Rear does not start, and the other way round.
- **The tuner shows the note of what you just recorded.** A take, a recalled or trimmed sample or a stem showed **No note** on **TUNE** however clear its pitch was, until another file was loaded. Hummed and sung notes are also found now when the pitch wanders, the take has pauses with room noise, or there is low rumble under it. A hummed melody still shows **No note**.
- **The tuner reads the part of the sample the pad plays.** It read the whole file, so a pad trimmed to one sung word could show **No note** or the note of another part. It now reads from **START** to **END**, again each time you move them, and finds the note of short sung words. 16 Levels, chords and keygroup tracks play from it. A pad trimmed in an earlier version keeps its old pitch there until you move **START** or **END** or press **TUNE**.
- **FOLLOW is kept on a clip without notes.** A one-bar clip of **Free** length with no notes lost its follow action when the project was saved and opened again (issue 173).
- **Every named scene shows its name.** A name too wide for its cell on Scenes was left out, even five letters such as `ARR-B`. It is now written in small letters (**Verse 1**), and a longer one is shortened with its last number kept (**Bri…12**). The selected scene's full name is beside the grid (issue 165).
- **Undo no longer skips changes and takes back an earlier edit instead.** An audio track's **CLIP**, **FADES** and **WARP** cards, a clip's length (to and from **Free** too) and its **Q** are now undo steps, one per turn of a knob. So are the clip length set with Loop on the Move and a note written with A on Roll. On Roll, moving marked notes an octave with **−** / **+** no longer leaves an extra step that undoes nothing (issue 172).
- **Stretched audio tracks sound as clean as stretched pads.** A take with **WARP** on **Stretch** smeared, doubled or moved its drum hits, made chords rough, and faded in the first 30 ms of every pass. It now stretches as a kit pad's Tones does: clear hits play once, whole and on time, the first one too. At its own tempo and pitch a take plays exactly as with **WARP** off. Projects with stretched takes sound different for it; kit pads sound as before (issue 174).
- **Settings survive a crash or power cut.** Melodee's settings could be back at their defaults after the MPC rebooted by itself or lost power. Settings and projects are now on the card before a save counts as done, and the old file stays until the new one is complete (issue 170).
- **USB HOST switches once.** Pressing **Minus** / **Plus** quickly on Settings > **SYSTEM** > **USB HOST** switched the USB-C port over and over, after which an MPC was reported to reboot. The port now switches a second after your last press, at least two seconds after the switch before, and not at all when it already is what you asked for (issue 170).

## 0.14.2 (2026-12-10)

### Changed

- **SELECT on Roll: mark notes one at a time.** Tap **SHIFT** twice quickly to turn **SELECT** on (the header shows **SELECT**). The encoder and **−** / **+** then move the cursor while the marked notes stay where they are, and a push of the encoder marks or unmarks the note under the cursor, so you can mark notes that are not next to each other. Tap **SHIFT** once to leave **SELECT**; the marked notes then move, nudge, mute, copy and erase together as before. Notes you had marked stay marked when **SELECT** starts.

## 0.14.1 (2026-12-10)

### Changed

- **NUDGE moves all the marked notes on Roll.** With notes marked (**SHIFT** + wheel), **SHIFT** + **K1** (**NUDGE**) moves every marked note by the same number of ticks, off the grid, on kits and on synths. Before, it moved only the note in focus. The card shows how far the note in focus sits from its grid line, or the first marked note when the focus is not marked. When a note would leave the pattern or land on a note of its row, nothing moves and the screen says **No room to move**.
- **Select a pad's notes on Roll** (#110). Hold one or more pads, then press **SHIFT**: every note of those pads in the pattern is selected, added to notes already selected. Do it again to take them out. The selected notes then move, nudge, mute, copy and erase together, and **K1**–**K3** set them all. With a chopped pad, when the note at the cursor plays a slice, the first **SHIFT** selects that slice's notes, the second all of the pad's notes, the third none. A pad pressed on an empty place writes no note when **SHIFT** follows while it is held. **SHIFT** + pad keeps its printed jobs.

### Fixed

- **STEMS left out buses and submixes that only pads feed** (#163). A bus got its file only when a track's own send went into it, and a submix only when a whole track played into it. A kit pad's send to a bus and a pad's **OUTPUT** to a submix now count too, so the bus's and the submix's files are written.
- **A cleared track kept its mute** (#161). Clearing a muted or soloed track kept the mute or solo on the empty track, with no way to turn it off, so the new sound's preview was silent. A cleared track keeps its strip and colour as before, but not its mute or solo. Undo brings them back.
- **A removed plug-in effect came back in the saved project.** Removing a VST2 or other plug-in from a chain left its plug-in, path and state in the project file, and the next save wrote them again. A project now saves only the plug-ins a track, a chain or the Knob FX insert plays. While the project is open, undo still brings a removed effect back with its state.

## 0.14.0 (2026-12-10)

### Changed

- **One swing on the pattern pages.** **K3** on Patterns, with **SEQ** held and on Basic Sequences now sets the swing of the selected track's pattern, the same value as Time Correct's **K3**. That swing now plays at any Time Correct strength. The swing for every track is **K2** on the Tempo page only. Projects saved before sound the same: each pattern's swing loads scaled by its strength, as it was heard (a swing set at strength 0 loads as 50 %).
- **One name for a pattern.** Every page and notice names a pattern by its bank and pad, **A1** to **H16**, as Song, Time Correct and prints did: the Patterns cells, the pattern cards (**A2 LENGTH**, **A2 Q**), the editors' header, the SEQ sheet and the notices. Before, most of them read P1 to P128. A queued cell on Patterns shows a clock in place of NEXT. Files, MIDI and exports keep the numbers 1–128.
- **SEQ held: each pad launches, a held pad makes a chain.** With **SEQ** held, each pad you press launches its pattern and the last one pressed plays. Before, the pads after the first in one hold made a chain, so changing your mind (4, then 2) made the chain 4, 2. To make a chain now, hold its first pad and press the others in order; with **SHIFT**, the same for sequences. A held pad + pad with **SEQ** held no longer copies a pattern: copy with **SHIFT** + **ERASE**, or hold a pad and press another on Patterns.
- **Step Edit keeps STEPS for each track.** The pads' mode (**SHIFT** + **B1** **PADS**: PLAY or STEPS) is kept a track at a time: Step Edit opens in the mode you left on the selected track. Before, one mode served every track.
- **The header names the pattern you hear.** On Roll, Motion and Step Edit, while a launch waits for the pattern's end, the amber chip of the pattern you edit has the pattern you hear beside it: **B5** **▶A1**. While **SEQ RECORD** is armed, a red chip in the header says what the take does: a magnet and **Q 1/16** (Rec Quantize on the pattern's Q) or **Q OFF**; on an audio track **FREE** for an empty pattern, **1 PASS**, or **REPLACES TAKE** when the pattern has a take (on Stage the pattern's pill adds **FREE** or **REPLACES**).
- **Song: PLACE moves the cursor to the clip's end.** After **B3** (**PLACE**), or a push on empty time, the cursor is at the end of the new clip, so the next **B3** places the next clip after it, as **DUPLICATE** does.
- **Settings rows in one place each.** The takeover rows are in Settings > **KNOBS** only; MIDI Config no longer lists them. **File sharing** moved from **AUDIO** and **Reset factory settings** from MIDI Config to **SYSTEM**. Saved settings keep their values.
- **B1 SAVE with Autosave on.** The Project page's **B1** (**SAVE**) saves the project to its file at once, with Autosave on or off; **SHIFT** + **B1** is **SAVE AS**. A project with no file yet keeps **SAVE AS** on **B1**.
- **Autosave moved to the Project page.** **SHIFT** + **B2** (**AUTOSAVE**) turns it on or off. Settings > **SEQ** no longer lists it; the value you had is kept.
- **MENU shows unsaved changes.** On MENU's **GO**, the **PROJECT** tile has an amber edge and dot while the project has changes not on the card.
- **The Project list asks on the Ask sheet.** **DELETE**, **REVERT** and a **LOAD** that loses changes no longer say PRESS AGAIN: each opens the question sheet, which says what is lost. **B3** does it, **B1** cancels. **ERASE** on a project asks the same way.
- **Erases that undo brings back no longer ask.** Clearing a pattern or a track, erasing a pad's or a key's notes, a Motion lane or kept punches, replacing a plug-in and a rechop now happen at once. The header names what went, with **SHIFT** + **−** beside it for 3 seconds; **SHIFT** + **−** brings it back. Melodee still asks before a loss undo can't bring back: a file deleted from the card, a project's unsaved changes, Looper audio, settings.
- **The browser's trim view: START on K1, END on K2.** In the trim view **K1** is **START** and **K2** **END**, as on Trim, and **K3** jumps to another file. In the list **K1** still jumps; **K2** (**END**) on a sample opens the trim view. **SHIFT** + **K1** / **K2** zoom on the start or the end. Before, **K2** and **K3** were the start and end.
- **Save Sample names itself.** **SHIFT** + **SAMPLE SELECT** on a kit saves the pad's region at once, named after its sample, as Trim Sample does. Before, a Name sheet opened first.
- **LOAD KIT on an empty kit.** On a kit with no sounds yet, an MPC kit or a file of several banks loads at once as **WHOLE KIT**, without the sheet. **UNDO** takes it back.
- **TO PADS in one press.** On Chop, a press on **B3** (**TO PADS**) puts the slices on pads at once with your last choice, opens Stage and says where they went and how they play (**B01 · 12 POLY**, or **B01 · 12 → A2** with the pattern written). **UNDO** takes it back. Hold **B3** to open the **TO PADS** sheet as before.
- **Chop's B1 is CANCEL.** **B1** (**CANCEL**) leaves Chop with the slices as they were when you opened it, in the sample's WAV file too. **UNDO** brings the cuts back. To keep the cuts, leave with **CHOP** or any other page, as before.
- **Record and Input Config are one page.** **SHIFT** + **SAMPLE** and the mixer's input channel open Record. Before a take, and while you turn **K1** (**SOURCE**), it shows the inputs as sockets, as Input Config did; with a take, the take. **B2** is **INPUT FX**. On a track that is not a kit, the pads play the track.
- **The pad a sound goes onto pulses first.** On Record, the pad the encoder push records onto pulses while Record waits; with **SHIFT** held, the pad Audio Recall goes onto. In the browser with **SHIFT** held on a sample, the pad **SHIFT** + pad loads onto pulses.
- **Record and Resample say when a pad's settings go.** A take or Resample onto a pad that had a sound gives the pad the default settings, as before; the message now says **pad reset**, and **UNDO** brings them back.
- **Sounds: STARRED and RECENT rows.** The Sounds list starts with **STARRED** and **RECENT**, as the sample browser does; the encoder push opens them and **B1** (**BACK**) comes back. The **ALL**, **FAVOURITES** and **RECENT** keys are gone.
- **Pads play the trimmed sample in the browser** (#150). While the trim view is open, a pad plays the part you keep instead of its own sound, and becomes the pad the encoder push loads onto. From Layers' **LOAD**, you hear the part going onto the layer before you load it. With **SEQ RECORD**, 16 Levels, Note Repeat or the arp on, pads play as before.
- **A kit's FX on Stage, one FILTER page.** A kit's **B3** goes **MIX**, **SENDS**, **FX**, **FILTER**, **FILT ENV**. **FX** is the last pad's own chain, the same as the Pad FX chain page: **K1**–**K3** the effect, **SHIFT** its second row, the encoder push the next effect or, on the plus, the effect list. **KIT FILT** is gone: the kit filter is **SHIFT** + **K1**–**K3** on **FILTER** (in Full), named as a pad's filter (**CUTOFF**, **RESO**, **TYPE** LPF2, BPF2 or HPF2). The band draws both filters, the one the knobs set solid, the other dashed. Projects sound the same. In Basic a kit pad shows **FX** too.
- **The project's key has two homes.** Set it on Keys (**SAMPLE** held on a synth track, **K1** / **K2**) or with 16 Levels of type Scale (**K2** / **K3**). **SHIFT** + **K1** / **K2** on Tempo and on Pads no longer set it. Tempo shows the key in its header; on Pads it shows while **SHIFT** is held.
- **One way through an effect chain.** On a chain page (Pad FX, **SHIFT** + **KNOB FX**), on the mixer's **FX** and on Stage's **FX**, **−** / **+** move to the effect before or after and to the **+**, a tap on **MUTE** turns the effect off or on, **ERASE** removes it and **SHIFT** + **ERASE** copies it. Undo takes each back. On a chain page the encoder now steps the effect's rows (before, **−** / **+** did) and **SHIFT** + **K1**–**K3** set its second row. On Stage's **FX** the encoder push opens the chain page on the effect, or the effect list on the **+**; once you add an effect or press **B1** (**BACK**) you come back to Stage, as you come back to the mixer from its **FX**.
- **The same knob for the same job.** **START** is **K1** and **END** **K2** on an audio track's **CLIP** too (**LEVEL** moved to **K3**). Time Correct's grid (**Q**) is **K2**, as on Patterns, and the strength **K1**. A Compressor in a chain has the mixer **COMP**'s order: **K1** **THRESH**, **K2** **RATIO**, **K3** **ATTACK**, then **RELEASE**, **MIX**, **MAKEUP**; **RATIO** reads **4:1**. The Filter effect's types are **LPF2**, **BPF2** and **HPF2**, as a pad's filter. **PREVIEW** in the sample browser is **B2**, as on Chop, and the drive (**CARD** / **INTERNAL**) **B3**. A pad's level and the kit's are **LEVEL** and **KIT LEVEL** (the fader's Pad Level and Kit Level); the MIDI track's and Auto Sample's input is **SOURCE**, as on Record. Saved projects keep their values and sound the same. With the stock app's controls on, the browser keeps **PREVIEW** on **B3**, the pads say **VOLUME**, and Time Correct keeps the stock app's knobs.
- **Knob FX uses the effect list's names.** Knob FX names each effect as the effect picker does: **Room** for Reverb Small, **Plate**, **Echo** for Delay, **Gate** for Noise Gate; the filters read **Filter LPF2**, **Filter HPF2** and **Filter BPF2**. With the stock app's controls on, Knob FX keeps the MPC's names.
- **Keygroup envelopes have a Shift row.** On a keygroup track's **AMP ENV** and **FILT ENV**, **SHIFT** + **K1** sets the sustain, **SHIFT** + **K2** decay from the start or the end, **SHIFT** + **K3** the release (the decay in Note On mode), as on a kit.
- **An empty audio pattern grows as you record.** On an audio track, recording into an empty pattern works as Free length does on other tracks: the take starts at the pattern's top, the pattern grows a bar at a time, and **SEQ RECORD** or **STOP** ends it at the end of the bar playing (in a bar's first eighth, at the bar line just passed). Stage counts **BAR 3** and **INPUT** says **RECORDS A1 BAR BY BAR**. A pattern with a length set on Patterns, or with a take, records one pass as before. One undo makes the pattern Free again.
- **Looper COMMIT into an audio track.** With an audio track selected, the loop's sheet **B2** (**COMMIT**) puts the loop into the pattern in hand as its take, and names it: **TO 13 · A1**. The pattern takes the loop's length in whole bars; one undo puts it back. The project must have been saved (**SAVE FIRST**); **+ NOTE** stays for kits. Before, COMMIT worked on kits only.
- **Notices are a symbol and up to three words.** Every message in the header is one line: a symbol for its kind and one to three words, with the names and numbers it is about (**A01**, **Break 5**, **B5**, **12**). A tick is a result (**B01 · 3 CUTS**), a struck-through ring a press that does nothing here (**SEQUENCES OFF**), and a limit shows the symbol of what it is about (scissors and **128 MAX**). Erases keep **SHIFT** **−** beside them. Before, a message could take two lines. With the stock app's controls on, the messages the stock app shows keep its words.
- **Jobs show in the header while they run.** A print, a freeze or thaw, Resample and the song's mixdown, Stems, Export, Flatten, Clean, Auto Sample, a take being written, and a kit, bank or plug-in loading have a grey pill with a ring in the header until they end: **PRINTING T3**, **STEMS 45%**. A render adds its time. The job's own page shows it there instead. Before, a message said when the job started and went after a few seconds.
- **Each fact once on screen.** A number that other numbers on screen give is no longer drawn: the slice length on Chop and the kept length on Trim and in the browser's trim view (END − START; still shown while **SHIFT** hides the cards), the row count in the browser (kept when the list is cut short), the counts beside Zones' **ZONE** card. The SEQ sheet drops the NOW / NEXT / AFTER column: the cells show what plays (lit), what waits (blinking) and a chain's order; **NOW OFF** and **OWN** stay. Sequences names the track and pattern its follow cards set instead of repeating them. Record no longer writes **AT ONCE** or **SEQ** over the take or the source in the header, Flex Beat drops its **LOOP** pill, and the Mod LFO's rate shows on **K2** only (under the wave while **SHIFT** is held). With the stock app's controls on, these keep the stock app's words.
- **On/off as lights.** **FOLLOW** and **CLOUD** on a kit, and **ARP** and **CHORD** on a synth, light the LED on their page key while on, in place of a header pill. On a card sheet, **ACCENT**, **SLIDE**, **TIE**, **BYPASS**, **TRANSPORT**, **PATTERN** and **OPEN AT START** have an LED after the word, in place of ON / OFF.
- **Pictures for values.** Print shows **CARD** and **CPU** as bars, with the prints' part and what freezing saves in ice. A kit's **PLAY** page draws its three cards under the wave: the voices as heads, the mute group as the bank's pads with the group lit, the start offset on a ruler of a sixteenth. MIDI **PROGRAM** shows the 128 programs with the one sent lit, and **CC** each controller's name over a bar of its level. While 16 Levels is on, the Pads page shows each pad's level (a ramp for Velocity and Filter, **+3 st** for Tune, the note for Scale) in place of the kit's names. Step Edit's **SOUND** cards name a sound by its pad's name.
- **Colours with one meaning.** Amber now only means waiting: a sequence's own tempo, the SEQ sheet's tempo and the Patterns sequence chip are white. An ask that loses nothing (New project with the project saved first, Update) has a white ring, not red. Auto Sample uses the track's colour, not the freeze colour. With the track off, the edited pattern's chip is an outline while another pattern plays, so it reads in the LCD palette too.
- **VARY as a card sheet.** **SHIFT** + **B3** (**VARY**) keeps the **K1** card in view, and its title names the pattern the result goes into (**Into A3**).

### Fixed

- **The Project list forgot its sort** (#152). Sorting by **Name** with **K2** went back to **Newest** each time a project was loaded. The sort is now kept through loads and restarts.
- **A sequence's tempo came back when turned past none** (#153). On Sequences, turning the encoder back past no tempo of its own (**—**) set the tempo playing now again. The encoder now stops there; turning it forward starts from the tempo playing now.
- **SHIFT + Pad 16 and SHIFT + Pad 8 did nothing in a new project**. While an empty track's types were on screen, the printed Shift jobs waited, so Project and Settings were reached only through the MENU. **SHIFT** + **Pad 16** now opens Project and **SHIFT** + **Pad 8** Settings there too.
- **Undo brought plug-ins back at their defaults**. Undo after removing a plug-in effect, or after clearing a track or a pad that used a plug-in, opened the plug-in again with its default settings. It now opens with the settings it had.
- **LOAD did not save the open project first**. With Autosave on, loading another project from the Project list lost the changes of the last 3 seconds, or the changes made while playing. **LOAD** now saves the open project first, as **NEW** does, and its card says **SAVES FIRST**. A project not saved yet says **CHANGES LOST**, and **LOAD** asks once more.
- **Plug-in presets had no undo**. Loading a preset (Stage's **PRESETS**, the preset list, the preset knob, a plug-in's own screen) replaced the plug-in's sound and the edits made to it. Each preset load is now one undo step: **Undo** brings the sound back as it was, after the plug-in opens again. A program change received by MIDI is not an undo step.
- **Latched Note Repeat took over B1-B3 on every page**. With Note Repeat latched, **B1**-**B3** picked its rate on the browser, Project, Settings, the mixer and Patterns, so **B1** no longer went back. Latched, **B1**-**B3** now pick the rate only on Roll and on Step Edit with the pads on PLAY. On other pages, hold **NOTE REPEAT** and press **B1**-**B3**.
- **SEQ + STOP named a sequence with Sequences Off**. The notice read "T1 off in SEQ 1", and the SEQ sheet showed **SEQ 1** under **OFF**. With **Sequences** Off the notice now reads "T1 off" and the sheet shows **OFF** alone.
- **A new take waited for the end of the pattern**. **SEQ** + **SEQ RECORD** while playing started recording at once, but the new take started only when the playing pattern ended. It now starts at the next bar, as the guide says. While recording, notes played before a launched pattern starts now land before its start (in its last bar), not at the place the old pattern was playing.
- **CHOP said nothing on an empty pad**. **CHOP** on a pad with no sample, or on a track that is not a kit, did nothing. It now says "Chop: no sample", as **LOOP** and **SHIFT** + **CHOP** do.
- **Chop's B1 read CANCEL**. **B1** leaves Chop and keeps the cuts, so it now reads **BACK**. While **CLEAN** separates a sample, it still reads **CANCEL** and stops it.
- **No knob for a strip's trim or width on the mixer**. Tracks, submixes and buses had trim and width in their strip, but no knob set them. On **EQ**, **SHIFT** + **K1** now sets the trim and **SHIFT** + **K2** the width. On the input and the master, **SHIFT** + **K2** sets the width; their trim stays on **INPUT**'s **K1** and on the master fader.
- **No sustain on Stage's AMP ENV and FILT ENV**. On a kit pad, Stage had no knob for the envelopes' sustain or for the second of decay and release, so a Note On pad's sustain could not be set. **SHIFT** + **K1** now sets the sustain and **SHIFT** + **K3** the release (the decay in Note On mode), on both pages.
- **History drew over the knob cards**. The undo list's last two rows ran under the **K1**-**K3** cards, which do nothing while it is open. The cards are gone and the list has the room.
- **Sequence names cut short**. A cell on Sequences showed the first letters of a long name ("BREA" for BREAK). A cell now shows its name only when it fits whole; the sequence in hand is named in full beside the grid.
- **Pad names shortened**. Long pad names lost letters ("Brk 5" for Break 5) on Pads, in the header and in the other pad grids. Names are now whole, on two lines where one is too short. A muted pad keeps its name, dimmed, with a speaker-off mark in place of MUTE.
- **New-track cards cut mid-word**. On an empty track's Stage, the cards either side of the one in hand showed parts of words at the screen's edge ("ut jack", "Keygrou"). Their words now fade out before the edge; the glyph stays.
- **PAD FX named twice**. The PAD FX header read PAD FX PAD FX. It now names the page once, with the effect bank beside it.
- **Compressor's B3 lit when it was off**. **B3** read BYPASS and lit while the compressor was bypassed, while the header's LED lit while it worked. **B3** now reads ON and lights while the compressor works, as the header's LED does.
- **Settings and MIDI Config cards restated the row**. The **K1** card repeated the highlighted row's name, in mixed case or on two lines when it was long ("CV/sync division"). It now reads VALUE; the row in hand names the setting.
- **Keys showed knobs that do nothing**. On the Drums layout, **K1** ROOT and **K2** SCALE did not change the pads. With Chromatic, **K2** SCALE did not, and the header read "D Chromatic" beside SCALE Dorian. Drums now shows LAYOUT alone, and Chromatic ROOT and LAYOUT.
- **Cut text in effect chains and the mixer**. An effect chain's Compressor slot read "Comp" when six slots were shown; a slot whose name does not fit now shows its glyph alone, and the effect in hand is named in full under the strip. On the mixer, a neighbour strip at the screen's edge no longer shows a cut number.

## 0.13.2 (2026-12-08)

### Changed: read this first

- **Spring Reverb on firmware 1.4.0.7 has no spring.** Melodee no longer carries the stock app's spring sound: it reads it from the stock app on your MPC when it starts. On firmware 1.3.0.12 and 1.4.0.8 Spring Reverb sounds as before. On 1.4.0.7 its wet sound is silent; update the firmware to 1.4.0.8 to get it back.

### Fixed

- **Instrument notes cut out in busy projects**. All tracks together could read 96 instrument notes from the card at once; past that, a new note played about a third of a second and stopped, and released notes kept their place until their tails ended. Now 256 read at once, and past that a new note takes the place of the oldest note already released, which fades out.
- **Trim knobs jumped back on long samples** (#136). On a sample longer than about 6 minutes, **K1**-**K3** on Trim jumped back to the start past two thirds of their travel. They now follow the knob across samples up to 6 hours.
- **Programs missing in big folders** (#140). The browser read only the first 4000 files of a folder, so programs and folders after them were not listed. It now lists them first, before the samples. A folder of more than 16384 rows shows its count with a **+**.
- **Plug-in parameter names stayed after a preset** (#138). A CLAP plug-in that renames its parameters when a preset loads (Surge XT's macros) now shows the new names on **EDIT**, also when the project opens again.
- **Pasting marked notes on Roll** (#137). After **SHIFT** + **ERASE** copied the marked notes, the encoder moved the notes with the cursor, so **Push** pasted them onto themselves. The encoder now moves only the cursor.
- **Audio patterns could not be cleared** (#135). Clearing a pattern of an audio track (**Seq** + **ERASE** + pad) now clears its audio too, and the question says so. **Undo** brings it back.
- **Sequence pad did not follow a follow action** (#132). When follow actions move the tracks into another sequence, that sequence becomes the one in hand and its pad lights.
- **Clip Matrix imports: tempo and clip lengths** (#131). With the master tempo off, a Clip Matrix project now opens at its sequence's tempo, not the master tempo the MPC keeps beside it. A clip with Loop on is as long as its loop, not its start to end.
- **K1 JUMP went past a one-row list** (#147). In a list with one row, on the browser, the plug-in picker and the Project list, turning **K1** right showed `02/1` and **Push** loaded nothing. **K1** now stays on the last row.
- **Shift + wheel on a plug-in's own page** fine-edited the last knob turned. It now reaches the plug-in's page, as the wheel does.
- **Empty pages at start with the boot animation off**. The pages of an empty project showed for a moment before the start project opened. Nothing is drawn now until it is in.
- **Reinstalling an expansion kept changed files** (#146). Installing an updated `.xpn` again skipped every file already on the card at the same size, so a changed mute group or a sample rendered again at the same length did not land. Files are now compared by their contents (CRC-32), and only the changed ones are written.

## 0.13.1 (2026-12-06)

### Fixed

- **CV/sync out gave a steady voltage, not a clock** (#108). In 0.13.0, with MIDI Config's **CV/sync out** On, the SYNC OUT jack went high at **PLAY** and low at **STOP**, as stock 1.4 does. It now gives a clock, as stock 1.3 does: **CV/sync base** × **CV/sync division** pulses a quarter note, each pulse high for half its length, and low at **STOP**. At 2 pulses a quarter and 100 BPM, every pulse reached the jack. High rates may skip pulses: the MPC's panel drops changes that come too quickly.

## 0.13.0 (2026-12-06)

### Changed: read this first

- **A project keeps its own copies of its samples** (#90), as the stock app does. Each save copies the samples the project plays into `<name> Samples` beside it, and the project plays those copies, so moving, renaming or deleting sample packs no longer breaks it. Rename, Move and Duplicate take the folder along. Instruments (`.sfz`, `.xpm`, `.sf2`) stay where they are. An older project whose samples moved finds them on the card by name when it opens, and takes its copies at its next save. See [A project's samples](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/projects-and-files.md#a-projects-samples).
- **Settings' ABOUT page is now SYSTEM.** It shows the same load, dropouts and card space, and **B3** still shows the version.
- **Step entry: each pad's own values** (#125). On Step Edit in step entry, after a pad writes, **K1**-**K3** set that pad's note on its step: its own length, velocity and chance. A piano at 100 % and a voice at 50 % can share a step. The next pad starts from the entry values again; moving the caret with the encoder, **REST** or **BACKSPACE** brings them back on the cards. See [Step Edit](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/sequencing.md).

### New

- **A time signature for each pattern** (#93). With a tempo for each pattern (push the encoder on the Tempo page), **SHIFT** + **K2** on Patterns sets the selected pattern's own time signature, the same pattern number on every track. The pattern launched last sets the metronome's beats and bars. A pattern you never set plays in the project's time signature, and the Song counts in the project's. MPC projects open and save each sequence's own. See [Tempo](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/sequencing.md#tempo).
- **Slice fade** (#82). Settings > **PADS** > **Slice fade**: how long a slice or trimmed sample fades in and out where it is cut, 2 (as before), 5, 10 or 20 ms. Set it longer if cuts in bass or noise still click.
- **Plug-ins light the pads** (#99). A plug-in can set the 16 pads' colours while its track is selected, for example to show which pads hold a sample, and its own screen is told which pad bank is in view. Melodee's own pad jobs keep their lights. For plug-in makers: Sample Plugin SDK 0.2.0, `pads()` in `sample.screen-host/2`.
- **USB host on the USB-C port.** Settings > **SYSTEM** > **USB HOST**: **Minus**/**Plus** make the port a USB host for MIDI controllers and other USB devices. The port gives no power: use a powered hub or a device with its own power. While it is On, USB audio, MIDI and file access to a computer are off. It is Off at every start. Contributed by @makusuko in #44.
- **USB audio devices.** With **USB HOST** On, a device that is audio and MIDI in one works both ways: its MIDI is a **USB** port in MIDI Config, and Input Config's **USB** source records its audio, by the device's name. **DEVICES** shows the first device's name and how many more; **Push** opens **USB DEVICE**: in and out meters, **K1 OUT TO** (the main mix on the **Jacks**, the device, or **Both**), **K2 OUT LEVEL** (−24 to +6 dB, after **MAIN VOLUME**) and **K3 IN GAIN** (−24 to +24 dB). The settings are kept per device name. See [Settings](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/settings.md).

### Fixed

- **CV/sync out sent no clock** (#108). With MIDI Config's **CV/sync out** On, the SYNC OUT jack now gives clock pulses while the transport plays, as on the stock app.
- **A chain of sequences cut a bar.** With Sequences On, the next sequence of a chain could start one bar early, so 4-bar drums played 3 bars, then 1. Now each plays to its end.
- **Song end.** A song that plays to its end keeps the playhead at the end. **SHIFT** + **PLAY** after the end plays it from bar 1.
- **Pad FX: LATCH let the punch go** (#122). With pad pressure on, lifting the finger took a latched punch's depth down to nothing, so it stopped with **LATCH** lit. A latched punch now keeps its depth.
- **Tuner on a keygroup** (#127). A keygroup track of one sample shows the tuner on **TUNE**, and **SHIFT** + **B1** tunes it, as on a kit pad.
- **Playhead behind the sound** (#128). The playhead on a sample's waveform trailed what was heard. It now allows for the time the screen takes to draw and send a frame.
- **MPC One Clip Matrix projects** (#96). A project saved in Clip Matrix mode opened with its kits only. Each Clip Matrix row now opens as a sequence with its name, and its clips in it: audio clips as takes on an audio track, drum and keygroup clips as patterns, each at its own length. Tracks on AIR plug-ins are still left out.
- **Follow stretched drum hits** (#43). With **FOLLOW** on, a kit's drum hits that ring on (a tom, a cymbal) were stretched to the tempo as if they were loops. Now only samples with a steady beat follow; to fit another pad, set its Warp.
- **Knob FX took a plug-in's knobs** (#130). With Knob FX on, **K1**-**K3** on a plug-in's own full page turned the Knob FX effect. They now turn the plug-in's parameters there, and are Knob FX's again when you leave the page.
- **Soft key labels** (#120). With Sequences Off, **B1** on Roll, Motion and MOD reads **PATTERNS**, as it does on Patterns. On Song, **SHIFT** shows **JAMS** before any jam is kept. Labels no longer move up when you go to a page with page dots. On Patterns, **SHIFT** + **K1** reads **STEPS** and shows the length in sixteenths, so it no longer looks the same as **K1**.
- **Shift + encoder changed a knob's value** (#119). After a knob was turned, **SHIFT** + encoder fine-edited that knob's value, also on another page and on Sequences, where it should set the sequence's colour. It now fine-edits only a knob turned on the page you are on, and on Sequences always sets the colour.

## 0.12.0 (2026-12-03)

### Changed: read this first

- **A pattern launched while playing starts when the pattern playing ends** (#103, #106), as on the stock app. A sequence starts when the longest pattern playing ends. A blink means the pad waits for its launch. To change at the next bar as before, set Settings > **SEQ** > **Launch** to **Next bar**. When stopped, a launch starts at once. See [When a launch starts](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/sequencing.md#when-a-launch-starts).
- **Sequences are off by default.** Settings > **SEQ** > **Sequences**: **Off**, each track plays the pattern you put it on and nothing else changes it; **SEQ** opens Patterns and there is no Sequences page. To use sequences as before, set it to **On**. A project's sequences stay in its file either way.

### New

- **Tuner on TUNE** (#100). Under a pad's waveform on **TUNE**, the tuner shows the note a hit of the pad plays and how many cents it is off (amber off, green within 3 cents). **SHIFT** + **B1** (**TUNE**) sets **K2** so that note is in tune; undo takes it back. A drum, a phrase or a chord shows **No note**. **K2** (fine tune) now goes to ±90 cents, as on the stock app.
- **Roll zoom** (#92, #10). On Roll, **SHIFT** + **K3** (**ZOOM**) sets the view's width: 1 or 2 beats, 1, 2, 4 or 8 bars, or **ALL**, the whole pattern. Each track keeps its own. Q still sets the wheel's steps and the note lengths.
- **Roll shows every note.** Its rows reach from the pattern's lowest note to its highest (12 to 31 rows). The wheel stops a quarter of Q at a time and on every note start between them. Turned fast, it crosses empty stops and halts on the first one with a note.
- **Expansion view in any folder.** A folder whose rows are at least half expansions (folders with an `Expansion.xml`, or `.xpn` files) shows its expansions one cover at a time, as `Samples/Expansions` does. See [Expansions and covers](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/kits-and-sampling.md#expansions-and-covers).
- **Expansions order** (#105). Settings > **SCREEN** > **Expansions**: **Track type** (as before), **Name**, or **Maker** (the maker in `Expansion.xml`, then the name).

### Fixed

- **Keygroups: two keys held.** On a keygroup of WAV samples, letting go of one of two held keys stopped both (#102). Now only that one stops.
- **Pattern queue with a pattern twice in a row.** **SEQ** + pads queued as 1, 1, 4 played pattern 1 forever (#107). Now it plays 1, 1, then 4.
- **Auto chop: the number of slices.** On a sample whose beats were not a power of two, **SLICES** 8 gave 10 slices and 16 gave 20 (#104). Auto now gives the number asked for, with every cut on a beat.
- **Copying a pattern to another track** onto a track with no sound, or of another track type, now says so in the notice (#97).

## 0.11.0 (2026-12-01)

### New

- **Screen Mirror on firmware 1.4.** With Settings > **SCREEN** > **Screen mirror** on, firmware 1.4 sends the MPC's screen over the USB-C network. Open **melodee.local/mirror** in a browser on the computer, or in OBS add a **Media Source** with `http://melodee.local:8090/stream.mjpg` as its input. The row shows **READY** or **LIVE** and the address. On firmware 1.3.0.12 the MPC is a USB camera, as before. See [Over the network](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/settings.md#over-the-network-firmware-14).
- **Sample Plugin SDK.** The formats for a plug-in's own screen, companion screens and page files now have their own MIT repository, [sample-plugin-sdk](https://github.com/keremimo/sample-plugin-sdk): the headers, a host library other apps on the MPC Sample can use, Screen Example, and a preview tool that draws a screen on a Mac or Linux computer. Melodee loads plug-ins and screens built against the SDK (`sample.screen/1`, `sampleScreen`, `sample_companion_entry`) and those built against Melodee's earlier header. Page files can be named `sample-pages.json` as well as `melodee-pages.json`. Plug-ins and screens you have work as before.

### Faster

- **The Expansions folder lists at once.** Each expansion's maker, program counts and cover fill in after.
- **Folders of MPC 3 kits list sooner.** Melodee reads only the start of each `.xty` or `.xtd` kit, and does not open files that are not MPC programs.

### Fixed

- **Firmware 1.4: a moving play head no longer tears** on the screen.
- **Firmware 1.4 with Developer Mode: the USB-C network and melodee.local stay up.** They were lost when Melodee set up its USB audio. melodee.local also answers when the MPC gets its network address after Melodee has started.
- **MPC Sample projects from firmware 1.4: Note On pads.** A pad on Note On in the stock app opens with **NOTE ON** on. It opened as a one-shot pad.
- **MPC Sample projects keep more.** A project opened in Melodee keeps its pads' **PAD LINK** and **OFFSET**, and notes recorded with 16 Levels Tune play at their tuned pitch.
- **Fine Tune past ±50 cents.** A pad from an MPC Sample project with Fine Tune past ±50 cents (the stock app goes to ±90) keeps its tuning, also through saves. It was cut to ±50. **FINE** still turns within ±50.
- **Presets in `.xpl` files** with the plug-in's ID written as a decimal number, as inMusic's MPC plug-in SDK writes them, show only for their own plug-in. They showed for every plug-in.

## 0.10.8 (2026-11-30)

### New

- **Expansion covers.** In `Samples/Expansions` the sample browser shows one expansion at a time: its cover, its name, its maker, and how many kits (pads icon) and keygroups (keyboard icon) it holds. Turn the encoder to go through them and push it to open one; an expansion without a picture shows its initials. Inside an expansion, a band of its cover runs over the list. With the cursor on an `.xpn`, a sheet under its row shows its cover, name, maker, programs and size before you install it. The cover also shows on **LOAD KIT**, beside a keygroup's facts on **ZONES**, and on the rows of **STARRED** and **RECENT**. Covers come from the picture an expansion's `Expansion.xml` names, any picture at its top, a picture named `cover`, `folder` or `artwork` in any folder, or a DecentSampler preset's background. See [Expansions and covers](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/kits-and-sampling.md#expansions-and-covers).
- **Keygroups first on a keygroup track.** On a **KEYGROUP** track the browser lists the expansions that hold keygroups first, and in a folder keygroup programs before kits. On any other track kits come first. Melodee reads each program to tell a kit from a keygroup.
- **Screensaver art.** Settings > **SCREEN** > **Screensaver art**: **Logo**, or **Cover**, the cover of the selected track's kit or keygroup. A track without a cover shows the logo. See [Screensaver](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/settings.md#screensaver).
- **Recall length.** Settings > **SAMPLING** > **Recall length**: 25 s, 1, 2 or 4 min, how far back Audio Recall reaches. A longer buffer takes more memory (4 minutes at 48 kHz: about 92 MB), and a new length starts the buffer empty. With **Resample** as the Input Config source, the buffer keeps the mix while you monitor an input through an audio track, a loop or a MIDI track's **AUDIO** input. See [Audio Recall and Resample](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/kits-and-sampling.md#audio-recall-and-resample).
- **Chop: slices into any bank.** On the **TO PADS** sheet, **PAD BANK** (**SHIFT** + **PAD BANK** for the bank before) picks the bank the slices start in; the sheet shows the first empty pad from there, such as **from C01**. Filled pads are skipped. With no empty pad from that bank on, the sheet says so and stays open. See [Slices on pads](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/kits-and-sampling.md#slices-on-pads).
- **Chop: B2 PREVIEW.** **B2** (**PREVIEW**) turns off hearing a cut after you move it; the choice is kept. On Auto, **B2** stays **CLEAN**. See [Chop](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/kits-and-sampling.md#chop).
- **The mixer names the selected channel** (#88). Its name shows in its colour next to **SELECT**. A pad on an empty track only selects it there; push the encoder for its new track cards. See [The mixer](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/mixer-and-effects.md#the-mixer).

### Faster

- **MPC 3 expansions open sooner.** A folder of `.xty` programs opens about 4 seconds sooner, and the browser no longer reads them again while you stay in the folder.

### Fixed

- **Long names show in full in the browser.** File and folder names were cut after 26 characters.
- **A long folder name no longer runs into the track number** at the top of the browser. The pad it loads onto, then the folder's item count, make room for it.

## 0.10.7 (2026-11-29)

### Fixed

- **Pad pressure records.** With **SEQ RECORD** on, pad pressure on a plug-in or MIDI track is recorded into the pattern and played back. Each note gets its own **PRESSURE** lane on Motion (**PRESSURE C4**), which goes back to none when you let go of the pad. Pressure from a MIDI keyboard records the same way. A MIDI track sends it out as its **PRESSURE** setting says. Kits record no pressure lane: there pressure sets Note Repeat's velocity and Pad FX depth, which the repeats and the punches keep. A project with pressure lanes opened in 0.10.6 or earlier keeps them but does not play them. See [The pattern editors](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/sequencing.md#the-pattern-editors).

## 0.10.6 (2026-11-29)

### New

- **Draw Motion by hand.** On Motion, **SHIFT** + **B3** (**DRAW**) turns draw mode on or off; the header shows **DRAW** and where the cursor is. Turn the encoder to move the cursor a step of **Q** at a time, and push it to add a point on the lane in hand. The lane goes in a straight line from each point to the next, and before the first point it holds that point's value. With **SEQ RECORD** off, the lane's knob sets the point's value (so does the fader when it follows that knob), **SHIFT** + encoder moves the point, a push on a point switches it between a line and a step that holds, and **ERASE** takes it out. To start a new lane, turn its parameter on any page first: Motion lists it while drawing. Points recorded with **SEQ RECORD** hold as before. A project with drawn lines opened in 0.10.5 or earlier plays each drawn point as a step that holds. See [The pattern editors](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/sequencing.md#the-pattern-editors). Contributed by Maarten O. (@mo-66-gh) in #58 and keremimo/ellic-core#2.

### Fixed

- **The fader follows Motion's knobs again.** Since 0.10.5, turning **K1**–**K3** on Motion left the fader where it was. It moves onto that knob's lane again, as on other pages.
- **Messages in the header show in full.** A long message was cut short. The transport and tempo now make room for it, and it wraps onto up to three lines.

## 0.10.5 (2026-11-29)

### New

- **Save several banks in one file.** In the sample browser, **SHIFT** + **SAMPLE SELECT** opens **SAVE BANK** with the bank in view picked. Push a bank's card to add it or leave it out, or use **WHOLE KIT** for every filled bank, then push **SAVE** and name the file. A kit with one filled bank goes straight to the name. Push the encoder on a file of several banks and **LOAD KIT** opens, each bank going into the bank it was saved from. Earlier versions load the first bank of such a file. See [Banks](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/kits-and-sampling.md#banks).
- **Motion lists every lane.** Motion now shows every lane of the pattern that holds recorded movement, one row each with its name and line, so a movement recorded by accident is easy to find. Before, it showed three lanes and left the rest out. The header shows how many lanes there are; seven rows show at a time and the list scrolls past that. **K1**–**K3** are the lane in hand and the two beside it in its group of three, marked in their knob colours. **−** / **+** step through the lanes, a knob turn takes its lane, and on a kit a pad takes its first lane; pads with Motion are lit, the pad of the lane in hand white. A lane left from an effect that has since been removed is listed by its slot (**FX 2 PARAM 1**). Lanes no longer appear for knobs that hold no movement, so an empty pattern shows **No motion**. See [The pattern editors](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/sequencing.md#the-pattern-editors).
- **Erase Motion.** On Motion, turn the encoder to walk through the points of the lane in hand; the header shows where the point under the cursor is and its value, and **ERASE** takes it out. Hold **ERASE** while the pattern plays to erase the lane in hand's points as the playhead passes them. **ERASE** + **K1**–**K3** erases that lane at once, without a question. Each is one undo. See [The pattern editors](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/sequencing.md#the-pattern-editors).
- **Fader lock.** On the Fader page (**SHIFT** + **Pad 9**), **B1** (**LOCK**) locks the fader to the volume of the last pad you played, on every page except the mixer, where it still controls the selected channel's level. On a track without pads it controls the track level. Fader lock is also in Settings > **KNOBS**. See [Fader](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/mixer-and-effects.md#fader).

### Fixed

- **A song clip cut short stops its sounds** (#85). When a clip ends part way through its pattern, its one-shot samples and held notes stop at its end instead of playing on into the next clip. A clip that plays its whole pattern lets them ring out, and a muted clip after it stops them. See [Song](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/song.md).

## 0.10.4 (2026-11-28)

### Changed: read this first

- **Mute quantize is its own setting** (#40). Settings > **SEQ** > **Mute quantize** (on or off) decides whether a mute or solo waits for the next step of the pattern's **Q** while a pattern plays. **Rec Quantize** (**SHIFT** + **Pad 10**) only places recorded notes now. After the update, **Mute quantize** starts as **Rec Quantize** was set. See [Mute and solo](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/basics.md#mute-and-solo).

### New

- **Flatten a pad.** On a kit, **SHIFT** + **B1** (**FLATTEN**) on the pad's own chain page plays the last pad hit once at full velocity and saves the sound as a new sample in `Samples/Flattened`, with its layers, tune, warp, envelopes, filter, Cloud and its own effects. The new sample goes on the same pad and the chain is emptied, which frees its four slots and the CPU they took. Volume, pan, sends and output stay as they were. A looping pad keeps looping. **SHIFT** + **B1** again cancels; undo puts the pad back. See [Flatten a pad](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/mixer-and-effects.md#flatten-a-pad).

## 0.10.3 (2026-11-28)

### New

- **Plug-ins reload by themselves.** Copy a new build of a plug-in over its file on the card (from the web page, over card access, or any other way) and a moment after the copy ends Melodee opens it again on every track that uses it, with the sound it had. The header shows **Reloaded** and the plug-in's name. Melodee looks only at the plug-in's own file: after changing the folders beside it, pick it again with **SAMPLE SELECT**. See [Plug-ins](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/plug-ins.md#what-runs).
- **For plug-in makers: CLAP `request_restart`.** A CLAP plug-in that calls it is opened again with its state, from a fresh copy of its library, so it reads the files beside it again. [Melodee Modules](https://github.com/keremimo/melodee-modules) uses it to pick up module and SysEx files added to its folders.

### Fixed

- **A MIDI keyboard on 16 Levels plays an instrument pad with its TUNE** (#43). C4 (key 60) plays the pad as its pads play it. In **Zones** the keyboard plays the instrument at its real pitch, as the pads do. See [Sampled instruments](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/kits-and-sampling.md#sampled-instruments).

## 0.10.2 (2026-11-28)

### New

- **Sequence colour from the Menu.** On Sequences, hold the encoder to open the Menu and push **COLOUR** (on Patterns: **SEQUENCE COLOUR**). The pads light in the 16 colours. Press a pad or turn the encoder to pick one for the sequence in hand. **B3** (**DONE**) keeps it as one undo step, **B1** (**BACK**) keeps the colour it had, **B2** (**NONE**) takes the colour away. See [Sequences page](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/sequencing.md#sequences-page).

### Licence

- **NOTICE**: Melodee's additional terms under section 7 of the AGPL: author attribution, origin, and the names and logos. It is in the repository and in the zip's `licenses` folder. Each source file of Melodee's own carries its copyright line.

## 0.10.1 (2026-11-28)

### Fixed

- **USB-C audio from a computer or phone at 44.1 kHz** (#74). With the MPC at 44.1 kHz, part of what a Mac or an iPhone played into the MPC could arrive as short bursts of silence: in a take, on a sampled pad and while monitoring, on some starts and not others. Melodee now starts its USB-C stream back to the computer as soon as the computer starts playing, so the computer keeps time with the MPC from the start.

### New

- **Record into the song on an audio track.** On Song, select an audio track's lane, move the cursor to the bar to start on, press **SEQ RECORD**, then **PLAY**. The track's input records into a new clip at the cursor, which grows a bar at a time. **SEQ RECORD** again or **STOP** ends it. **SHIFT** + **−** takes back the clip and the take together. See [Record into the song](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/song.md#audio-tracks).

## 0.10.0 (2026-11-27)

Back up `Melodee/Projects` before you update. In 0.9.1 and earlier, a track colour you picked shows as the colour of the track's place, and a pad whose layers follow a CC plays as **Random hold**.

### Changed: read this first

- **Mutes land on the grid** (#40). While a pattern plays with **Rec Quantize** on (**SHIFT** + **Pad 10**, on by default), a mute or solo waits for the next step of the pattern's **Q**. The pad blinks until then. Press it again before that to call it off. Turn **Rec Quantize** off for mutes at once.
- **SFZ regions follow their controller** (#66). Regions chosen by a controller (`locc`, `hicc`), such as a hi-hat's on CC 4, now switch as the controller moves. Before, only the region at the controller's starting value played. Regions started by a controller move (`on_locc`) are left out.
- **ERASE on Song with a loop range** takes the range's bars out (see Song below). Turn the loop off to delete one clip.
- **Song's patterns are named A1 to H16**, as on the pads, and **K2** steps through the track's patterns that hold notes and the next empty one.
- **A plug-in with its own screen opens on PANEL**, the first page under **B1**.
- **Time Correct's B2 is GROOVE.** Hold **B2** and press a pad to take the groove from that pattern (**PAD BANK** for the next bank, **−** / **+** for another track's patterns). **ALL** moved to **SHIFT** + **B2**. The pads play the track's sounds.

### New

#### Sequencer

- **SEQ + pad for sequences** (#50): in Settings > **SEQ**, set **Seq + pad** to **Sequences**. **SEQ** + pad then launches a sequence and **SEQ** + **SHIFT** + pad a pattern.
- **Time Correct APPLY** (#55): **B1** (**APPLY**) moves the notes to where Time Correct plays them, with the velocities you hear, and sets Time Correct back to off. Roll and Step Edit then show the notes on the grid. One undo step.

#### Song (#60)

- **All tracks**: **PAD BANK** shows the 16 tracks at once. Press it again for the selected track's lanes.
- **Loop range**: press **LOOP** at the first bar, move the cursor and press **LOOP** at the last bar, over clips or empty time. Press it twice on a clip without moving to loop that clip. With a loop on, a press turns it off.
- **Copy, paste and take out sections**: with a loop range, **SHIFT** + **ERASE** copies its bars, and Push pastes them at the cursor. What is there moves on to make room; push again for another copy after it. **ERASE** takes the range's bars out and closes the gap. With all tracks shown, this works on every track and moves markers and tempo points too.

#### Kits and instruments

- **Layers chosen by a MIDI CC** (#66): on **LAYERS**, **SHIFT** + **K1** past **Random hold** is **CC 1** to **CC 127**. **K2** / **K3** set the controller values that play each layer, for a hi-hat pedal on CC 4: closed, quarter, half and open. With **SEQ RECORD** on, the controller is recorded as a **CC** lane on Motion.
- **MPC 3 drum kits** (#62): `.xtd` kits from MPC 3 expansions show in the browser with a pads icon and load with **LOAD KIT**, their shared samples and slices included.
- **Track colour** (#69): on the mixer, hold the encoder for the Menu and push **TRACK COLOUR**. The pads light in the 16 colours: press one, or turn the encoder. **B3** (**DONE**) keeps it, **B1** (**BACK**) goes back, **B2** (**DEFAULT**) gives the track the colour of its place. The track's patterns, Song clips, pads and fader light take it.
- **Progression folders** (#65): 16 Levels **FILE** shows the progressions one folder at a time. **B3** (**OPEN**) or Push opens a folder, **B1** (**BACK**) goes up. Subfolders of `Melodee/Progressions` and `Progressions` are read four deep.
- **Preview level** (#39): in the sample browser, the fader sets the preview level, also of the file playing. Melodee keeps it when you restart.

#### MIDI

- **Start and stop from a foot pedal** (#7): in MIDI Config, learn a pedal as **Remote play CC**. A press plays, the next stops. **Remote record CC** does what **SEQ RECORD** does.
- **Program changes to plug-ins**: **Receive program change** set to **Plug-in** loads that preset into the plug-in of the track the message reaches, with Bank Select for more than 128. **Send program change** sends a preset you pick on a plug-in track to the track's MIDI channel.
- **Remote preset CC**: learn a controller knob to step the selected track's presets. Push on a Remote CC row learns it.

#### Screen

- **Screensaver** (#49): in Settings > **SCREEN**, after 1, 2, 5, 10 or 30 minutes at rest, the Melodee logo bounces around the screen and the backlight dims. Off by default.

### Fixed

- **A project from another card** (#72): a project, bank or settings file copied to a new card finds its samples and plug-ins at the same place on the new card.
- **MIDI clock tempo**: the tempo shown and played no longer flickers between two values while following MIDI clock. Changing the tempo while the clock leads shows **Tempo locked to MIDI sync**.
- **MIDI Learn**: a knob learned after a wait that ran out is no longer taken early, and a control just learned does nothing until it rests.
- **Time Correct** draws each note where it plays, with the groove and humanize too. **SWING** shows dim at 0 % strength, where it does nothing, and **ERASE** + a knob sets a value back to its default. **−** / **+** step the pattern. Before, the groove row read 1–16 in every bank and **PAD BANK** did nothing on the page.
- **Song**: played from a bar after the loop range, the song plays on to its end and stops. A Song clip longer than 128 bars keeps its length when the project opens again.

## 0.9.1 (2026-11-27)

### Fixed

- **Step Edit's SLICE card.** On a kit step's **SOUND** cards, **K2** (**SLICE**) shows **PAD**, the slice (**5 / 16**) or **RND**. The panel shows the slices of the step's sample with the step's slice lit, and **B2** (**SLICES**) on the sounds shows them numbered. In 0.9.0, **K2** set the slice but its card, the slice edges and **SLICES** stayed blank.

## 0.9.0 (2026-11-26)

Back up `Melodee/Projects` before you update. A project saved in 0.9.0 plays ten times too slow in 0.8.3 and earlier.

### Changed: read this first

- **960 ticks a quarter.** The sequencer counts 960 ticks a quarter note, as the MPC does (96 before). MPC projects import without rounding. Projects from earlier versions load with their timing kept.
- **A fader target you pick stays** (#57). On the Fader page, the target you choose with the encoder is pinned: a plug-in's **FILTER**, **ECHO** and **SPACE** and the knobs of other pages no longer take the fader. **B2** unpins it. **K1**–**K3** on the Fader page still take it.
- **Chop's pads play through the kit pad.** When a kit pad holds the sample, a slice's pad plays the slice through that kit pad, with its tune, envelopes, filter, Warp, Mono/Poly and Pad FX, as its recorded hits do. Taps overlap.

### New

#### Sequencer

- **Track speed** (#67): ×1/64, ×1/32, ×1/16, ×1/8, ×¼, ×½, ×¾, ×1, ×1½, ×2 or ×4. On Patterns, **SHIFT** + **K3** (**SPEED**). At ×1/64 one bar of the pattern lasts 64 bars. See [Track speed](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/tracks.md#track-speed).
- **Track direction** (#67): on Patterns, **SHIFT** + **LOOP** sets **FWD**, **REV** or **RND**. **REV** plays the last step first. **RND** plays every step once a pass, in a new order each pass; the orders are the same each time the pattern plays from the top. The track list shows ▶, ◀ or a die. See [Track direction](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/tracks.md#track-direction).
- **A step's own sound** (#67): on a kit or keygroup track, **B1** on Step Edit has a fourth card set, **SOUND**.
  - **K1** (**SOUND**): any sample on a kit or keygroup pad of the project. The step plays it through its own pad.
  - **K2** (**SLICE**): a slice of the sample's chop, or **RND**.
  - **K3** (**PLAY**): **FWD**, **REV** or **RND**.
  - Hold a step and press **SAMPLE SELECT** to pick the sound on the pads. **ERASE** + knob sets a card back to **PAD**.
  - See [The pattern editors](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/sequencing.md#the-pattern-editors).
- **Pattern lengths** (#52): **K1** on Patterns sets 1 to 16 bars one bar at a time, then 24, 32, 48, 64, 96 and 128 bars.
- **Up to 128 bars:** Looper lengths 32, 64 and 128 bars; Sample Record's length 24 to 128 bars; a song clip 1 to 128 bars. A loop longer than 64 s gets memory made for it: the first press says *making memory, press again*.

#### Samples

- **Trim before loading.** In the sample browser, turn **K2** (**START**) or **K3** (**END**) to open the trim view: the whole sample and a closer view. The encoder moves the point in finer steps. Push loads the sample onto the last pad you hit with that start and end; **SHIFT** + pad loads it onto the next empty pad. **ERASE** sets both back. The file on the card is not changed. See [Trim a sample before loading it](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/kits-and-sampling.md#trim-a-sample-before-loading-it).
- **Reverse one slice.** On Chop, **SHIFT** + **LOOP** reverses the slice in hand. A reversed slice shows an arrow. **TO PADS** and the **MPC 3** export lay it as a reversed pad. One undo.

#### File sharing

- While Melodee runs, a computer connected with USB-C can open the card as a network drive. Melodee keeps working and keeps the card.
- On a Mac, choose **Melodee** under **Network** in the Finder sidebar, or **Go** > **Connect to Server** and **smb://melodee.local**. On Windows, open `\\192.168.155.1`. Connect as **Guest** and open **SD Card**.
- On until you turn it off in **SETTINGS** > **AUDIO** > **File sharing**. Needs firmware 1.3.0.12; on firmware 1.4 it does not start.
- See [File sharing](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/projects-and-files.md#file-sharing).

#### Projects

- **SAVE AS with Autosave off** (#63): **SHIFT** + **B1** on the Project page.
- **Undo** keeps the last 512 steps (32 before), up to 64 MB.

### Fixed

- **Decay From Start** (#64): a one shot fades to silence over its decay, whatever its sustain. Sustain is for Note On mode. The Stage picture shows it.
- **Copy a pad to another kit** (#48): **SHIFT** + **ERASE**, the source pad, then hold **PAD BANK** and press the other kit's track pad, then the target pad. The copy came from the new track's own pad before.
- **SAMPLE SELECT on an audio track** (#53) no longer crashes Melodee when sounds of your own are saved.
- **Pad colours** (#69): the sixteen colours light the pads as vivid as the screen draws them. On Stage **COLOUR**, **Kit** (the colour the MPC kit brought) comes back at the end of the list after another colour is picked.

### Faster

- Saving a project goes through the sample slots in use only.
- Kit pads played into submixes take less work on every block.

## 0.8.0 to 0.8.3 (2026-11-24 to 2026-11-25)

### Changed: read this first

- **The mixer replaces Tracks and Sends** (0.8.0). **PAD FX** + **KNOB FX** opens it. Stage's **MIX** and **SENDS** are gone: a track's level, pan and sends are on the mixer, and **B3** on Stage is **FX**. On a kit, **B3** still has **SENDS** for the pads' own sends.
- **The mixer opens on the strips** (0.8.2): every channel of the row side by side. Hold **+** for the selected channel's card, hold **−** to go back. **−** / **+** act when you let go.
- **Track speed** is on Patterns, **SHIFT** + **K3** (0.8.0). The metronome level is on Tempo.
- **CPU** shows in the Menu's header (0.8.0).
- **Plug-in tracks have no separate Edit page** (0.8.0). Picking a plug-in opens Stage on **EDIT**; **PANEL** is the plug-in's own screen. Hold **SHIFT** on a **B1** page: **B1** (**PLUG-INS**), **B2** (**PRESETS**), **B3** (**TRANSPORT**).
- **Sequences keep track mutes** (0.8.3). Launching a sequence sets its mutes at the next bar (at once when stopped).

### New

- **Mixer** (0.8.0). Every track plays through its effect chain, then its strip: trim, nine-band EQ, compressor, width; then level and pan. **B1** (**SENDS**, then **FX**), **B2** (**EQ**), **B3** (**COMP**). See [The mixer](https://github.com/keremimo/melodee-sample/blob/main/docs/guide/mixer-and-effects.md#the-mixer).
  - **PAD BANK** shows the second row: eight submixes, buses A–D, the input and the master.
  - In mute mode, a pad mutes its channel and **SHIFT** + pad solos it.
  - With **SEQ RECORD** on, level, pan, sends and strip are recorded as Motion lanes.
- **Pad outputs** (0.8.0): a kit pad plays into the kit or into submix 1–8. Kit's Stage **SENDS**, **SHIFT** + **K2** (**OUTPUT**).
- **USB out** (0.8.0): **SETTINGS** > **AUDIO** > **USB out** sends **Tracks** (1–16, mono) or **Submixes** (1–8, stereo) to inputs 3–18.
- **Pad stems** (0.8.0): **STEMS** writes each kit pad the song plays as a WAV of its own, in a folder for each kit, and one WAV for each submix. When one play of the song cannot write them all, it plays again (*Stems: pass 2 of 3*).
- **MPC 3 export** sends each track to the same submix in MPC 3 (0.8.0). **MPC 3** and **LIVE SET** say *mixer settings left out* when the project has settings they cannot carry.
- **Companion screens** (0.8.0): a VST2 plug-in gets a page of its own from a screen folder in `Melodee/Plugin Screens/`. See [Companion screens](https://github.com/keremimo/melodee-sample/blob/main/docs/PLUGIN_COMPANIONS.md).
- **CLAP presets in folders** (0.8.0): a preset location with `/` in its name lists as folders on **PRESETS**.
- **The browsers start at the top of the card** the first time, then where you left them (0.8.0).
- **Firmware 1.4.0.8** (0.8.0).
- **Copy a sequence** (0.8.3): on Sequences, **SHIFT** + **ERASE**, the sequence, then where it goes. Its patterns are copied too.
- **Clear one lock** (0.8.3): hold a step, hold **ERASE** and turn the lock's knob.
- **Plug-in pages** take **MUTE** and **ERASE** taps (0.8.3).

### Fixed

- **MIDI tracks after Play** (#59, 0.8.3): notes play from the first bar after Play, Locate or MTC.
- **Plug-ins at exit** (0.8.3): a CLAP or VST2 plug-in built with a static C++ runtime no longer crashes Melodee when it is unloaded.
- **Echo and reverb tails** (0.8.1): an effect plug-in keeps running for the tail it reports, up to 10 seconds.
- **Presets on a plug-in at rest** (0.8.1): a preset picked for a sleeping CLAP plug-in takes effect at once.
- **A sustain pedal left down** (0.8.1) no longer keeps a plug-in instrument running: All Sound Off (CC 120) and Reset All Controllers (CC 121) lift it.

### Faster

- The screen copies the kits and the pattern overviews only after a change (0.8.1).
- Plug-ins take less work on every block (0.8.1).
- 32-bit VST2 plug-ins: Melodee sleeps until a slow plug-in answers instead of keeping a core busy (0.8.1).
- The controls' lights no longer go through all 8,192 sample slots every 5 ms (0.8.1).
