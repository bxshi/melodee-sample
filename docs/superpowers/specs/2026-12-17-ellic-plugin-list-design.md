# Get more plug-ins: Ellic Studio's list on the MPC

Approved by Kerem, 2026-12-17 ("Yes, build both"; "I want it to be able to load straight from device like we do for
schwung right now").

## What it is for

Plug-ins from ellicstudio.com, found, installed and loaded on the MPC itself, without taking the card to a computer.

## What the musician sees

- The plug-in picker's main Plugins list ends with **Get more**. Schwung's folder keeps its own.
- It lists what fits the slot the picker was opened for: instruments, or effects. Nothing is listed for a MIDI FX
  slot, so the row is not there.
- GreasyCratez's effects are in a **GreasyCratez** folder in the effects list.
- Keys are GET MORE's: Push reads about a plug-in, B3 INSTALL / UPDATE / LOAD, B2 REMOVE, B1 BACK.
- melodee.local shows the same list, beside Schwung's.
- The song plays on throughout. Nothing loads by itself.

## Goals

- Copies installed by hand or by the website's card installer are recognised, with their version where it is known.
- An update keeps the folders the list says are the user's (`keep`: Melodee Modules' `Modules` and `SysEx`).
- A GreasyCratez effect comes with its panel.
- A copy directly in `Melodee/Plugins` is updated where it is, since projects name a plug-in by its path.

## Non-goals

- The signed `.mmod` set: not in the list.
- Melodee Sample Engines: not in the list (Kerem, 2026-12-17: "we don't need that since we have schwung itself"). The
  website keeps it.
- Plug-ins whose source and licence are not confirmed.
- Any change to how Schwung's modules install.

## Constraints

- Everything is on the card; nothing on the MPC's internal storage. Without a card, Get more says **Needs a card**.
- The audio thread is not touched.
- The card can be lent or pulled at any moment: the old version works, or the new one does. Never half of one.
- A plug-in is code that runs on the MPC. A list whose signature does not verify is not used.
- No 11 px floor broken, no new page structure: GET MORE's page is reused.

## Approaches

1. **A signed list on our site, read by Melodee (picked).** Reuses our catalog, the download code and GET MORE's page.
   Needs an installer for plug-in folders.
2. **A catalog in Schwung's format.** Reuses the whole manager, but its installer takes only Schwung modules
   (`module.json`, its own folders), and our plug-ins are VST2 and CLAP folders.
3. **The browser only.** Least work, but not on the device, which Kerem asked for.

## The list

`https://ellicstudio.com/releases/list/plugins.json`, its Ed25519 signature beside it as `plugins.json.sig`, made with
Melodee's release key. Both are made on Kerem's Mac and committed to the site: the server never has the key.

Each entry: `id`, `name`, `about`, `author`, `type` (`instrument` or `effect`), `group` (empty or `GreasyCratez`),
`version`, `licence`, `url` and `sha256` and `size` of its release zip on GitHub, `card` (bytes unpacked), `folder`
(in `Melodee/Plugins`), `keep`, `needs`, `library` (path, size, SHA-256 of its main library: how an installed
copy is known to be this version), and `panel` (`folder`, and the zip it is in).

The list carries `format` and `serial`. A list with a lower `serial` than the one held is refused, so an old signed
list cannot bring back an old version.

## Installing

1. Download the zip to the card, length and SHA-256 checked as it comes.
2. Unpack into a hidden folder beside the destination. Links, absolute paths, `..` and names exFAT cannot hold are
   refused.
3. Copy the `keep` folders from the old version into the new one.
4. Rename the old folder aside, the new one into place, then remove the old one. At the next start or card, whatever a
   cut left is finished: no folder in place puts the old one back; both there removes the old one.
5. The panel goes to `Melodee/Plugin Screens` the same way, after the effect.

The MPC downloads from GitHub, as it does for Schwung's modules. Nothing about the user or the device is sent.

## Left to the builder

File layout, the state's shape (GET MORE's own is reused), tests' stand-in servers, and how long the list is kept.

## Checks

Host tests on the list, signature, versions, layout and a cut at each step of an install; a GET MORE run through the
real shell as `test_get_more.py` does; the site's tests. Then an install, load, update and remove on the MPC.
