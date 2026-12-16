// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/schwung/device.h"

// Schwung's modules as a plug-in kind of the rack (plugin/plugin_kinds.h, module_plugin.cpp): the device's sound
// generators, audio effects and MIDI effects (midi_fx.h), tagged device().tag, opened through the module host and
// played as any plug-in, their own pages drawn by Schwung's screen code. A product that has Schwung's modules registers it; the MPC and the Brick
// register none yet.
namespace schwung {

// Once, after use_device(), before the app starts (one thread).
void register_modules();

} // namespace schwung
