# Sources and attribution

## Project licence

Melodee: Copyright (C) 2026 Kerem Kilic (Ellic Studio), AGPL-3.0-only. The
full text is in `LICENSE`.

## Boot art

The boot animation's two images are not covered by the AGPL, and neither
is licensed with this code:

- The Melodee logo (`src/melodee/ui/boot_logo.cpp`): Copyright (C) 2026
  Kerem Kilic (Ellic Studio), all rights reserved.
- The night city backdrop (`src/melodee/ui/boot_backdrop.cpp`): Copyright
  (C) Yasmine Elsen (https://www.smallcutekitty.net), all rights reserved.
  Made for Kerem Kilic (Ellic Studio), the only one permitted to use it.

A fork may keep both files as they are. No public release of a fork, or of
any other project built from this code (a binary, an SD card zip, an image
or any other download), may contain either one: before releasing, replace
both files with art of the fork's own (`tools/boot_art.py` writes them from
any two 320 x 240 PNGs).

## sample-base

The runtime, drivers, build and install scripts come from sample-base
(https://github.com/keremimo/sample-base), the `base/` submodule, under
AGPL-3.0-only. Its own `THIRD_PARTY.md` lists its sources.

## ellic-core

Melodee's engine, model and shared files come from ellic-core
(https://github.com/keremimo/ellic-core), the `core/` submodule: Copyright
(c) 2026 Kerem Kilic (Ellic Studio), MIT. Its licence is in release zips as
`licenses/ellic-core-LICENSE.txt`; its own `THIRD_PARTY.md` lists its
sources.

## JUCE

JUCE 9.0.5, Raw Material Software Limited, pinned commit
`d60b7a78030661574a615b586d9325ba7a7fa7dd`, used under AGPLv3 (JUCE also
offers a commercial licence). The base's `tools/dependencies.py` fetches it
into ignored `build/deps/JUCE`, whose `LICENSE.md` and `JUCE.spdx.json`
travel with it; release zips include `LICENSE.md`. Its MP3 decoder
(`JUCE_USE_MP3AUDIOFORMAT`, for an MPC expansion's previews) is on: JUCE's
own code, under the same licence; the MP3 patents ran out in 2017.

## Plug-in hosting

- The VST3 SDK, Steinberg Media Technologies GmbH, MIT licence, as bundled
  in JUCE (`juce_audio_processors_headless/format_types/VST3_SDK`); release
  zips include its `LICENSE.txt`.
- The CLAP headers, free-audio/clap 1.2.9, Alexandre Bique and the CLAP
  contributors, MIT licence (`build/deps/clap`, fetched by
  `src/melodee/dependencies.py`); release zips include its `LICENSE`.
- LV2: lilv, serd, sord and sratom (David Robillard) and the LV2 headers,
  ISC licence, as bundled in JUCE
  (`juce_audio_processors_headless/format_types/LV2_SDK`); release zips
  include their `COPYING` files.
- VST2: `src/melodee/plugin/vst2_abi.h` is Melodee's own description of the
  VST 2.4 binary interface, written from its public layout. No Steinberg
  VST2 SDK file is used.
- The GUI-library stubs (`tools/plugin_support/make_stubs.py`) are
  generated: functions returning 0 under the names Debian's libGL, libX11
  and others export. None of those libraries' code is copied.
- Libraries plug-ins use for sound and the MPC lacks
  (`tools/plugin_support/SURVEY.md`): Debian bookworm's aarch64 libsndfile
  (LGPL-2.1+) with libFLAC, libogg, libvorbis, libvorbisenc, libopus
  (BSD-style) and libmp3lame (LGPL-2.0+), libsamplerate (BSD-2-Clause)
  and FFTW 3 (GPL-2+), unchanged, in the same pack;
  their copyright files travel in `licenses/armhf-runtime/` too.
- The 32-bit bridge's runtime: Debian bookworm's armhf loader, glibc
  (LGPL-2.1+), libstdc++ and libgcc_s (GPL-3 with the GCC Runtime Library
  Exception), unchanged, packed into the binary by
  `tools/plugin_support/build.py`. Release zips carry their copyright
  files, the licence texts and the package versions in
  `licenses/armhf-runtime/`; the source is those Debian packages' source.
- Plug-ins themselves are not part of Melodee and none ship with it: each
  is the user's own, under its own licence.

## Schwung's modules

The module host (`src/melodee/schwung/`) runs the sound generators, audio
effects and MIDI effects of Schwung (https://github.com/charlesvestal/schwung,
Charles Vestal and contributors, MIT) as a plug-in kind. It came from
melodee-move, which gives it the Ableton Move as its device.

- Schwung's module ABI (the host table, the v2 plug-in table,
  `move_plugin_init_v2`, the audio and MIDI effect tables, `move_info_t` for
  `schwung_move_info()`) is declared field for field in `schwung_api.h`,
  `module_host.cpp` and the tests' stand-in modules (`tests/schwung/fake_*`),
  from Schwung's `src/host/plugin_api_v1.h`, `audio_fx_api_v2.h`,
  `midi_fx_api_v1.h` and `src/host/move_info.h` (MIT, Copyright (c)
  2025-2026 Charles Vestal): the interface a module is built against.
- How its Signal Chain plays a MIDI effect (each message through
  `process_midi`, Move's clock and transport among them, `tick` once a
  block: `src/modules/chain/dsp/chain_midi.c` and `chain_host.c`) is followed
  in `midi_fx.cpp`. No code is copied.
- How a host outside Schwung serves its modules (a complete host table,
  `schwung_move_info()` exported from the process, create and destroy off
  the audio thread) was learnt from Movy
  (https://github.com/DimaDake/schwung-movy, MIT): its `host/vtable.c`,
  `engine/crates/movy-dsp/src/host_vtable.rs`, `move_info.rs` and
  `docs/module-state-support.md`. No code is copied.
- A module's pages are Schwung's own screen code: its shadow UI's grid host
  and My Presets (`src/shadow/shadow_ui_param_pages.mjs`,
  `shadow_ui_presets.mjs`, `shadow_ui_settings.mjs`) and its shared
  libraries (`src/shared`), run by `host.js` (`schwung_pages.*`).
- Fetched: `src/melodee/dependencies.py` fetches Schwung v1.10.0 (commit
  `753ee1ab6c8b67743eabfe0a6583a5cd707d00aa`, checked against a pinned
  SHA-256) into ignored `build/deps/schwung/`: its `src/shared` and
  `src/shadow`, its `LICENSE`, and its screen font, drawn from Schwung's own
  table of it (`tools/param-pages/font5x7.json`). None of it is tracked here.
- The font: Schwung's `scripts/generate_font.py` says it is adapted from
  oled-font-5x7 (https://github.com/noopkat/oled-font-5x7, Copyright (c)
  2014 Suz Hinton, MIT). Its licence, as the npm package oled-font-5x7 1.0.3
  has it, is kept in `release/licenses/oled-font-5x7-LICENSE.txt`.
- Carried in the binary: on the MPC, Melodee's binary carries those files
  unchanged (`tools/schwung_pack.py`, `src/melodee/schwung/schwung_pack.S`)
  and unpacks them into RAM the first time a module wants them; melodee-move
  reads them from the Schwung installed on the Move. As two of them are
  read, `canvas_page.cpp` puts in three seams of Melodee's own (footers in
  the device's words, a page described as its controller describes it); the
  files stay as they are.
- Adapted: what Schwung's `src/shadow/shadow_ui.js` gives that code (its
  `ctx`, views, input routing, tick and draw order) is adapted from it in
  `host.js`; Schwung's screen, its shapes and font, is `schwung_display.*`,
  adapted from its `src/host/js_display.c`. Both say so at their top, with
  Schwung's copyright line.
- Release zips include Schwung's `LICENSE` as
  `licenses/Schwung-LICENSE.txt` and oled-font-5x7's as
  `licenses/oled-font-5x7-LICENSE.txt`.
- Schwung's canvas page contract (`canvas_overlay` and its hooks, the `ctx`
  a page draws and reads through, `handleBack`'s true, the entering push
  kept by the host) and its bitmap font's file format are written in
  `canvas_page.*` from Schwung's `docs/CANVAS_PAGES.md`,
  `src/host/js_display.c` and the pages Radio Garden and Webstream ship. No
  code is copied; the font is read at run time from Schwung's folder (on
  the MPC, the copy the binary carries, above).
- Installing modules from Schwung's catalog follows Schwung Manager
  (`schwung-manager/` at v1.10.0, MIT, Copyright (c) 2025-2026 Charles
  Vestal): `catalog.cpp` adapts its catalog, release.json and release
  metadata reading, version compare, update rule and host check
  (`main.go`, `module_channel.go`), `installer.cpp` its dependency
  order, dependents, kind folders, kept user state, version pin and
  file-by-file merge (`main.go`, `module_config.go`, `atomic_install.go`),
  and `manager.cpp` its catalog service (the copies kept, how old they are)
  and `installModuleWithDeps()` (`main.go`). Each says so at its top, with
  Schwung's copyright line. The archive
  reader (`archive.cpp`) is Melodee's own; `tests/schwung/catalog/` is cut
  from Schwung's `module-catalog.json` and the release metadata Schwung
  Manager reads.
- QuickJS 2025-04-26 (https://bellard.org/quickjs/, Fabrice Bellard and
  Charlie Gordon, MIT), the release Schwung builds (its
  `libs/quickjs/quickjs-2025-04-26`, file for file), runs those pages:
  `src/melodee/dependencies.py` fetches it into ignored `build/deps/quickjs/`
  against a pinned SHA-256; it is linked into the binary. Release zips
  include its `LICENSE` as `licenses/QuickJS-LICENSE.txt`.
- On the MPC, the catalog and modules come over HTTPS
  (`src/melodee/net/https.cpp`) through the MPC's own libcurl
  (`libcurl.so.4`, curl licence), opened at run time. Nothing of curl is
  shipped or linked: the option numbers and codes Melodee uses are declared
  from its public `curl.h`.

- Webstream's Python (`src/melodee/schwung/python.*`): installing
  Webstream fetches, on the MPC, python-build-standalone's cpython 3.13.18
  build (https://github.com/astral-sh/python-build-standalone, release
  20261215, checked against a pinned SHA-256) into the module's folder on
  the card. Fetched, not shipped: nothing of it is in Melodee's source,
  build or packages, and nothing of it is linked. CPython is under the PSF
  License Agreement; its `LICENSE.txt`, which also lists the licences of
  what CPython includes, stays with it on the card (in
  `lib/python313.zip`). python-build-standalone's build scripts are under
  the Mozilla Public License 2.0; its builds include third-party libraries
  under their own licences (OpenSSL under Apache 2.0, SQLite in the public
  domain, zlib, bzip2, xz, libffi, ncurses and others). The
  `sitecustomize.py` and the precompile script Melodee writes there are
  Melodee's own.

melodee-move's packages carry Schwung's, QuickJS's and oled-font-5x7's
licences too (`licenses/Schwung-LICENSE.txt`, `licenses/QuickJS-LICENSE.txt`,
`licenses/oled-font-5x7-LICENSE.txt`).

## Stem separator

Stems (`src/melodee/shell/stems.h`) runs a program of its own,
`melodee-stems`, with a model file beside it. Release zips carry both as
files beside Melodee (`autorun/melodee/stems/`); neither is linked into
Melodee's binary. `tools/stems/build.py` builds them from sources
`src/melodee/dependencies.py` fetches into ignored `build/deps/` at pinned
commits and checksums:

- The program's driver, `tools/stems/stems_engine.c`, is Melodee's own
  (AGPL-3.0-only). It is linked with the network and STFT code of
  SpleeterRT, James Fung, GPL-3.0, commit
  `d818fb9ca826d31cb7dda60409f3f14e6e789597` of
  https://github.com/james34602/SpleeterRT, unchanged (`spleeter.c`,
  `gemm.c`, `im2col_dilated.c`, `codelet.c`, `stftFix.c`, `cpthread.c`), and
  with dr_wav (David Reid, public domain or MIT No Attribution), which
  SpleeterRT carries.
- OpenBLAS 0.3.28, the OpenBLAS project, BSD-3-Clause, commit
  `5ef8b1964658f9cb6a6324a06f6a1a022609b0c5`, linked in statically.
- The model, `spleeter-4stems.f16`: the 4-stem model of Spleeter, trained by
  Deezer, MIT licence, from
  https://github.com/deezer/spleeter/releases/download/v1.4.0/4stems.tar.gz
  (checked against a pinned SHA-256). `tools/stems/convert_model.py` lays
  its weights out as SpleeterRT's network code reads them, as 16-bit
  floats; the weights themselves are Deezer's.

Release zips carry the GPL, MIT and BSD texts and these addresses in
`licenses/stems/`. The idea of running Spleeter on a sampler this way
comes from Charles Vestal's Stems module for Schwung
(https://github.com/charlesvestal/schwung-stems, MIT); none of its code or
binaries is used.

## Guitar and piano note networks

Record to notes with SOUND on Guitar or Piano (`src/melodee/shell/note_program.h`)
runs a program of its own, `melodee-notes`, with a runtime and two model files
beside it. Release zips carry them as files beside Melodee
(`autorun/melodee/notes/`); none is linked into Melodee's binary.
`tools/notes/build.py` builds the program:

- The program, `tools/notes/notes_engine.cpp`, is Melodee's own
  (AGPL-3.0-only), on ellic-core's `engine/note_sections.cpp` (MIT).
- ONNX Runtime 1.20.1, Microsoft, MIT licence: the ready-made library from
  https://github.com/microsoft/onnxruntime/releases/tag/v1.20.1, checked
  against a pinned SHA-256, unchanged. It has no telemetry in it.
- The model, `guitar.onnx`: `guitar-fl.pth` by Xavier Riley, from
  https://huggingface.co/xavriley/midi-transcription-models, published
  there under the MIT licence, in the form of piano_transcription by
  Qiuqiang Kong and others (MIT). `tools/notes/convert_model.py` takes the
  part that finds where notes begin and turns its numbers into 8 bits; the
  trained weights are otherwise unchanged.
- The model, `piano.onnx`: `piano.pth` from the same place, under the same
  licence, made into 8 bits the same way. It is the piano network of
  piano_transcription by Qiuqiang Kong and others
  (https://arxiv.org/abs/2010.01815).

Release zips carry the MIT texts, ONNX Runtime's notices and these
addresses in `licenses/notes/`.

## An iPhone's internet

An iPhone in the USB hub (`src/melodee/net/iphone_tether.h`) is reached by two
programs of their own. Release zips carry them as files beside Melodee
(`autorun/melodee/iphone/`); none is linked into Melodee's binary.
`tools/iphone/build.py` builds both, from sources that
`src/melodee/dependencies.py` pins by commit and SHA-256, all unchanged:

- `usbmuxd`, https://github.com/libimobiledevice/usbmuxd, GPL 2.0 or 3.0 (used
  under 3.0). It uses the MPC's own OpenSSL 3.
- Linked into it: libimobiledevice, libusbmuxd, libplist and
  libimobiledevice-glue (https://github.com/libimobiledevice) and libusb
  (https://github.com/libusb/libusb), LGPL 2.1 or later.
- `iphone-link`, `tools/iphone/iphone_link.cpp`, Melodee's own
  (AGPL-3.0-only), written after how Linux's `ipheth` driver speaks to the
  phone. libusbmuxd, libimobiledevice-glue, libplist and libusb are linked
  into it.

Release zips carry the GPL and LGPL texts, and each source's address at the
commit built, in `licenses/iphone/`.

## Rubik

Melodee embeds Rubik, Copyright 2015 The Rubik Project Authors, under the
SIL Open Font License 1.1, from google/fonts commit
`5bb28733cec313b63fbd415b574b5ae35c8aa8b8` (`ofl/rubik/Rubik[wght].ttf`).
`src/melodee/dependencies.py` fetches it and its `OFL.txt` into ignored
`build/deps/rubik/` and checks both against pinned SHA-256 digests; the
font is not tracked here. Release zips include `OFL.txt`.

## Screen fonts

Settings > SCREEN > Font offers these, each under the SIL Open Font License
1.1, from the same google/fonts commit: Inter Tight (The Inter Project
Authors), Atkinson Hyperlegible Next (The Atkinson Hyperlegible Next Project
Authors), Space Grotesk (The Space Grotesk Project Authors), IBM Plex Sans
(IBM Corp., Reserved Font Name "Plex"; embedded unchanged), Manrope (The
Manrope Project Authors), VT323 (The VT323 Project Authors). National Park
(The National Park Project Authors), under the same licence and from the same
commit, is not offered there: the built-in MIDI FX's screens are set in it.
`src/melodee/dependencies.py` fetches each with its `OFL.txt` into ignored
`build/deps/fonts/` against pinned SHA-256 digests. Release zips include
each `OFL.txt`. Melodee Pixel is Melodee's own (`src/melodee/ui/fonts/`,
`tools/gen_pixel_font.py`).

## Engines

Melodee's sound engines, sequencer and effects are written for this
project. They follow what Melodee's engines do, but no Melodee firmware or
DSP source is compiled into the app, and its factory sounds are new.
