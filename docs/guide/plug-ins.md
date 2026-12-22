# Plug-ins

Previous: [Kits and sampling](kits-and-sampling.md) · [Contents](../GUIDE.md) · Next: [Instrument and MIDI tracks](instrument-and-midi-tracks.md)

Melodee hosts VST3, LV2, CLAP and VST2 plug-ins, instruments and effects.
CLAP and 64-bit VST2 plug-ins can also be [MIDI FX](#midi-fx-plug-ins).
Melodee also plays [Schwung modules](#schwung-modules), synths and effects
made for Ableton Move.

## What runs

Put plug-ins in `Melodee/Plugins` on the card (the `Plugins` folder inside
the `Melodee` folder at the top level), in any subfolders. Earlier versions
read a `Plugins` folder at the top level of the card: move its contents into
`Melodee/Plugins`. Projects saved with an earlier version find their
plug-ins there.

The plug-in picker opens on `Melodee/Plugins` (the header says
**PLUGINS**), and after that on the folder and row you left it on. Instruments
and effects each remember their own folder, and the MIDI FX list has its own
list. After a restart the picker starts at the top again. Press
**B1** (**BACK**) to go up a folder, as far as the top of the card, to load
a plug-in kept anywhere else on the card. At the top of the card the header
says **CARD** and **B1** reads **CANCEL**.

Melodee loads plug-ins built for the MPC's ARM processor:

- VST3 bundles with a `Contents/aarch64-linux/` build.
- LV2 bundles (`.lv2` folders) built for 64-bit ARM Linux (aarch64).
- CLAP plug-ins (`.clap` files) built for 64-bit ARM Linux (aarch64).
  Surge XT needs its data folder: put `SurgeXTData` (the `resources/data`
  folder of Surge XT's source, for the same version) next to
  `Surge XT.clap`. Without it Surge XT has no presets or wavetables.
- MPC plug-in folders, named `Maker - VST - Name`: the folder of a
  `-mpc-sdk.zip` (Akai's plug-in format, with a `plugin.json`), or an
  [Open MPC](https://open-mpc.github.io) folder (a VST2 `.so` with a
  `plugin-meta.xml`). Melodee opens the 64-bit build when the folder has
  one, else the 32-bit build. The plug-in's data (samples, skins, presets)
  is read from the card. Plug-ins kept in `VST2 Plugins` at the top of the
  card, where MPC Sample 1.4 reads them, load too: press **B1** (**BACK**)
  up to the top of the card and open `VST2 Plugins`.
- VST2 `.so` files for 64-bit ARM (aarch64), or 32-bit ARM (armv7). 32-bit
  plug-ins run in a separate bridge process. If one crashes, only the
  bridge stops.

Most commercial plug-ins have no Linux ARM build. The picker shows plug-ins
that cannot run dimmed, with the reason.

Melodee carries the libraries that plug-ins often need beside their own
files: libsndfile, libsamplerate and FFTW. A plug-in that needs another
library shows **MISSING LIBRARY** when it opens.

The Melodee synths are Open MPC plug-ins:

| Plug-in | Sound |
| --- | --- |
| **Melodee Poly** | Two oscillators with sync and noise, four-pole ladder filter, two envelopes, LFO, poly mod, glide, unison, drift. Eight voices. |
| **Melodee PD** | Phase distortion with eight waveforms, two lines, DCW and DCA envelopes. Eight voices. |
| **Melodee Chip** | Chip voice with ring and sync, pulse width LFO, crush and a multimode filter. Six voices. |

Each has factory presets, pad pressure and its own mod matrix. They are free
downloads: [Melodee Poly](https://github.com/keremimo/mpc-vst-melodee-poly/releases/latest), [Melodee PD](https://github.com/keremimo/mpc-vst-melodee-pd/releases/latest) and
[Melodee Chip](https://github.com/keremimo/mpc-vst-melodee-chip/releases/latest). From each release, download the
`-mpc-sample.zip` and copy it into `Melodee/Plugins`. The next time the plug-in
picker opens, Melodee unzips it, deletes the zip and lists the plug-in folder
(for example `Ellic Studio - VST - Melodee Poly`). A zip that cannot be
unzipped stays, dimmed, with **Won't unzip** (or **Card full** when the
card has no room for it). Zips in other folders on the
card are left as they are. Other MPC plug-in releases install the same
way: copy their `-mpc-sdk.zip` into `Melodee/Plugins`.

To install a plug-in without moving the card, connect the MPC to a computer
with USB-C and open **http://melodee.local** (or **http://192.168.155.1**) while Melodee runs. On
**Device**, drop the `-mpc-sample.zip` on **Plug-ins** and press **Install**. Melodee
unzips it into `Melodee/Plugins` and the header shows **Plug-in installed**.
An open plug-in picker lists it at once.
To remove one, press the delete button on its row under **Installed**.
The same page updates Melodee: drop the release zip on **Update**, press
**Send**, then press **INSTALL** on the MPC. Its **Quickstart** and
**Manual** tabs hold this guide.

A new build of a plug-in a track uses takes over by itself. Copy it over the
old file on the card (from this page, over card access, or any other way)
and a moment after the copy ends Melodee opens it again, with the sound it
had. The header shows the plug-in's name and **RELOADED**. That track is
silent while the plug-in opens. Melodee looks only at the plug-in's own file
(a bundle's library), not at the folders beside it: after changing those,
pick the plug-in again with **SAMPLE SELECT**.

### Get more plug-ins

Melodee downloads plug-ins from Ellic Studio's list: the Melodee synths, MPC
Plaits, Neural Amp Modeler and GreasyCratez's effects with their panels. The
list is signed, and Melodee checks the signature and each download before it
installs anything.

It needs a card in the MPC and the internet, either through the computer (see
[Share your computer's internet](#share-your-computers-internet)), through
[a USB Ethernet adapter](projects-and-files.md#a-usb-ethernet-adapter) or
through [an iPhone](projects-and-files.md#an-iphones-internet).

**On the MPC**, open the plug-in picker for an instrument or an effect slot.
The main list ends with **Get more**. Push the encoder on it: the MPC lists
the plug-ins for that slot. GreasyCratez's effects are in the
**GreasyCratez** folder.

![Get more, with a download in progress](../images/screens/getmore.png)

- Turn the encoder to move through the list. Push it to read about the
  plug-in; push it again to go back.
- **B3** (**INSTALL**) installs the plug-in while the song plays. Its row
  shows how far it is.
- Once the plug-in is installed, **B3** says **LOAD**: it loads the plug-in
  into the slot you opened the picker for.
- **B3** says **UPDATE** when there is another version. Files you added to
  the plug-in's folder stay.
- **B2** (**REMOVE**) removes the plug-in from the card, once you confirm.
  The question says whether files you added stay or go too. They go with a
  plug-in you copied to the card yourself. If the question says they stay
  and the card changes before you confirm, so that they would go, nothing
  is removed: the MPC says **Card changed** or **Not removed**. Press **B2**
  again.
- **B1** (**BACK**) goes back.

**In the browser**, open **http://melodee.local** and click **Get more**,
then **Ellic Studio**. Search, or click **Instruments**, **Effects**,
**GreasyCratez**, **Installed** or **Updates** to narrow the list.
**Install**, **Update** and **Remove** do the same as on the MPC, and
**Update all** installs the updates, except for plug-ins you copied to the
card yourself: click **Update** on each of those. Load the plug-in on the
MPC, from the plug-in picker.

If a row says **Its panel is missing**, the effect works without its own
screen. Click **Install again** to download the panel; on the MPC, push the
encoder on the plug-in and press **B3** (**INSTALL AGAIN**).

**An update of a plug-in in use.** A moment after the update Melodee opens
the plug-in again, with its settings, and the header shows its name and
**RELOADED**. While it opens, a track that plays it is silent, and an effect
lets the sound through unchanged.

**A removed plug-in in use.** The open project goes on playing the plug-in
until it has to open again, for example when you load the project again.
Then its slot stays and shows **NOT INSTALLED**: an instrument is silent, an
effect lets the sound through unchanged. The project keeps the plug-in's
settings. Install the plug-in again and load the project again to have it
back.

Without the internet the list is the one the MPC last read, and says how old
it is.

## Plug-in instruments

1. Select an empty track with **PAD BANK** + pad. Stage shows the
   track types. A new project opens on track 1 with the track types.
2. Turn the encoder to **Plugin** and push it. The plug-in picker opens.
3. Turn the encoder to a plug-in and push to load it.

![The plug-in picker](../images/screens/plugins.png)

The picker tags each plug-in with its format (VST3, LV2, CLAP, VST2, ARMV7,
SCHWUNG) and shows
a keyboard for instruments or sliders for effects. A check marks the plug-in
loaded. A bundle with many plug-ins shows as one row with a count; push to
open it. **K1** jumps through the list.

**ERASE** deletes the plug-in or the folder under the cursor from the card.
Melodee asks first (**B3 DELETE**, **B1 CANCEL**) and undo does not bring it
back. A plug-in the open project uses is not deleted. To remove a plug-in
with its data (Surge XT with its patches), delete its folder. In the MIDI FX
list, **ERASE** on a row with a pin only takes the plug-in off the list (see
[MIDI FX plug-ins](#midi-fx-plug-ins)).

**Stopped Melodee** on a row: Melodee stopped while the picker looked at that
plug-in. The picker does not open it by itself again. Push still loads it. If
it opens, the row shows as before.

![A bundle of plug-ins, opened](../images/screens/pluginsbundle.png)

To change a track's plug-in, press **SAMPLE SELECT** on the track.

On Stage's **PRESETS** page, **K1**–**K3** are **FILTER**, **ECHO** and
**SPACE** on every plug-in (see
[Stage on a plug-in track](instrument-and-midi-tracks.md#stage-on-a-plug-in-track)).

**EDIT**: once you pick a plug-in, Stage opens on **EDIT**, the last page
under **B1**. A plug-in that draws its own screen shows it on **PANEL**, the
first page under **B1**, and Stage moves there as soon as the plug-in is open
(see [A plug-in's own screen](#a-plug-ins-own-screen)).

![EDIT: a plug-in's parameters](../images/screens/pluginedit.png)

- The page shows the plug-in's parameters in rows of three, each over its
  pot: **K1**, **K2**, **K3**. The row the pots turn is raised, in their
  colours. A pot that has not reached its parameter's value yet shows faint,
  with a white dot where the pot is.
- The plug-in's parameters come in pages, named at the top left; the dots
  at the right show which page is open. The pages are the plug-in's own (an
  Open MPC plug-in's skin tabs, a CLAP plug-in's pages), then its groups of
  parameters.
- Turn the encoder to move to the next row of three. Press **−** / **+** to
  go to the page before or after.
- A page with an envelope (attack, decay, sustain, release) or a filter
  (cutoff and resonance) draws it above the row.
- A page file sets the pages by hand: which parameters, their order, shorter
  names and a picture. Put it in `Melodee/Plugin Pages/` on the card; some
  plug-ins bring their own, and Melodee has one for Neural Amp Modeler. The
  format is in [Plug-in page files](../PLUGIN_PAGES.md).
- A page file can bring a skin: the maker's own art for the page, with its
  knobs and sliders turning with the values. On the controls **K1**–**K3**
  turn, a white dot shows where a pot sits until it reaches the value.
  Settings > SCREEN > **Plug-in screens** turns skins and plug-ins' own
  screens off for every plug-in.
- **SHIFT** + encoder steps the parameter turned last by one of its own
  values.
- **ERASE** + a pot sets its parameter back to the plug-in's default.
- Hold **SHIFT** on **PRESETS**, **PANEL** or **EDIT** for the plug-in's
  own keys. **SHIFT** + **B1** (**PLUG-INS**) opens the picker, as **SAMPLE
  SELECT** does. **SHIFT** + **B2** (**PRESETS**) opens the plug-in's
  presets, when it has some. Picking another plug-in in the picker replaces
  the one in use at once, on a track or an effect slot. **SHIFT** + **−**
  (undo) brings the old one back with its settings.
- Every plug-in hears Melodee's Play and Stop, the tempo and the place in
  the song, so its own sequencer plays only while Melodee plays.
  **SHIFT** + **B3** (**TRANSPORT**) sets whether the plug-in hears Play and
  Stop. Its light is on by default. Turn it off for a plug-in with its own sequencer
  or arpeggiator, so that only the track's notes play it. It still follows
  the tempo.

**Presets**: turn the encoder to a preset and push to load it. The page
stays open, so you can play each preset in turn. **K1**–**K3** still set
the three parameters shown on **EDIT**. **B1** goes back. Push the encoder on
Stage's **PRESETS** page, or press **SHIFT** + **B2**, to open the same list.
Each preset load is one undo step: **SHIFT** + **−** (undo) brings back the
sound before it, edits made by hand included, after the plug-in opens again.

![Plug-in presets](../images/screens/pluginpresets.png)

A plug-in that keeps its presets in folders (most CLAP plug-ins) lists the
folders first, each with the number of presets in it. Push to open a
folder; **B1** goes back out. A check marks the preset loaded and the
folder it is in. The list opens in the folder of the preset picked last.

![Presets in folders](../images/screens/pluginpresetfolders.png)

LV2 plug-ins list their presets too. An MPC plug-in folder's own preset
files (the `.xpl` files in its `Presets` folder) list after the plug-in's
programs, in a **Presets** folder, or at the top when the plug-in has no
programs of its own. A preset file with the same name as one of the
plug-in's programs is not listed twice. A CLAP plug-in's presets, and an
MPC plug-in's preset files, show a moment
after it loads; until then the page says **LOOKING**. The first time,
Melodee reads every preset file, which takes a while for a plug-in with
thousands. It keeps what it read in `Melodee/Plugin Data/.cache`, so later
it reads only new or changed files.

The project saves each plug-in's state, so presets and edits come back when
you load the project.

## Drum machine plug-ins

A drum machine plug-in that names its voices (for example Open MPC drum
machines) sets its track's pads to **Drums**: pad 1 of bank A plays note 36,
the drum rack layout of the MPC and most DAWs. Each pad shows the voice it
plays. For any other drum plug-in, set **K3** to Drums on **Keys**.

![Keys with the Drums layout](../images/screens/keysdrums.png)

## Plug-in effects

On an effect chain (see [Effect chains](mixer-and-effects.md#effect-chains)), open the effect
picker and choose the last family, **Plug-ins**. Track, submix, bus, input, master and
loop chains take plug-ins.

![A plug-in effect on a track chain](../images/screens/rackplugin.png)

Push the encoder on a plug-in effect's slot to open its sheet.
**PRESETS** opens its presets, when it has some. **TRANSPORT** works as
**SHIFT** + **B3** on a plug-in track's Stage. A kit pad's own chain and Knob FX take no
plug-ins.

A plug-in effect that draws its own screen draws under the slots instead (see
[A plug-in's own screen](#a-plug-ins-own-screen)).

A loop, an echo or a reverb in a plug-in effect rings on after the song stops.
Press **STOP** again to end it.

![A plug-in effect's sheet](../images/screens/rackpluginsheet.png)

### Sidechain

A plug-in effect with a sidechain input can hear another track or a bus there, for
example a dynamic EQ on track 3 that follows the kick on track 1.

1. Open the plug-in effect's parameters.
2. Turn the wheel past its last row to the page **SIDECHAIN**.
3. Turn **K1**, **KEY**: **Off**, a track 1-16 or a bus A-D.

The key is heard as by a keyed Compressor: a track as it leaves its chain and level, a bus
after its chain. While **KEY** is **Off**, the sidechain input is silent.

| Format | Sidechain input |
| --- | --- |
| CLAP | Its second audio input |
| VST2 effect with four inputs, 32-bit ones too | Inputs 3 and 4 |
| VST3, LV2 | None yet |

## MIDI FX plug-ins

A plug-in can be one of a track's [MIDI FX](instrument-and-midi-tracks.md#midi-fx).
It gets the track's notes and sends on the notes to play. It can change them,
add to them or play notes of its own.

1. On Stage of a kit or a plug-in, keygroup or MIDI track, press **B2** until
   **MIDI FX** shows.
2. Push the encoder on the **+**.
3. Turn the encoder to **Plug-ins** and push. The MIDI FX list opens.
4. Turn the encoder to a plug-in and push to load it. **B1** (**CANCEL**)
   closes the list.

![The MIDI FX list](../images/screens/pluginsmidifx.png)

The list has the plug-ins in `Melodee/Plugins` that say they are MIDI FX. The
first time, Melodee opens the card's plug-ins to find them, which takes about
5 seconds. The rows come in as they are found. Later it opens only new and
changed ones.

**ALL PLUG-INS**, the last row, opens the `Plugins` folder, for a MIDI FX that
is not in the list. One you pick there is added to the list, with a pin.
**ERASE** on a row with a pin takes the plug-in off the list. The file stays on
the card. **ERASE** on a row without a pin deletes the plug-in from the card,
and asks first. A plug-in the project uses is not deleted, and neither is one of
several in a bundle.

CLAP and 64-bit VST2 plug-ins work as MIDI FX. VST3, LV2 and 32-bit VST2
plug-ins do not yet. **ALL PLUG-INS** shows them dimmed.

![A MIDI FX plug-in's own screen under the slots](../images/screens/stagemidifxplugin.png)

A plug-in that draws its own screen draws it under the slots. Any other shows
its parameters, three at a time. Turn the encoder for the next three.

| Control | Action |
| --- | --- |
| **K1**–**K3** | The three parameters on the screen |
| **SHIFT** + **K1**–**K3** | The plug-in's second values, when its screen has some; else the same three |
| Encoder push | The plug-in's full page. Press **B2** to close it. |
| **SHIFT** + encoder push | The sheet: **CHANGE**, **PRESETS** (when the plug-in has some), **BYPASS**, **TRANSPORT**, **MOVE LEFT**, **MOVE RIGHT**, **REMOVE** |
| **MUTE** tap | Plug-in off or on |
| **ERASE** tap | Remove the plug-in from the chain |

On its full page the encoder, its push and **−** / **+** are the plug-in's. On a
Schwung module's full page **SHIFT** + encoder push is the module's too: open
the sheet from the MIDI FX page. A page can also take **MUTE** and **ERASE**
taps and light the pads (a kit's pads keep their own lights). The pads still
play the track. A plug-in with no screen of its own shows its parameter pages
there, and push closes the page.

**TRANSPORT** sets whether the plug-in hears Play and Stop, as **SHIFT** +
**B3** does on a plug-in track.

- A plug-in can play notes of its own, also while Melodee is stopped.
  Stop ends the notes that sound; a plug-in that does not follow Stop can
  start new ones after it. **BYPASS**, **REMOVE** or muting the track silences
  them.
- On a kit a plug-in plays the pads (see
  [MIDI FX on kits](instrument-and-midi-tracks.md#midi-fx-on-kits)).
- On a MIDI track with a − **DELAY**, a plug-in's own notes can go out less
  early than the clip's.
- A plug-in that sends no notes silences the track. An instrument or an audio
  effect picked from **ALL PLUG-INS** does this.
- A plug-in that is not on the card, or does not open, lets the notes through
  unchanged. The project keeps its settings.
- A MIDI FX plug-in runs at Melodee's sample rate. An MPC plug-in that counts
  its own time at 44.1 kHz runs fast at 48 or 96 kHz. Set Settings >
  AUDIO > **Sample rate** to 44.1 kHz.

Plug-in makers: [MIDI FX](https://github.com/keremimo/sample-plugin-sdk/blob/main/docs/midi-fx.md)
in the Sample Plugin SDK has three examples: Octaver, Pulse and Drum Euclid,
which plays a kit.

## A plug-in's own screen

Some plug-ins draw their own page on the MPC Sample. Melodee keeps **B1**–**B3**
and draws nothing over the plug-in's knobs: the plug-in shows where a pot sits
until it reaches its value. **K1**–**K3** turn the three parameters it names.
With Knob FX on, **K1**–**K3** stay the plug-in's on its full page and are
Knob FX's again once you leave it.

- **On a plug-in track**: on Stage, **B1** goes **PANEL** (its page),
  **PRESETS**, **EDIT** (Melodee's pages of its parameters). **PANEL** comes
  first: the track opens on the plug-in's own page, presets and all, when
  you pick the plug-in and when you come back to the track. On its page the
  encoder, its push and **−** / **+** are the plug-in's. A page with a list of
  its own (an effect chain inside the plug-in) can take **MUTE** and
  **ERASE** taps too: **MUTE** switches the lit item off or on, **ERASE**
  removes it, and **ERASE** lights while it can. Held with pads, **MUTE**
  still mutes tracks. A plug-in can also light the pads itself, for example
  to show which pads hold a sample; Melodee's own pad jobs (**MUTE** held,
  Pad FX, the **SHIFT** pads) still light as usual.

![PANEL: a plug-in's own page](../images/screens/stagepluginpanel.png)

- **As an effect**: on a chain the plug-in draws everything under the slots,
  with no cards. Push opens its full page; **B3** or **SHIFT** + push goes
  back (on a Schwung module's page, **B3** alone). **SHIFT** + **B3**
  (**OPTIONS**) opens the slot's sheet, as on every effect of a track, submix,
  bus, loop or the master.

![A plug-in effect's own strip](../images/screens/rackpluginscreen.png)

![Push: its full page](../images/screens/rackpluginpanel.png)

- Settings > SCREEN > **Plug-in screens** off: Melodee's own pages for every
  plug-in.

A Schwung module's page (its menus, lists and up to eight knobs) works by the
MPC's own controls, on **PANEL**, on an effect's full page and on a MIDI FX's:

| Control | Action |
| --- | --- |
| Encoder | The next page; in a menu or list, the next row |
| Encoder push | Opens what is under it: a menu, a list, the page's sections |
| **B1** | **BACK** while a menu, a list or the sections are open: up one level. At the top **B1** keeps its own job. |
| **K1**–**K3** | Three of the page's knobs. The cards under the page name them; the pills show which three: 1–3, 4–6, 7–8. A pot picks up a value before it turns it. In a list a pot scrolls it. On a file a pot opens its folder's files, and the one it is on loads a second after the pot rests. |
| **−** / **+** | The three before or after, on a page or on a drawn page opened by the push; past the last, the next page (past the first, the page before). In a menu or list, a row. |
| **SHIFT** + encoder, push, **K1**–**K3** | The module's own **SHIFT** jobs |

A name the page asks for, a search or a preset's name, opens Melodee's naming
screen: **OK** gives the name to the page, **CANCEL** leaves it as it was. A
text the naming screen cannot hold whole (an accented letter, or more than 31
characters) opens the module's own keyboard instead, so it is never cut.
Saving to My Presets still uses the module's own keyboard: the encoder picks a
letter, push types it, **B1** cancels.

Plug-in makers: [Plug-in screens](../PLUGIN_SCREENS.md).

### A screen installed apart from the plug-in

A companion screen gives a VST2 plug-in a page of its own without changing
the plug-in. Install the screen's zip as a plug-in's: on **Plug-ins** at
**http://melodee.local**, or copied into `Melodee/Plugins/`. Melodee puts the
screen's folder in `Melodee/Plugin Screens/` on the card. A zip with both the
plug-in and its screen installs both. You can also copy the folders there
yourself.

- It shows on **PANEL** as a plug-in's own screen does, when the plug-in
  has none of its own.
- Melodee checks that the screen is for that plug-in and that every
  parameter it uses is where it expects. When one is not, Melodee shows its
  own pages and says why in `Melodee/Plugin Screens/problems.txt`.
- A screen that stops working is closed: Melodee's pages come back with a
  notice, and the plug-in plays on.
- Delete the screen's folder to go back to Melodee's pages. Projects never
  need the screen.

Screen makers: [Companion screens](../PLUGIN_COMPANIONS.md).

## Schwung modules

[Schwung](https://github.com/charlesvestal/schwung) is a module system for
Ableton Move. Its synths, audio effects and MIDI effects play in Melodee.
Install them on the MPC itself, from **Get more** in the plug-in picker, or
from the **Get more** tab of the web page, then pick them as you pick a
plug-in.

### Install a module

1. Connect the MPC to your computer with USB-C, and share the computer's
   internet with the MPC (see
   [Share your computer's internet](#share-your-computers-internet)).
2. Open **http://melodee.local** and click **Get more**, then **Schwung**.
   The tab lists Schwung's catalog.
3. Search, or click **Synths**, **Audio FX**, **MIDI FX**, **Installed** or
   **Updates** to narrow the list.
4. Click **Install**. The modules it needs install first.

The MPC installs one module at a time, onto the card, and the tab shows how
far it is. You can close the page meanwhile, and go on playing: installing,
updating and removing modules do not stop the song. Modules install only
while the card is in the MPC, not while SD card access lends it to the
computer.

- **Update** installs a module's newer version, **Update all** every one.
  Files you added to a module's folder stay.
- **Remove** deletes a module's folder from the card, files you added
  included, once you confirm. A module that another installed module needs
  stays: remove that one first. A project open with the module goes on
  playing it until you close the project. Opened again, the project keeps
  the module's slot, silent, with **NOT INSTALLED**: install the module
  again and open the project again to have it back with its settings.
- **Check again** reads the catalog again. Without the internet the tab
  shows the catalog as the MPC last read it, and how old it is.

Modules need the internet to be found and installed, not to play. A module
that uses the internet itself, such as Radio Garden, needs the computer's
internet while it plays.

**Install from a file**, under the list, takes a module's archive
(`.tar.gz` or `.tgz`) you downloaded on the computer: drop it on the page or
click to choose it. The MPC needs no internet for it. The modules it needs
do not come with it: install them too.

### Install from the MPC

The plug-in picker's **Schwung** folder ends with **Get more**, even before
any module is installed. Push the encoder on it: the MPC lists Schwung's
modules for the slot you opened the picker for. A track's instrument lists
synths, an effect slot audio effects, a MIDI FX slot MIDI effects. Modules
already installed are in the list too, and at its end the ones that cannot
run in that slot, such as those that run only on the Move.

- Turn the encoder to move through the list. Push it to read about the
  module: what it does, who made it, its version, and what it needs (files
  of your own, a Python of its own and its size, another module it installs
  first). Turn the encoder to read more; push it again to go back.
- **B3** (**INSTALL**) installs the module. Its row shows how far it is
  (**Downloading 1.3 of 3.4 MB**, then **Installing**). The song plays on.
  Install others meanwhile: they wait their turn (**Queued**). You can leave
  the list too; the header says **Installing** until it is done.
- Once a module is installed, the same key says **LOAD**: it loads the
  module into the slot you opened the picker for. Nothing loads by itself.
- **B3** says **UPDATE** for a module that has a newer version.
- **B2** (**REMOVE**) removes an installed module from the card, once you
  confirm. A module another installed module needs stays: the MPC says which
  one, and you remove that one first. A project playing the module goes on
  as after removing it on the web page.
- **B1** (**BACK**) goes back to the picker.

A module that runs only on the Move, or not on the MPC, is greyed out and
says why when you open it. It has no install key.

Without the internet the list is the catalog as the MPC last read it, and
says how old it is. **INSTALL** then says how the MPC goes online: with the
USB cable in, and your computer sharing its internet (below). **TRY AGAIN**
asks again. With no catalog read yet, the list shows the same steps.

Without a card, **Get more** says **Needs a card**: modules are kept on the
card.

### Share your computer's internet

The MPC has no Wi-Fi: it goes online through the computer it is connected
to by USB-C. Turn sharing on once. The **Get more** tab shows these steps
when the MPC has no internet.

Share to the MPC's USB network alone: not to Wi-Fi as well, and not as a
bridge. Every device on the network you share to could reach the MPC.

**macOS**

1. Open **System Settings**, then **General**, then **Sharing**.
2. Click the **i** next to **Internet Sharing**.
3. Under **Share your connection from**, choose how your Mac is online, such
   as Wi-Fi.
4. Under **To devices using**, turn on only the USB network that appeared
   when you plugged the MPC in.
5. Click **Done**, then turn **Internet Sharing** on.

**Windows**

1. Press Windows+R, type `ncpa.cpl` and press Enter.
2. Right-click the connection your computer is online with, such as Wi-Fi,
   and choose **Properties**.
3. On the **Sharing** tab, tick **Allow other network users to connect
   through this computer's Internet connection**. Do not use **Bridge
   Connections**.
4. If it asks for a **Home networking connection**, choose the USB network
   that appeared when you plugged the MPC in. Click **OK**.

**Linux**

1. Open your network settings and find the wired connection that appeared
   when you plugged the MPC in (`nm-connection-editor` shows it on most
   desktops).
2. In its **IPv4** settings, set the method to **Shared to other
   computers** and save.
3. Turn that connection off and on again, or unplug the cable and plug it
   back in.

The MPC finds the internet within about a minute. **Try again** on the tab
asks at once.

- Your computer's address on the cable changes when sharing starts or
  stops. **http://melodee.local** opens either way, up to about a minute
  after the change. While a Mac shares, **http://192.168.155.1** does not
  open.
- A Mac can be left without an address on the cable when you turn sharing
  off. Melodee then turns the MPC's USB network off and on once, within
  about half a minute, as unplugging the cable would. If melodee.local still
  does not open, see
  [Troubleshooting](exit-and-troubleshooting.md#troubleshooting).
- While your computer shares, the web page answers that computer alone.
  File sharing, and Screen Mirror over the network while it is on, answer
  any device on the network your computer shares to. A device made to copy
  your computer's addresses could still reach the page.

### Play a module

Installed modules are in the plug-in picker's **Schwung** folder, at the
top of **PLUGINS**: **Synths**, **Audio FX** and **MIDI FX**, each while
one of its kind is installed. Their rows say **SCHWUNG**.

- A synth is a track's instrument: pick it as any
  [plug-in instrument](#plug-in-instruments).
- An audio effect goes on an effect chain: open the effect picker's
  **Plug-ins**, then **Schwung** (see [Plug-in effects](#plug-in-effects)).
- A MIDI effect goes in a track's MIDI FX: the MIDI FX list has every one
  installed (see [MIDI FX plug-ins](#midi-fx-plug-ins)). In the plug-in
  picker it is dimmed, with **MIDI FX only**.

Modules draw their own pages, worked with the MPC's controls (see
[A plug-in's own screen](#a-plug-ins-own-screen)). The project keeps each
module's settings. As on any plug-in, undo and motion do not cover a
module's knobs. Synths and audio effects run at 44.1 kHz: at 48 or 96 kHz
Melodee converts them, as it does Open MPC plug-ins. MIDI effects run at
Melodee's own rate.

A module that listens to the input, such as Belt-In or Smack-In, hears the
source you chose on Record (**Mic**, **Rear**, or **USB**, left or right) at
the gain set there (see [Kits and sampling](kits-and-sampling.md)). It does
this only while Settings > AUDIO > **Sample rate** is 44.1 kHz: at 48 or 96 kHz
it hears silence. With **Resample** or a track as the source it hears silence
too, and the effects on the input are not in what it hears.

Big synths made for the Move, such as Helm, Vial and Surge XT, can use most
of the MPC's power: if the sound breaks up, play fewer notes or
[freeze the track](tracks.md#freeze-a-track).

### Webstream

Webstream searches YouTube, SoundCloud, archive.org and Freesound, digs
crates on Discogs, and plays what it finds. It needs Python for every
search and every play, and the MPC has none, so Webstream comes with a
Python of its own: installing it installs that Python too, into its folder
on the card. Its **Details** say what comes with it: about 26 MB more to
download, and about 41 MB on the card. Updating Webstream gets that Python
again; removing Webstream removes it. Melodee prepares it once, as it
installs, so the install takes a little longer than the download. Preparing
it takes about 160 MB of the MPC's memory for a moment, beside the 300 MB
Melodee keeps free; where that is not there, the install stops with **Not
enough memory to prepare its Python**: try again with fewer modules and
plug-ins loaded.

A Webstream installed by an earlier Melodee, or copied onto the card, has
no Python: it loads, but cannot search or play. Its row says so: click
**Install again**.

Webstream needs the computer's internet (see
[Share your computer's internet](#share-your-computers-internet)) while it
searches and plays: it reaches the sites it searches, and, as it installs,
GitHub, where its Python comes from. Installed from a file too, it fetches
its Python, so share the internet first.

Two of its sources need a key of your own, free, typed in the module's
settings: on the **Get more** tab, under **Schwung**, click **Details** on
Webstream's row and type it under **Settings**, then click **Save**. Melodee keeps it on the
card, in Webstream's `secrets` folder, and does not show it again; **Clear**
deletes it. Updating Webstream keeps it. Webstream reads it as it starts,
so a key you save is used from the next time Webstream is loaded.

- **Crate Dig** needs a Discogs token: without one, Discogs refuses its
  searches. Webstream's own help calls it optional, but on the MPC it is
  not. Make one on discogs.com, signed in: **Settings**, **Developers**,
  **Generate new token**. Type it under **Discogs Token**.
- **Freesound** needs an API key. Apply for one, signed in to freesound.org,
  at freesound.org/apiv2/apply, then type it under **FreeSound API Key**.

YouTube, SoundCloud and archive.org need no key.

Webstream is big: as it loads, its programs (ffmpeg, its Python and the
others) are copied into the MPC's memory, about 390 MB. If it shows **Not
enough memory for it**, see
[When a module does not load](#when-a-module-does-not-load).

### Where modules keep their files

Modules, and everything they save, are on the card in `Melodee/Schwung`,
never on the MPC's internal storage. Without a card, nothing installs.

| Folder | Contents |
| --- | --- |
| `Melodee/Schwung/modules/` | The modules, a folder each, in `sound_generators`, `audio_fx` and `midi_fx` |
| `Melodee/Schwung/presets/` | What you save in a module's **My Presets**, a folder a module |
| `Melodee/Schwung/UserData/` | What modules keep beside Schwung on the Move, such as `UserLibrary` |
| `Melodee/Schwung/` | Settings and data modules save, in `config`, `cache` and other folders |

A module that needs files of its own (sound banks, ROM dumps, samples) says
so on its row in the tab, with the folder they go in: its own folder,
`Melodee/Schwung/modules/<kind>/<module>/`. Once it is installed, **Open the
folder in Files** opens that folder on the **Files** tab. Copy the files
there, or with SD card access or file sharing. Modules that read the Move's
User Library find it in `Melodee/Schwung/UserData/UserLibrary`.

### Not on the MPC

- **Move only**: tools and overtake modules take over the Move's pads,
  steps and screen. The tab lists them at the end, under **Move only**, and
  does not install them.
- **Can't run here**: a few modules show this on their row, with the
  reason, for example one that crashes Melodee, needs a part of the Move the
  MPC does not have, or needs a newer Schwung than Melodee carries. The tab
  does not install them. Structor, StreamRTSP and AirPlay are among them.
  The MPC has no Avahi, which AirPlay needs.

### When a module does not load

The picker shows a module that cannot load dimmed, with the reason. A
module that does not open shows **WON'T OPEN** on its page, with the
reason. A slot whose module is no longer on the card shows **NOT INSTALLED**,
on the FX page, the MIDI FX page and the module's own page. **WON'T OPEN** is
for a module that is there but does not open.

- **NOT INSTALLED**: the module's folder is not on the card, for example it
  was removed, or the card is another one. Put it back, or install it again
  (see [Install a module](#install-a-module)), then load the project again.
  The slot keeps its settings meanwhile.

- **Not enough memory for it**: a module is copied into the MPC's memory
  as it loads, and Melodee keeps 300 MB free. Most modules are small; Radio
  Garden takes about 133 MB, Webstream about 390 MB. Remove modules or
  plug-ins the project does not need (a module loaded on two tracks is
  copied once), then pick it again.
- **Needs Schwung's v2 API**: the module is made for an older Schwung. Look
  for a newer version of it.
- **No dsp library**: the module's folder lacks its sound code. Install it
  again.

## Neural Amp Modeler

Melodee's own amp sim is the **Amp sim** effect in the Dirt family. For amp
and pedal captures, the Neural Amp Modeler plug-in can be added on its own.
It plays amp and pedal captures (`.nam` files) with a cab
IR. Its MPC Sample build is a free download:
[Neural Amp Modeler](https://github.com/keremimo/mpc-vst-neural-amp-modeler/releases/latest).
From the release, download `NeuralAmpModeler-<version>-mpc-sample.zip` and
copy it into `Melodee/Plugins`. The next time the plug-in picker opens,
Melodee unzips it into the `Neural Amp Modeler` folder. Put the files it plays in
`Melodee/Plugin Data/Neural Amp Modeler`:

- `Models`: `.nam` captures, in folders if you like.
- `IRs`: cab impulse responses (`.wav`).

Melodee makes both folders the first time the plug-in opens. Files added
later show the next time it opens.

Load it as a plug-in effect on a track chain. Its first row is **Model**,
**Cab** and **Output**; turn **K1** or **K2** to pick a file. The second row
is **Bass**, **Middle** and **Treble**. **Slim** sets the size an A2 capture
plays at: 0 (lite) runs in about a sixth of a block on the MPC, full costs
about four times that. Melodee leaves it as you set it. A cab IR longer than
8192 samples is cut there.

The TONE3000 plug-in plays its amp captures at the size its preset or the
saved project gives, lite or full. Full takes about three times the
processor of lite and can crackle. TONE3000 reads its presets from
`.config/TONE3000/Presets` in `Melodee/Plugin Data`.

## Plugin Data

Plug-ins save their settings and presets in `Melodee/Plugin Data` on the
card, laid out as a Linux home folder. Most use a hidden `.config` folder
there. On a Mac, press Cmd-Shift-. in Finder to show it.

## Latency and sample rate

Melodee compensates for plug-in latency: tracks, buses and sequenced MIDI
out are delayed to line up with the slowest path. MIDI you play goes out at
once. Settings' **AUDIO** page shows
the compensation (**PDC**). Open MPC plug-ins run at 44.1 kHz. At 48 or 96
kHz Melodee converts their audio, so they play in tune at any rate. As MIDI FX
they run at Melodee's own rate (see [MIDI FX plug-ins](#midi-fx-plug-ins)).

---

Previous: [Kits and sampling](kits-and-sampling.md) · [Contents](../GUIDE.md) · Next: [Instrument and MIDI tracks](instrument-and-midi-tracks.md)
