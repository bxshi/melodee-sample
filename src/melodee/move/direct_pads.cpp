// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// A Move pad's way straight to the sound (melodee/move/move_layer.h, publish_direct() and hand()), as melodee-move's
// own app played its pads from the audio thread (its App::audio_event()): the MIDI thread works out what each pad
// plays while nothing but a plain note can come of it, and the audio thread hands that note to the engine in the
// cycle that read the pad (EngineHost::hand_note()). The shell still gets the press on the MIDI thread as ever and
// does all the rest (Seq Record, the lights, the last pad, MIDI out): its own NoteOn for it is dropped by the engine.
#include "melodee/engine/engine_host.h"
#include "melodee/model/sampler.h"
#include "melodee/move/move_layer.h"
#include "melodee/plugin/plugin_rack.h"
#include "melodee/shell/context.h"
#include "melodee/shell/features.h"
#include "melodee/shell/pad_bank.h"
#include "melodee/shell/pads_in_view.h"
#include "melodee/shell/screen_view.h"
#include "melodee/shell/shell.h"
#include <algorithm>

namespace melodee::move {

using namespace bindings;

namespace {
constexpr uint32_t direct_valid = 1u << 31;

// Whether a module's own page has the pads for its keyboard (screen_key_pads), as Context::plugin_screen_pad() asks it.
bool page_has_pads(const Context& c) {
    const auto at = plugin_screen_place(c.project, c.ui);
    return at.entry >= 0 && c.plugins && (c.plugins->screen_keys(unsigned(at.entry)) & screen_key_pads);
}

// Whether a pad press now can only play a note: the Device View or a module's page on it, nothing held that gives the pads another job,
// no sheet over it, the selected track playing its pads plainly (no 16 Levels, chord, arp or Note Repeat).
bool plain(const Context& c, const Where& w, uint16_t held) {
    const auto& ui = c.ui;
    const auto& t = c.project.tracks[ui.track % track_count];
    if (ui.page != PageId::Stage || (w.screen != Screen::Play && w.screen != Screen::Loop && w.screen != Screen::Canvas)) return false;
    if (w.screen == Screen::Canvas && page_has_pads(c)) return false;
    if (held & ~held::pad) return false;
    if (ui.shift || ui.erase || ui.seq_held || ui.mute_mode() || ui.sample_held || ui.copying != UiState::Copying::Off || ui.resample_pick
        || ui.ask != UiState::Ask::None || ui.menu || ui.exit_open || ui.name.open() || ui.colour_sheet || ui.levels_sheet
        || ui.history || ui.options != UiState::Options::None || tracks_on_pads(ui) || loop_grid_held(ui) || ui.prog_storing)
        return false;
    if (c.host.recorder().state() != TakeRecorder::State::Idle) return false; // a take of Melodee's own sound: its pads
    if (t.repeat || t.arp || t.levels || t.engine == EngineKind::Audio) return false;
    if (t.engine != EngineKind::Sampler && (!t.used() || t.chord || t.layout == melodee::PadLayout::Levels || t.layout == melodee::PadLayout::Prog))
        return false;
    return true;
}
} // namespace

void MoveLayer::publish_direct(const Context& c, const Where& w) {
    const uint16_t held = gestures.held(Control::Pad);
    const bool ok = plain(c, w, held);
    const unsigned track = c.ui.track % track_count;
    const auto& t = c.project.tracks[track];
    for (unsigned at = 0; at < move_surface::pads; ++at) {
        uint32_t value = 0;
        Use u;
        u.control = Control::Pad; u.index = int(at); u.gesture = Gesture::Press; u.held = held;
        const Job job = ok ? resolve(w, u) : Job::Nothing;
        if (ok && (job == Job::PlayPad || job == Job::PlayNote) && pad_sounds(w, held, at)) {
            const unsigned pad = kit_pad(uint8_t(at));
            int key = -1;
            if (t.engine == EngineKind::Sampler) {
                if (!(c.ui.pitches && pad >= 16)) key = int(sampler_first_note + view_kit_pad(t, c.ui, pad));
                if (key > int(sampler_last_key)) key = -1;
            } else {
                key = std::clamp(shifted_pad_note(c.project, t, pad, c.ui.pad_shift).key, 0, 127);
            }
            if (key >= 0) value = direct_valid | track << 16 | uint32_t(key);
        }
        direct[at].store(value, std::memory_order_relaxed);
    }
    direct_response.store(c.ui.settings.pad_response, std::memory_order_relaxed);
}

// A press a module's page took for its keyboard just after it went to the engine (its keyboard opened in between): the
// track's note ends here, as nothing else lets it go.
void MoveLayer::end_handed(uint32_t value, uint32_t now) {
    if (!(value & direct_valid)) return;
    look(now, [&](Context& c) { c.send({Command::Type::NoteOff, uint8_t((value >> 16) & 0xff), 0, uint16_t(value & 0xffff), 0}); });
}

bool MoveLayer::hand(const MoveInput& in, EngineHost& host) {
    using Kind = MoveInput::Kind;
    if (in.kind != Kind::Pad || !in.down) { // anything but a press or a pad let go may change what the pads do
        if (in.kind != Kind::Pad && in.kind != Kind::Pressure) other_ns = in.timestamp_ns;
        return false;
    }
    // A control read before this press that the MIDI thread has not taken yet may change what it does: the press
    // waits for the MIDI thread then, as any.
    if (processed_ns.load(std::memory_order_acquire) < other_ns) return false;
    const uint32_t value = in.index < direct.size() ? direct[in.index].load(std::memory_order_relaxed) : 0;
    if (!(value & direct_valid) || !in.value) return false;
    // The pad response (the shell applies it again to the same press).
    const uint8_t velocity = Settings::response_velocity(direct_response.load(std::memory_order_relaxed), in.value);
    if (!host.hand_note((value >> 16) & 0xff, uint16_t(value & 0xffff), int16_t(velocity))) return false;
    handed[in.index].store(value, std::memory_order_relaxed); // before the press reaches the MIDI thread (its queue orders it)
    return true;
}

} // namespace melodee::move
