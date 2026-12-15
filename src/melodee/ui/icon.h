// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <cstdint>

// The glyphs' names (ui/glyphs.h draws them), without JUCE: the shell's notices (shell/notice.h) name one.
namespace melodee::ui {

enum class Icon : uint8_t {
    None,
    Play, Stop, Rec, Back, Check, Cross, Plus, Shift, Power,
    Card, Laptop, Usb, Eject, Mic, Jack, Speaker, SpeakerOff,
    Loop, OneShot, Reverse, Trash, Undo, Folder, Plug, PlugBroken,
    Knob, Lock, Warn, Pads, Scissors, Wav, Pattern,
    Scale, Chromatic, Chord, Velocity, Fader, Ring, Push, Mpc,
    Note, Motion, ArrowUp, Space, Time, Modulation, Dirt, Tone, Dynamics,
    // Round 2: the engines, the transport's count, the sheets' keys and the rest of the boards' set.
    Minus, ArrowDown, ArrowRight, ChevronLeft, ChevronRight,
    Star, Saw, Sine, Fm, Chip, Drum, Din, Keyboard,
    Save, Copy, Flag, Magnet, Metro, Tie, Slide, Accent, Pin, Gear, Info,
    Cloud, Tape, Clock, Swap, Route, Bars, Sliders, Layers, Screen, File, Wheel,
    ArrowLeft, SpaceBar,
    Snow, // freeze plan F2c: a frozen track or pattern, a print
    DeepSnow, // freeze plan F2d: a deep-frozen track, the snowflake cut out of a filled tile
    Bulb, // Settings' LIGHTS
    NotEqual, // Patterns' track list: a track on a pattern of its own, off the sequence in view
    Dice,     // a track's or step's RND (Patterns' track list, Step Edit's marks)
    Sound,    // Step Edit: a step playing a sample of its own (step SOUND)
    PlayBack, // Play the other way: a track playing its steps backward (REV)
    // Notices (N9-A): what cannot be done now, a redo, a job that runs (the header's job pill).
    Ban, Redo, Progress,
    Endless,  // LOOP at Quantum: the tail held
    Count
};

} // namespace melodee::ui
