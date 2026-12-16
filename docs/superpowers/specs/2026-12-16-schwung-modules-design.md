# Schwung modules on the MPC Sample: design

2026-12-16. Approach and scope picked by Kerem the same day. Nothing is built.

## Why

Melodee Sample is to become an official target of
[Schwung](https://github.com/charlesvestal/schwung), the module system for
Ableton Move. Its catalog should open on melodee.local as it does on
move.local, and its modules should load in Melodee on the MPC.

## Goals

- A **Modules** tab on melodee.local: Schwung's catalog, loaded as Schwung
  Manager loads it, with install, update and remove.
- Sound generators, audio effects and MIDI effects (149 of the 196 modules on
  2026-12-16) run as track instruments, chain effects and MIDI FX.
- A module's own pages, presets and state work as on melodee-move.
- One copy of the module host, used by melodee-sample and melodee-move.

## Not in this version

- Tools and overtake modules (47). They take over the Move's pads, steps and
  screen. The tab lists them as **Move only**.
- A mark for the MPC in Schwung's catalog. Nothing is agreed with Schwung, so
  Melodee decides by kind and keeps a short list of modules found not to work.
- Schwung's own updates, its boot targets, module services and module web
  pages.
- Schwung's beta channel. Stable releases only.

## It fails if

- anything on the MPC's internal storage is changed. `/data/UserData/schwung`
  may already exist there, left by another app: never written, moved, removed;
- a module's fault in loading stops Melodee or loses a project;
- the audio thread allocates, locks, waits or touches files for a module;
- melodee.local, SSH or file sharing stops answering at 192.168.155.1 because
  the computer shares its internet, where the computer still uses that address;
- melodee-move loses anything it does with modules today.

## What was found

- **move.local.** Schwung Manager runs on the Move and has WiFi. It reads
  `module-catalog.json` (raw.githubusercontent.com) and
  `release-metadata.json` (schwung.dev), keeps both five minutes in memory and
  the last good copy on disk, and shows the copy's age when a fetch fails.
  Install reads the module's `release.json` on its default branch, else takes
  `releases/latest/download/<asset>`, and unpacks the tarball into
  `modules/<kind>/<id>`.
- **The MPC** (firmware 1.3 unit, read on 2026-12-16) has no WiFi. `usb0` is
  192.168.155.1/28 with a DHCP server that offers no router, so it has no
  internet. It does have BusyBox `udhcpc`, systemd-resolved, systemd-timesyncd,
  `libcurl.so.4` and a CA bundle.
- **Browsers** may read the catalog and `release.json` from another site's
  page, but not GitHub's release files, which carry no CORS header.
- **C library.** Schwung builds on Debian bookworm (glibc 2.36). The MPC has
  glibc 2.39 and libstdc++ 6.0.32. Kerem's stock-app plug-in project has run
  Schwung modules on this MPC.
- **melodee-move** hosts sound generators and audio effects through
  melodee-sample's device-neutral plug-in kind. It does not host MIDI effects.

## Approaches

How a module's file reaches the MPC:

1. **The computer shares its internet (picked by Kerem).** The MPC fetches
   everything itself, which is the Move's own way. Each user turns on internet
   sharing once.
2. **A relay** that adds the missing CORS header. One click with nothing to set
   up, but a server to run. Claude's recommendation, not picked.
3. **Download, then drop on the page.** Nothing to host, two steps a module.
   Not picked as the main way. The page still takes a dropped module file, as
   Schwung Manager does.

Where the host code lives: moved into melodee-sample, from which melodee-move
already builds the app. A copy in each repository would drift apart.

## The Modules tab

```
Device   Files   Modules   Quickstart   Manual
┌───────────────────────────────────────────────────────────┐
│ [ Search                ]   Catalog: live          Refresh │
│ All  Synths  Audio FX  MIDI FX  Installed  Updates (2)     │
│ Polysynth  Mono & Bass  FM  Wavetable  ...                 │
├───────────────────────────────────────────────────────────┤
│ Dexed           FM          1.4.0      [ Update ] [Remove] │
│ charlesvestal   Optional .syx banks                        │
│ Omega           Drum Machine 0.6.1     [ Install ]         │
│ Control         Overtake               Move only           │
└───────────────────────────────────────────────────────────┘
```

The sketch shows content, not the look. The look is the page's own (app.css).

- Categories, labels and tags come from the catalog's taxonomy. An unknown
  category shows its own name.
- Offline: the last good catalog with its age, and how to share the computer's
  internet (macOS, Windows, Linux). With no copy yet, only the instructions.
- **Install** installs what `requires_modules` names first. **Remove** is
  refused while an installed module needs it. **Update all** updates every
  module with a newer version.
- A module with `requires` shows its text. Its files go into the module's
  folder through the Files tab.
- A module file (`.tar.gz`) can be dropped on the tab.
- One install at a time, with its progress. Leaving the page does not stop it.

Rules taken from Schwung Manager: `min_host_version` is checked against the
Schwung version Melodee carries; `config.json` and `secrets/` survive an
update; `module.json` takes the release's version; a new version is unpacked
beside the old one and swapped in whole.

Stricter than Schwung Manager: an archive with a path outside its own folder,
a link pointing outside it, or a device file is refused.

## The internet, through the computer

macOS, Windows and Linux each share over an address range of their own and
answer DHCP there. So the MPC asks for a lease on `usb0` beside its own
address:

- Asked when the cable comes up, when the tab needs the internet and has none,
  and every 30 seconds while no computer answers in the MPC's own range. A
  computer that shares its internet may drop the address the MPC gave it, and
  then the page could not open to ask. Nothing is asked while one answers.
- The lease is a second address. 192.168.155.1 and its DHCP server stay.
- Route and DNS are set for this run only (`resolvectl`), and removed when the
  lease ends or Melodee stops.
- melodee.local answers with the address in the asking computer's own range.
- HTTPS goes through the MPC's `libcurl`, opened at run time, certificates
  always checked. A wrong clock is corrected by systemd-timesyncd once there is
  a route; until then the tab says the clock is wrong.

## Where modules live

- On the card: `Melodee/Schwung/modules/<kind>/<id>`, with `presets` and the
  manager's cache beside `modules`.
- Never on internal storage, as Melodee's other plug-ins (Kerem, 2026-12-16).
  Without a card nothing is installed.
- The card is `noexec`, so libraries run from a copy in RAM, with the module's
  data linked to the card, as Melodee's other plug-ins do.
- Modules name `/data/UserData/schwung` in their code, and folders beside it
  (`UserLibrary`, `breakbeat-samples`). Melodee shows its card folder there in a mount namespace of its own, made before its first thread.
  No other program sees it and nothing is written to internal storage. What
  another app left there stays as it is, unseen by Melodee.
- Lending the card to a computer lets go of it as it does today.

## In Melodee

- Modules are listed in the plug-in pickers under **Schwung**, by kind.
- Their pages are drawn by Schwung's own screen code at 128 x 64, shown twice
  as large on the MPC. That code (`shared/`, `shadow/`, its font) ships with
  the release under its MIT licence, pinned to v1.10.0.
- Modules run at 44.1 kHz, converted as Open MPC plug-ins are when the MPC runs
  at 48 or 96 kHz.
- MIDI effects use Schwung's `midi_fx_api_v1`: `process_midi` for each note,
  `tick` once a block. They follow the MIDI FX design's rules: notes off always
  match, clips never change.
- What differs by device (MIDI out, knob lights, input, speech) goes through
  a small interface each product fills in. No `#ifdef`.

## Testing

- A stand-in module of each kind, and a stand-in catalog server, in the build
  image: fetch, stale copy, dependencies, refusals, swap, removal.
- The DHCP lease against a stand-in server in a network namespace.
- Real modules from the catalog, each kind, loaded and played in the build
  image, then on Kerem's MPC. The fetch is tested there through a proxy on the
  Mac, as turning on Internet Sharing is Kerem's to do.
- melodee-move's own build and simulated Move checks after the host moves.

## Left for Kerem

- Turning on Internet Sharing on the Mac once, to check the real thing.
- Listening to modules on the MPC.
- Pushing and releasing.

## As built (2026-12-17)

Where the build differs from the design above. docs/MELODEE.md, "Schwung
modules", describes it as it is.

- No `resolvectl`, and nothing set system-wide for names: libcurl is told
  the lease's name servers (`CURLOPT_DNS_SERVERS`), and programs a module
  starts see them in Melodee's mount namespace alone, in place of
  `/etc/resolv.conf`. The route is added with `ip`, labelled and marked
  (metric 2048, protocol 77), for this run only.
- While a lease is held, the page answers only the computer that shares
  (the lease's router, by its hardware address): others on the network it
  shares to are refused. File sharing and Screen Mirror are not Melodee's
  and answer anyone there.
- The view covers all of `/data/UserData`, a folder in RAM with links,
  not only Schwung's folder: modules name folders beside it. Their data
  folders and files go to `Melodee/Schwung` on the card, and what they keep
  beside Schwung's folder (`UserLibrary` and the like) to
  `Melodee/Schwung/UserData`.
- Schwung's screen code and font are carried in Melodee's binary and
  unpacked into RAM when first wanted; release zips carry Schwung's and
  QuickJS's licences.
- A module's ELF files and scripts are copied into RAM, the rest linked;
  a load that would leave less than 300 MB of memory free is refused
  ("Not enough memory for it").
- The catalog's modules were run in the build image
  (`tools/schwung_check.py`) and on the MPC; three are not offered on the
  MPC, with the reason the tab shows: structor, streamrtsp and airplay
  (`catalog.cpp` `not_working`).
- An archive installed from a file installs alone: what it needs is not
  fetched.
