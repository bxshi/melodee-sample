# Projects and files

Previous: [MIDI and sync](midi-and-sync.md) · [Contents](../GUIDE.md) · Next: [Settings](settings.md)

## The Project page

Press **SHIFT** + **Pad 16**.

![Project](../images/screens/project.png)

- **B1** (**SAVE**): save the project to its file now. A project with no
  file yet reads **SAVE AS**. **SHIFT** + **B1** (**SAVE AS**) saves it
  under a new name; the old file stays as it was. **K3** (**FOLDER**)
  sets the folder it goes into (see [Choose the folder](#choose-the-folder)).
- **B2** (**OPEN**): the list of projects.
- **B3** (**NEW**): start a new project (asks first). The question says
  whether the open project is saved first or its changes are lost.
  **B3** (**NEW**) starts it with no tracks and opens the track types on
  track 1. **B2** (**KIT**) starts it with one of the MPC's factory kits on
  track 1, so the pads play at once. **B1** cancels.

Or turn the encoder to pick one and push it.

### Choose the folder

When you name a project to save it, **K3** (**FOLDER**) sets where it goes:
**Projects** (the top of `Melodee/Projects`), any folder in it, or
**New folder**. It starts on the folder the project list shows. Before you
open the list, it starts on the open project's own folder.

![SAVE AS with the folder on K3](../images/screens/saveas.png)

With **New folder**, **B3** (**SAVE**) asks for the folder's name next, and
saves the project in it. **B1** (**CANCEL**) there saves nothing.

### A name that is taken

When a project in that folder already has the name, Melodee asks:

![SAVE AS asks before it replaces a project](../images/screens/askreplace.png)

- **B1** (**CANCEL**): back to the name, to change it. Nothing is saved.
- **B2** (**KEEP BOTH**): saves with a number after the name (**Song 2**).
- **B3** (**REPLACE**): saves over the other project. Its own samples and
  loops go too, and undo can't bring them back. For the open project's own
  name the key reads **SAVE**.

### Saving

Melodee saves the project in the background, as the stock app does. Three
seconds after you last used a control it writes the project to its file, as
long as nothing plays, records or prints. A new project gets a file of its
own the first time: **Project 1**, **Project 2** and so on.

- The Project page shows **SAVED**, or **UNSAVED** until the next save.
- While the sequencer plays, nothing is saved. Stop, and the save follows.
- An MPC project you open is not saved in the background. Press **B1**
  (**SAVE AS**) to give it a file of its own.
- **B1** (**SAVE**) saves at once, without waiting for the background save.
- With MENU open (**GO**), the **PROJECT** tile has an amber edge and dot
  while the project has unsaved changes.
- The Exit screen saves before it powers off or leaves.
- **NEW** and **LOAD** of another project save the open project first
  (**SAVES FIRST**). A project not saved yet says **CHANGES LOST**, and
  **LOAD** asks first.
- Undo and redo are not saved with the project.
- To keep an earlier state, press **SHIFT** + **B1** (**SAVE AS**) before
  you go on.

If the card can't take the save (it is full, locked or taken out), nothing
is lost:

- The project stays open with its changes and the header stays
  **UNSAVED**. A project with no changes stays saved as it was. A notice says why, such as **Unsaved · card full**, and the
  Project page says it in full.
- The background save tries again every ten seconds.
- **NEW**, **LOAD** and the Exit screen go on only once the project is
  saved. A **SAVE** still on its way is waited for too, even with
  Autosave off, before anything is asked. If the card refuses, **NEW** and
  **LOAD** ask: **B3** leaves without the changes, **B1** stays. On the Exit screen, **POWER OFF** and
  **MPC APP** then say **DISCARDS**: press one again to leave without saving.
- Make room on the card, then press **B1** (**SAVE**).

To save only when you choose, turn **Autosave** off: on the Project page,
press **SHIFT** + **B2** (**AUTOSAVE**). With **SHIFT** held, the key's
light is lit while Autosave is on. The setting is the same for every project.
A project opens on the track and the scene that were selected when it was last
saved. It also opens in the mode you saved it in: **SAMPLE**, or **SEQ** (on
Scenes, or Clips with **Scenes** off). Selecting another track or mode is not
a change that Autosave saves.

With Autosave off:

- **B1** (**SAVE**) is the only way the project gets to its file.
- To go back to what was last saved, open the list, push the open project
  and pick **REVERT** (**TO SAVED**). It asks first: **B3** (**REVERT**)
  goes back, **B1** cancels.
- **NEW**, **LOAD** of another project and the Exit screen don't save.
  While the project has changes they say **DISCARDS** (**LOAD**: **CHANGES
  LOST**), and **LOAD** asks first.

The header shows **UNSAVED** in amber while the project has changes.

A sample's chop is saved in the sample's WAV file, as the MPC saves slices:
the slices, the chop type and the cuts made by hand. The chop comes back
with the sample in any project.

![The project list](../images/screens/projectlist.png)

In the list:

- Turn the encoder to move. **K1** jumps, **K2** sorts.
- Push the encoder or press **B3** to open a folder. **B1** goes back.
  At the top of `Melodee/Projects`, **B1** goes up to the card's own folders,
  so a project or kit anywhere on the card can be loaded. At the card's top,
  **B1** closes the list.
- **B2** switches between the card and the MPC's internal drive
  (**INTERNAL**). The internal drive holds the stock app's projects, its
  **Autosave**, and the factory **Demos** and **Kits**. It is read only:
  its projects have Load and Load kit.
- The list opens on the open project the first time and after you load a
  project, else where you left it. A project not yet saved on the card opens it at the card's top. Each
  drive keeps its own folder and row.
- **SHIFT** + **B2** (**FIND**) finds a project by name (see
  [Find a project](#find-a-project)).
- Push the encoder or press **B3** on a project to open its sheet. Its jobs
  are cards. The open project has Save, Save as new, Rename, Duplicate,
  Move to folder, New folder here, Open at start (a light after the word
  is lit while it opens at start) and Delete. Another
  project has Load and **Load kit** (no clips) first, which loads its
  first kit onto the selected track, with the
  [send effects](kits-and-sampling.md#a-kits-send-effects) its pads use.
- Save (or Load) is picked when the sheet opens. Turn the encoder to pick
  another card and push it. **B1** closes the sheet. Delete asks first:
  **B3** (**DELETE**) deletes the file, **B1** cancels. Undo can't bring
  it back.
- **ERASE** on a project asks to delete it, as Delete does. **SHIFT** +
  **ERASE** duplicates it. In **STARRED** or **RECENT**, **ERASE** takes
  the project off the list and keeps its file.

![A project's sheet](../images/screens/filesheetscroll.png)

![Delete asks first](../images/screens/askdelete.png)

While a project loads, a Loading sheet shows its progress. The audio fades
out and back in.

### Starred and recent projects

The first two rows of `Melodee/Projects`, and of the card's top folder, after
**SD card access**, are **STARRED** and **RECENT**. Each shows how many
projects it holds. Push opens one like a folder; **B1** goes back.

![STARRED and RECENT at the top of the list](../images/screens/projectlisttop.png)

- **STARRED**: the projects you starred. **SHIFT** + **B3** (**STAR**) stars
  the project under the cursor, or takes its star off. The key's light is lit
  on a starred project, and a starred project shows a star in every folder.
- **RECENT**: the last 16 projects you opened or saved, newest first.

A project in another folder shows that folder's name. A project you rename or
move stays on the lists. Melodee keeps them in `Melodee/StarredProjects.txt`
and `Melodee/RecentProjects.txt`.

### Find a project

1. In the list, press **SHIFT** + **B2** (**FIND**).
2. Tap one key for each letter of a part of the name, as on the Name sheet:
   **3** **7** finds Drive home and Night Drive. The letters found are
   underlined in the list, and the list gets shorter as you type. The keys
   find the start of a word. If no word starts with them, three keys or more
   find a part inside a word.
   Names that start with the letters come first. With nothing typed, the
   newest project is first.
3. Turn the encoder, or press pad 1 or 3, to pick one. **FOLDER** shows where it is. **−** and
   **+** move five at a time.
4. Push the encoder or press **B3** (**OPEN**). The project's sheet opens
   with Load first: push again to load it.

![FIND with DR typed](../images/screens/projectfind.png)

On the card, FIND looks in `Melodee/Projects` and in the stock app's
`MPC-Sample/Projects`, in their folders too. On the internal drive it looks
there. **ERASE** deletes a letter, **SHIFT** + **ERASE** all of them, and
**B1** (**CANCEL**) goes back to the list.

## Naming

The Name sheet opens when you save or rename a project, sample, sound, bank,
marker, scene or track.

![The Name sheet](../images/screens/nameproject.png)

- The pads are a phone's keypad: **1** **2** **3** on pads 13–15, **4** **5**
  **6** on pads 9–11, **7** **8** **9** on pads 5–7 and **0** on pad 2. Tap
  each key once for each letter: **3** **7** **8** **6** types Drum. You do
  not wait between taps.
- The word you type is underlined. `1/4` at the right of the name means the
  first of four choices: the words that the same keys make, then the other
  letters of the last key. Pad 3 (**›**) shows the next one, pad 1 (**‹**)
  the one before.
- If no word fits, only the last letter is underlined. Pad 3 changes that
  letter to the next one on its key, with the digit last. Any name can be
  typed this way.
- **0** types a space and ends the word. **1** has the signs `-` `_` `.` `&`
  `'` `(` `)`: tap it, then pad 3 for the next sign.
- Hold a key for its digit. Pad 12 (**123**) switches to digits, one for each
  tap. Press it again (**ABC**) for letters.
- Pad 8 (**T9**) switches T9 off and on. It is bright while T9 is on. With T9
  off, tap a key again to change its letter: **2** is A, **2** **2** is B,
  **2** **2** **2** is C, then 2. For two letters on the same key, wait a
  moment or press pad 3 between them. At other times pads 1 and 3 move the
  cursor. Letters typed this way are never changed to a word. FIND has no
  **T9** pad.
- Pad 16 deletes a letter. Hold it to delete more, then whole words. Delete
  back to a word to change it with pads 1 and 3.
- While a word is underlined, **K1** (**WORD**) chooses from the same words,
  then from longer words that start with it. At other times **K1**
  (**SUGGEST**) chooses a ready name, such as the same name with the next
  number.
- Melodee keeps the words of the names you save and shows them first the next
  time. It also finds the words in the names of your project, tracks, scenes,
  markers and sounds.
- Turn the encoder to move the cursor.
- **K2**, or **SHIFT** + encoder, changes the character under the cursor.
- **ERASE** deletes. **SHIFT** + **ERASE** clears the name.
- **B2** changes the capitals: **Abc** (a capital at the start of each word),
  **ABC** or **abc**. The underlined word changes with it.
- **B3** (**SAVE**) or encoder push saves. **B1** cancels.

## MPC Sample projects

Melodee opens stock MPC Sample projects (`.xpj`), wherever they are on the
card. When the card has the stock app's `MPC-Sample/Projects` folder, the
project list shows it as the **MPC Sample** folder. Press **B2**
(**INTERNAL**) for the projects on the MPC's internal drive, with the
factory demos and kits.

Their sheet has Load and Load kit. Load opens a copy. The stock project is
not changed. **SAVE AS** on the Project page makes a Melodee project
(`.mldp`) with its own copies of the samples (see [A project's
samples](#a-projects-samples)).

- Each Drum track becomes a kit track. Each sequence becomes that numbered
  clip, with its tempo. A sequence's name becomes the scene's name on
  **Scenes** (a default name, such as *Sequence 01*, stays blank).
- Each clip keeps its sequence's time signature. When the sequences have
  different ones, **BPM per clip** is on, and with one global tempo every
  clip has that tempo.
- The song becomes **Song** (see [Song](song.md)):
  - Each step becomes a clip on each track that has notes in its sequence.
    A track with no notes in that sequence gets no clip there.
  - A clip is as long as the sequence times its repeats. The steps follow
    one another from bar 1.
  - Each step has a marker with its sequence's name, or **SCENE** and its
    number.
  - When the sequences have their own tempos, the tempo lane changes the
    tempo where a step's tempo differs from the step before. With one
    global tempo, or **Ignore Tempo** on, the song has no tempo lane.
  - Melodee has one song. When the project has more than one song with
    steps, the first opens. The message after loading says when something
    was left out.
- MPC 3 projects open the same way. Their Keygroup tracks become keygroup
  tracks, and their Audio tracks become audio tracks (see
  [Audio tracks](audio-tracks.md)).
- Carried over: pad regions, tune, volume, pan, play type, mono, mute
  group, envelope, loop, Warp, filter, and pads with several layers.
- Not carried over: Pad FX, insert effects and sends.

## A project's samples

Each save copies the samples the project plays into a folder beside it,
`<name> Samples`, as the stock app does. The project then plays those
copies. Moving, renaming or deleting the sample packs on the card does not
change the project.

- A sample with the name of another one already in the folder is copied as
  `<name> 2`.
- A file already copied is copied again only when the file it came from has
  changed since.
- A sample no pad uses any more is taken out of the folder at the next save.
  After **Trim Sample**, the folder has only the trimmed file. When the
  longer one was in the folder already, it stays until the first save after
  you open the project again, so **UNDO** can bring it back.
- Instruments (`.sfz`, `.xpm`, `.sf2` and the rest) are not copied. They
  name other files of their own, so the project plays them from where they
  are.
- A sample still being written (a recording or a resample) is copied at the
  next save.
- When a sample cannot be copied (the card is full), the message says how
  many. The project is then saved naming the samples where they are.

The folder goes with the project: **Rename**, **Move** and **Duplicate**
take it along, and deleting the project deletes it. A folder of that name
made on a computer is never emptied or deleted.

### Samples moved before

A project saved before it kept copies names its samples where they were.
When such a project opens and a sample is not there, Melodee looks for a
file of the same name on the card:

- The search runs while you work. The message says how many samples were
  found and how many were not.
- Of several files with that name, the one in a folder of the same name
  as before wins (`Packs/Drums/Kick.wav` moved to `User/Drums/Kick.wav`).
- Each found file plays on its pad at once. The next save copies it into
  the project's folder.
- A sample not found stays silent. Put it back on its pad by hand.

## A new card

To move to a new card, copy the folders from the old card to the new one
with the same names, for example `Melodee/Projects`, `Melodee/Samples` and
`Melodee/Plugins`. Projects and bank files then find their samples and
plug-ins at the same place on the new card.

## SD card access

Connect the MPC to a computer to copy files to and from the card, without
taking it out.

1. Connect the MPC to the computer with a USB-C cable.
2. Open the project list (**SHIFT** + **Pad 16**, **B2**) and push the
   encoder on **SD card access** at the top.
3. The card appears on the computer as a drive. Copy your files.
4. Eject the drive on the computer.
5. Press **B1** (**EJECT**). Melodee reads the card again.

Melodee closes its own files on the card first, so audio tracks and frozen
tracks are silent until the card is back. If something else still has a
file open after 5 seconds, the page says **IN USE**. Press **B1** and try
again.

![SD card access](../images/screens/cardaccess.png)

## File sharing

While Melodee runs, a computer connected with USB-C can also open the card
as a network drive. Melodee keeps working and keeps the card.

1. Turn it on in **SETTINGS** > **SYSTEM** > **FILE SHARING**. It is off
   when Melodee is new.
2. Connect the MPC to the computer with a USB-C cable.
3. On a Mac, choose **Melodee** under **Network** in the Finder sidebar,
   or choose **Go** > **Connect to Server** and enter
   **smb://melodee.local**. On Windows, open `\\192.168.155.1` in File
   Explorer.
4. Connect as **Guest**, or enter any name with an empty password.
5. Open **SD Card**. Copy your files.
6. Eject **SD Card** on the computer when you are done.

Anyone on the computer can read and change every file on the card while
file sharing is on. Turn it off when you are done. While the computer has
**SD Card** open, SD card access does not start; eject it on the computer
first. File sharing needs MPC firmware 1.3.0.12; on firmware 1.4 it does
not start.

While the card is mounted on the computer, the pads still play the selected
track, and **PLAY**, **STOP** and **MAIN VOLUME** still work. The other
controls wait. USB audio and USB MIDI keep working. If you press **B1**
before you eject the drive, the page shows **STILL MOUNTED**. Press **B1**
again and Melodee asks whether to eject anyway.

## Files on the card

| Folder | Contents |
| --- | --- |
| `autorun/` | Melodee itself. Do not change it. |
| `Melodee/Samples/` | Your samples. Melodee writes `Recorded/`, `Edits/`, `Banks/`, `Looper/`, `Expansions/`, `Keygroups/` (auto sampled programs) and `Stems/` (a sample's stems) here. |
| `Melodee/Projects/` | Projects (`.mldp`), and each project's `Loops`, `Prints` and `Audio` folders |
| `Melodee/Mixdowns/` | Song mixdowns |
| `Melodee/Stems/` | A song's stems |
| `Melodee/MIDI/` | Exported MIDI files |
| `Melodee/MPC 3/` | MPC 3 projects exported from Song |
| `Melodee/Ableton/` | Ableton Live Sets exported from Song, a folder each |
| `Melodee/Progressions/` | Chord progressions you make |
| `Melodee/Sounds/` | Sounds you save |
| `Melodee/Cache/` | Decoded instrument samples, and long MP3, FLAC, Ogg and AIFF samples as WAV. Safe to delete: Melodee makes them again. |
| `Melodee/Plugins/` | VST3, LV2, CLAP and VST2 plug-ins |
| `Melodee/Plugin Data/` | Plug-in settings and presets |
| `Melodee/iPhone/` | What pairs the MPC with an iPhone for its internet. Delete it to forget every phone. |
| `Melodee/Schwung/` | Schwung modules, their presets and what they save (see [Where modules keep their files](plug-ins.md#where-modules-keep-their-files)) |
| `Melodee/Crashes/` | Crash reports, one file a crash (see [Troubleshooting](exit-and-troubleshooting.md#troubleshooting)) |
| `Melodee/SysEx/` | `.syx` files for MIDI tracks |
| `Melodee/settings` | Melodee's settings |

Melodee makes no other folders at the top of the card. `Samples/` and
`SysEx/` there, where older versions kept them, are still read. Move what
is in `Samples/` into `Melodee/Samples`, and projects find their samples in
the new place.

## The web page

While Melodee runs, connect the MPC to a computer with USB-C and open
**http://melodee.local** (or **http://192.168.155.1**) in a browser. While
a Mac shares its internet with the MPC, only **http://melodee.local** opens
(see [Share your computer's internet](plug-ins.md#share-your-computers-internet)).
It has five tabs:

- **Device**: the version running, the card's free space and the plug-ins
  in `Melodee/Plugins`. Drop a Melodee release zip on **Update** and press
  **Send** (see [Update Melodee](#update-melodee)), or a plug-in's
  `-mpc-sample.zip` on **Plug-ins** and press **Install** (see
  [What runs](plug-ins.md#what-runs)).
- **Files**: the folders on the card. Play audio files in the browser,
  download files, upload files (with **Upload** or by dropping them on the
  list), make folders and delete files or folders. The browser asks before
  it deletes. An upload never replaces a file of the same name. The
  `autorun` folder is not shown.
- **Get more**: Ellic Studio's list of plug-ins and Schwung's catalog of
  modules. Install, update and remove them on the card (see
  [Get more plug-ins](plug-ins.md#get-more-plug-ins) and
  [Schwung modules](plug-ins.md#schwung-modules)).
- **Quickstart** and **Manual**: the quickstart and this guide. They work
  without an internet connection.

Uploads wait while the card is on a computer with SD card access. When
Melodee stops, the MPC's own web page comes back.

### A USB Ethernet adapter

A USB Ethernet adapter puts the MPC on your network and online: **Get
more**, on the MPC and on the web page, downloads without a computer, and any
computer, phone or tablet on the network can open the web page.

1. Put the adapter in a powered USB hub and the hub in the MPC's USB-C
   port. The port gives no power.
2. Connect the adapter to your router with a network cable.
3. In **Settings** > **SYSTEM**, set **USB HOST** to **On**.
4. Wait until **NETWORK** shows an address. Push the encoder on it: the
   page shows the address and a **PIN**.
5. Open **http://melodee.local** or **http://** and that address on a
   device on the same network, and type the PIN.

![NETWORK: the address and the PIN](../images/screens/network.png)

The browser stays signed in until the MPC restarts or you press **B3
NEW PIN**. The PIN is another one at each start. After five wrong PINs no
one can sign in for a minute.

The page is plain HTTP: someone who can read your network's traffic can
read the PIN too. Use the adapter on a network you trust.

While USB HOST is On, USB audio, MIDI and file sharing to a computer are
off. Tried with a Realtek adapter (the `r8152` driver) on
firmware 1.3.

### An iPhone's internet

An iPhone that shares its internet over USB (**Personal Hotspot**) puts the
MPC online without a router or a computer. Downloads use the phone's mobile
data.

1. Put a powered USB hub in the MPC's USB-C port and the iPhone in the hub,
   with its own cable. An iPhone straight in the MPC does not work: the port
   gives no power.
2. In **Settings** > **SYSTEM**, set **USB HOST** to **On**.
3. On the iPhone, open **Settings** > **Personal Hotspot** and turn on
   **Allow Others to Join**.
4. When **NETWORK** shows **Tap Trust on the iPhone**, unlock the phone, tap
   **Trust** and type its passcode. The MPC remembers it: the next time the
   phone connects on its own.
5. Wait until **NETWORK** shows an address.

**Turn on Personal Hotspot** means that step 3 is missing. If you tapped
**Don't Trust**, unplug the phone and plug it in again.

The web page asks for the **PIN** here too, as with a USB Ethernet adapter.
With both in the hub, Melodee shows the adapter's address.

The card remembers the phone, in `Melodee/iPhone`, so you tap **Trust** once.
The files there are keys to the phone: delete the folder before you give the
card to someone else.

## Update Melodee

1. Download the new release zip (`Melodee-MPC-Sample-<version>.zip`).
   Do not unzip it.
2. Copy the zip to the top level of the card, with **SD card access** or
   a card reader. Or send it from a browser: with the MPC connected to the
   computer by USB-C, open **http://melodee.local** (or **http://192.168.155.1**), choose the zip
   under **Update** and press **Send**.
3. When playback is stopped, Melodee asks **Update to <version>?**. Press
   **B3** (**INSTALL**). To keep this version for now, press **B1**
   (**LATER**). Melodee asks again after SD card access or the next time
   it starts.
4. Melodee saves the project, checks the zip, writes it to the card and
   restarts. The header then shows **Updated to <version>**. Melodee
   deletes the zip from the card.

![Update question](../images/screens/updateask.png)

Melodee only offers official releases. A zip that was changed, or that
did not come from Melodee's releases page, is ignored. If the update fails
(for example, the card is full), the screen shows the reason and nothing is
changed. Press **B1** to close it. The previous version stays on the card
in `autorun/melodee.prev`.

Melodee 0.1.0 cannot update this way. To move from 0.1.0, install the new
version by hand, as in [Install](../../README.md#install).

---

Previous: [MIDI and sync](midi-and-sync.md) · [Contents](../GUIDE.md) · Next: [Settings](settings.md)
