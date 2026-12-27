// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <optional>
#include <string>

// Melodee's one-shot host tools, for build checks and design review. None
// opens the MPC's audio, display or control surface.
//   --melodee-preview DIR [PAGE...]  draws pages to DIR/<page>.png at 320 x 240
//                                    and DIR/<page>@2x.png at the boards' 640 x 480.
//                                    Pages: stage keys sounds edit soundmap mod touch mix steps roll
//                                    notesheet motion patterns song songzoom
//                                    songclip songshift length rack sends bus fxpick
//                                    pads samples trim chop levels record
//                                    project filesheet tempo arp chord capture
//                                    pad play envelope filter follow cloud shift exit
//                                    Fails when text is drawn under 11 px, wider than
//                                    its box, or a header's two sides meet. With
//                                    MELODEE_PREVIEW_CANVAS=1024x768 also DIR/<page>@brick.png:
//                                    the console's frame on that panel (melodee/console/frame.h).
//   --melodee-sound FILE.wav         plays the starting project for two bars and
//                                    checks it sounds and stays inside full scale
//   --self-test FILE.wav             the same check, under the name device.py and
//                                    the SD boot run before leaving the stock app
//   --melodee-boot DIR               draws the boot animation to DIR/boot-NNN.png, 30 a second
//   --melodee-console-check          the console layer (a game controller, melodee/console/): every GO place
//                                    reached and left with its keys alone, the card in hand turned by its stick
//   --melodee-test-project FILE DIR  a sixteen-track project of kits for checks on a device, its drums
//                                    written to DIR
//   --melodee-bench ROUNDS [PAGE...] times drawing each page, ROUNDS draws apiece
//   --melodee-dsp-bench [KEY=VALUE...] a busy project rendered a block a period at real-time priority, with
//                                    the render workers: block times and CPU (src/melodee/dsp_bench.cpp)
//   --melodee-print-spike MODE [KEY=VALUE...] freeze plan F0: a track rendered by a second engine host
//                                    (equal, speed, plugin, stream; src/melodee/print_spike.cpp)
//   --mpc-import FILE.xpj|.xpm|.xty  reads an MPC Sample project or an MPC program and prints what came across
//   --mpc-install FILE.xpn DIR       installs an MPC expansion into DIR/<its title>
//   --instrument-read FILE           reads an .sfz, .xpm, .xty or .exs as the sample library does
//   --mpc-track PROGRAM.xpm FILE.xty writes MPC 3's track file of a keygroup program in "<name>_[TrackData]" beside it
//                                    and prints its zones, their samples found
//   --melodee-record-notes           Sample Record on a plug-in, keygroup or MIDI track on a real shell: sound in,
//                                    a clip of notes out (src/melodee/record_notes_check.cpp)
//   --melodee-controller-jobs        ControllerBridge::apply_action() knob and fader feedback isolation on a real shell
//   --melodee-schwung-nav MODULES CODE [OUT [SYNTH]]  a Schwung module's own pages by the MPC's own controls on a
//                                    real shell, the stand-ins in MODULES (src/melodee/schwung_nav_check.cpp)
//   --melodee-get-more WORK ARCHIVES             GET MORE on a real shell with the manager, the stand-in catalog's
//                                    server in the environment (src/melodee/get_more_check.cpp)
//   --melodee-store WORK LISTS SERVED KEY        Ellic Studio's plug-in list in GET MORE, on a real shell with the store
//                                    (src/melodee/store_check.cpp)
//   --melodee-monkey [SEED COUNT MOVES]  random presses, holds and releases of every control
//                                    (src/melodee/monkey.cpp); fails when a layer, a note, a
//                                    held step or pattern outlives the hand that held it
// Returns the exit code, or nothing when argv names neither.
namespace melodee {
std::optional<int> run_tool(int argc, char** argv);
int monkey(unsigned first, unsigned seeds, unsigned moves); // --melodee-monkey: seeds first.., the failures' moves printed
int controller_jobs();   // --melodee-controller-jobs
int record_notes_check(); // --melodee-record-notes (src/melodee/record_notes_check.cpp)
// --melodee-schwung-nav (src/melodee/schwung_nav_check.cpp)
int schwung_nav_check(const std::string& modules, const std::string& code, const std::string& out, const std::string& synth);
// --melodee-get-more (src/melodee/get_more_check.cpp)
int get_more_check(const std::string& work, const std::string& archives);
// --melodee-store (src/melodee/store_check.cpp)
int store_check(const std::string& work, const std::string& lists, const std::string& served, const std::string& key);
int dsp_bench(int argc, char** argv); // --melodee-dsp-bench
int print_spike(int argc, char** argv); // --melodee-print-spike
}
