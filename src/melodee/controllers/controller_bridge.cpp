// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/controllers/controller_bridge.h"
#include "drivers/card_share.h"
#include "melodee/engine/command.h"
#include "melodee/move_screens/common.h"
#include "melodee/pages/common.h"
#include "melodee/shell/app_profile.h"
#include "melodee/shell/bindings.h"
#include "melodee/shell/card_access.h"
#include "melodee/shell/context.h"
#include "melodee/shell/fader.h"
#include "melodee/shell/fader_job.h"
#include "melodee/shell/menu.h"
#include "melodee/shell/project_store.h"
#include "melodee/shell/shell.h"
#include "melodee/shell/snapshot.h"
#include "melodee/shell/zoom_view.h"
#include "melodee/ui/icon.h"
#include "melodee/ui/shades.h"
#include "runtime/app.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace melodee::controllers {
namespace {

std::string make_short_label(const std::string& label) {
    std::string upper;
    upper.reserve(label.size());
    for (char ch : label) {
        if (std::isalnum(static_cast<unsigned char>(ch))) {
            upper.push_back(char(std::toupper(static_cast<unsigned char>(ch))));
        }
    }
    if (upper.size() <= 4) return upper;
    std::string compact;
    compact.push_back(upper[0]);
    for (size_t i = 1; i < upper.size() && compact.size() < 4; ++i) {
        char c = upper[i];
        if (c != 'A' && c != 'E' && c != 'I' && c != 'O' && c != 'U') compact.push_back(c);
    }
    if (compact.size() < 3) return upper.substr(0, 4);
    return compact;
}

uint32_t rgb_to_hex(Rgb c) {
    auto scale = [](uint8_t v) -> uint32_t {
        return std::min<uint32_t>(255u, uint32_t(v) * 2u);
    };
    return (scale(c.r) << 16) | (scale(c.g) << 8) | scale(c.b);
}

void send_button(Shell& shell, SurfaceButton b, bool down, uint32_t now_ms, bool cancel_only = false) {
    shell.external_button(b, down, now_ms, cancel_only);
}

// External controllers never have authority over System/Settings/CardAccess/Network/Exit pages.
bool is_privileged_page(PageId page) {
    return page == PageId::SettingsPage || page == PageId::System || page == PageId::MidiConfig ||
           page == PageId::CardAccess || page == PageId::UsbDevice || page == PageId::Network;
}

bool external_control_blocked(const UiState& ui) {
    return ui.loading || ui.update.phase != 0 || card_owns_controls(ui) || ui.exit_open || ui.name.open() ||
           ui.menu || ui.history || ui.options != UiState::Options::None || ui.ask != UiState::Ask::None ||
           is_privileged_page(ui.page);
}

void mark_controller_knob(UiState& ui, int index, uint32_t now_ms, const char* label = nullptr,
                          const char* value = nullptr, float fill = 0.0f, bool bipolar = false,
                          uint16_t kind = 0, int32_t id = 0, int8_t track = -1, int8_t pad = -1) {
    ui.controller_knob = int8_t(std::clamp(index, 0, 127));
    ui.controller_knob_at = now_ms ? now_ms : 1;
    ui.controller_knob_kind = kind;
    ui.controller_knob_id = id;
    ui.controller_knob_track = track;
    ui.controller_knob_pad = pad;
    if (label && *label) {
        std::snprintf(ui.controller_knob_label, sizeof(ui.controller_knob_label), "%s", label);
        std::snprintf(ui.controller_knob_value, sizeof(ui.controller_knob_value), "%s", value ? value : "");
        ui.controller_knob_fill = std::clamp(fill, 0.0f, 1.0f);
        ui.controller_knob_bipolar = bipolar;
    } else {
        ui.controller_knob_label[0] = '\0';
        ui.controller_knob_value[0] = '\0';
        ui.controller_knob_fill = 0.0f;
        ui.controller_knob_bipolar = false;
    }
}

move_screens::Cell cell_of(const Snapshot& s, const Binding& b) {
    move_screens::Cell c;
    if (!b.bound()) return c;
    ui::KnobCard card;
    card.fill = b.fraction();
    describe_card(s, b, card);
    c.bound = true;
    c.label = card.label.toStdString();
    c.value = move_screens::card_value(card);
    c.fill = card.fill;
    c.bipolar = card.bipolar;
    return c;
}

bool is_pad_binding(Binding::Kind k) {
    switch (k) {
    case Binding::Kind::PadPitch:
    case Binding::Kind::PadLevel:
    case Binding::Kind::PadPan:
    case Binding::Kind::PadStart:
    case Binding::Kind::PadEnd:
    case Binding::Kind::PadFine:
    case Binding::Kind::PadPlayMode:
    case Binding::Kind::PadGroup:
    case Binding::Kind::PadReverse:
    case Binding::Kind::PadAttack:
    case Binding::Kind::PadDecay:
    case Binding::Kind::PadRelease:
    case Binding::Kind::PadSustain:
    case Binding::Kind::PadLoopPoint:
    case Binding::Kind::PadLoop:
    case Binding::Kind::PadMono:
    case Binding::Kind::PadLink:
    case Binding::Kind::PadOffset:
    case Binding::Kind::PadVelSense:
    case Binding::Kind::PadDecayFrom:
    case Binding::Kind::PadFilterType:
    case Binding::Kind::PadCutoff:
    case Binding::Kind::PadResonance:
    case Binding::Kind::PadFAttack:
    case Binding::Kind::PadFDecay:
    case Binding::Kind::PadFSustain:
    case Binding::Kind::PadFRelease:
    case Binding::Kind::PadFAmount:
    case Binding::Kind::PadWarp:
    case Binding::Kind::PadBeats:
    case Binding::Kind::PadFxParam:
    case Binding::Kind::PadLoopXfade:
    case Binding::Kind::PadSend:
    case Binding::Kind::PadColour:
    case Binding::Kind::PadCloud:
    case Binding::Kind::PadMute:
    case Binding::Kind::PadOut:
    case Binding::Kind::PadStep:
    case Binding::Kind::PadFineStep:
        return true;
    default:
        return false;
    }
}

void apply_track_level(Context& c, unsigned track, int level, int knob_index, uint32_t now_ms, bool named_track) {
    track %= track_count;
    const int clamped = std::clamp(level, 0, 127);
    if (track != c.ui.track) c.end_take();
    const uint8_t prev_track = c.ui.track;
    c.ui.track = uint8_t(track);
    c.touch_gesture(Binding {Binding::Kind::Level});
    c.ui.track = prev_track;
    auto& tr = c.project.tracks[track];
    tr.mix.level = uint8_t(clamped);
    c.send({Command::Type::Level, uint8_t(track), 0, 0, int16_t(clamped)});
    if (track == c.ui.track % track_count) c.record_motion(int(motion_level), clamped);
    char lbl[24];
    char val[24];
    if (named_track) std::snprintf(lbl, sizeof(lbl), "T%u LEVEL", track + 1);
    else std::snprintf(lbl, sizeof(lbl), "TRACK VOL");
    std::snprintf(val, sizeof(val), "%d%%", clamped * 100 / 127);
    const uint16_t match_kind = (track == c.ui.track % track_count) ? uint16_t(Binding::Kind::Level) : 0;
    mark_controller_knob(c.ui, knob_index, now_ms, lbl, val, float(clamped) / 127.0f, false,
                         match_kind, 0, int8_t(track), -1);
}

} // namespace

std::array<move_screens::Cell, 8> controller_knob_cells(const Snapshot& s) {
    auto out = move_screens::knob_cells(s);
    if (!pad_play_knobs(s.project, s.ui).on) {
        if (const auto win = plugin_window_knobs(s.project, s.ui, s.pattern); win.on) {
            for (unsigned n = 0; n < 6; ++n) out[n] = cell_of(s, win.knobs[n]);
        }
    }
    return out;
}

ControllerBridge::~ControllerBridge() {
    shutdown();
}

void ControllerBridge::set_wake_midi(std::function<void()> wake) {
    host_.set_wake_callback(std::move(wake));
}

bool ControllerBridge::on_midi(const MidiPortInfo& port, const MidiPacket& packet) {
    if (port.surface || !packet.size) return false;
    return host_.on_midi(port.address, packet);
}

void ControllerBridge::pump_midi(Shell& shell, MidiOutput& out, uint32_t now_ms) {
    OutboundMidi msg;
    while (host_.pop_outbound(msg)) {
        out.send(msg.address, msg.packet);
    }
    Action action;
    // Cap actions per MIDI loop pass so encoder bursts cannot introduce MIDI clock/note jitter.
    for (unsigned n = 0; n < 32 && host_.pop_action(action); ++n) {
        apply_action(shell, action, now_ms);
    }
    Notice note;
    while (host_.pop_notice(note)) {
        shell.console(now_ms, [&](Context& c) { c.notice(ui::Icon::Din, note.text); });
    }
}

void ControllerBridge::publish_pads(const std::array<Rgb, 16>& pads_lit) {
    std::lock_guard<std::mutex> lock(state_lock_);
    latest_pads_ = pads_lit;
    have_pads_ = true;
}

void ControllerBridge::publish_snapshot(const Snapshot& s, uint32_t now_ms) {
    HostState next;
    const unsigned tr_idx = s.ui.track % track_count;
    const auto& tr = s.track();
    next.track_index = int(tr_idx);
    next.track_name = move_screens::track_name(s, tr_idx);
    next.track_color = ui::track_shades[track_colour_slot(tr, tr_idx)][0];

    const auto look = move_screens::page_look(s);
    next.page_name = menu_page_name(s.ui.page);
    next.stage_name = (s.ui.page == PageId::Stage) ? look.name : look.tag;
    next.bpm = double(s.tempo) / 10.0;
    next.playing = s.playing;
    next.recording = s.ui.recording || s.ui.rec_armed;
    next.shift = s.ui.shift;
    next.pad_bank = int(tr.engine == EngineKind::Sampler ? tr.bank : s.ui.pattern_bank);

    const auto play = pad_play_knobs(s.project, s.ui);
    const auto win = !play.on ? plugin_window_knobs(s.project, s.ui, s.pattern) : PluginWindowKnobs{};
    next.knob_mode = play.on ? "play8" : "cards";

    const auto cells = controller_knob_cells(s);
    for (int i = 0; i < 8; ++i) {
        auto& k = next.knobs[size_t(i)];
        k.index = i;
        if (cells[size_t(i)].bound) {
            k.label = cells[size_t(i)].label;
            k.short_label = make_short_label(k.label);
            k.value = cells[size_t(i)].value;
            k.fill = std::clamp(cells[size_t(i)].fill, 0.0f, 1.0f);
            k.bipolar = cells[size_t(i)].bipolar;
            k.active = true;
        } else if (i == 7 && !play.on) {
            k.label = "TRACK VOL";
            k.short_label = "VOL";
            char val[16];
            std::snprintf(val, sizeof(val), "%d%%", int(tr.mix.level) * 100 / 127);
            k.value = val;
            k.fill = float(tr.mix.level) / 127.0f;
            k.bipolar = false;
            k.active = tr.used();
        }
    }

    const unsigned mixer_base = (tr_idx / 8u) * 8u;
    for (unsigned i = 0; i < 8; ++i) {
        next.mixer_levels[i] = s.project.tracks[(mixer_base + i) % track_count].mix.level;
    }

    if (controller_knob_moved(s.ui, now_ms)) {
        const unsigned touched_idx = unsigned(s.ui.controller_knob);
        next.touched_knob = int(s.ui.controller_knob);
        next.touched_age_ms = now_ms - s.ui.controller_knob_at;
        if (touched_idx < 8u) {
            auto& tk = next.knobs[touched_idx];
            Binding target_binding;
            if (play.on) {
                target_binding = play.knobs[touched_idx];
            } else if (win.on && touched_idx < 6u) {
                target_binding = win.knobs[touched_idx];
            } else if (touched_idx < 6u) {
                target_binding = page_bindings(s.project, s.ui, s.pattern, touched_idx >= 3u)[touched_idx % 3u];
            } else if (touched_idx == 6u) {
                target_binding = fader_job(s.project, s.ui).binding;
            } else {
                target_binding = Binding{Binding::Kind::Level, 0, 0, 127, int(tr.mix.level)};
            }
            const bool track_matches = s.ui.controller_knob_track < 0 || unsigned(s.ui.controller_knob_track) == tr_idx;
            const bool pad_matches = s.ui.controller_knob_pad < 0 ||
                                     unsigned(s.ui.controller_knob_pad) == (tr.last_pad % sampler_pads);
            const bool same_target = track_matches && pad_matches && s.ui.controller_knob_kind != 0 &&
                                     target_binding.bound() &&
                                     uint16_t(target_binding.kind) == s.ui.controller_knob_kind &&
                                     target_binding.id == s.ui.controller_knob_id;
            if (same_target) {
                if (s.ui.controller_knob_kind == uint16_t(Binding::Kind::PluginParam)) {
                    if (const auto* card = plugin_card(s.ui.plugin_panel, s.ui.controller_knob_id)) {
                        tk.label = card->name;
                        tk.short_label = make_short_label(tk.label);
                        tk.value = card->text;
                        tk.fill = std::clamp(float(card->value) / float(plugin_param_max), 0.0f, 1.0f);
                        tk.bipolar = false;
                        tk.active = true;
                    } else if (s.ui.controller_knob_label[0]) {
                        tk.label = s.ui.controller_knob_label;
                        tk.short_label = make_short_label(tk.label);
                        tk.value = s.ui.controller_knob_value;
                        tk.fill = s.ui.controller_knob_fill;
                        tk.bipolar = s.ui.controller_knob_bipolar;
                        tk.active = true;
                    }
                } else if (s.ui.controller_knob_label[0]) {
                    tk.label = s.ui.controller_knob_label;
                    tk.short_label = make_short_label(tk.label);
                    tk.value = s.ui.controller_knob_value;
                    tk.fill = s.ui.controller_knob_fill;
                    tk.bipolar = s.ui.controller_knob_bipolar;
                    tk.active = true;
                }
            }
        }
    } else if (const auto t = move_screens::touched(s); t.knob > 0) {
        next.touched_knob = t.knob - 1;
        uint32_t at = (t.knob == 7) ? s.ui.fader_moved_at : (play.on ? s.ui.knob_turned_at : s.ui.turned_at);
        next.touched_age_ms = (at && now_ms >= at) ? (now_ms - at) : 0;
    }

    std::array<Rgb, 16> pads_rgb {};
    bool use_pads_rgb = false;
    {
        std::lock_guard<std::mutex> lock(state_lock_);
        pads_rgb = latest_pads_;
        use_pads_rgb = have_pads_;
    }

    const bool kit = (tr.engine == EngineKind::Sampler);
    const unsigned bank_base = unsigned(tr.bank % sampler_banks) * 16u;
    for (unsigned i = 0; i < 16; ++i) {
        auto& p = next.pads[i];
        p.index = int(i);
        if (kit) {
            const unsigned pad = (bank_base + i) % sampler_pads;
            p.populated = tr.pads[pad].used();
            p.muted = tr.pad_muted(pad);
            p.active = ((s.ui.held_pads >> i) & 1u) != 0 || tr.last_pad == pad;
        } else {
            p.populated = i < track_count && s.project.tracks[i].used();
            p.muted = i < track_count && s.track_muted(i);
            p.active = ((s.ui.held_pads >> i) & 1u) != 0 || i == tr_idx;
        }
        p.color = use_pads_rgb ? rgb_to_hex(pads_rgb[i]) : (p.populated ? next.track_color : 0u);
    }

    std::lock_guard<std::mutex> lock(state_lock_);
    latest_state_ = std::move(next);
    have_state_ = true;
    ++state_seq_;
}

void ControllerBridge::service(const Hardware& hardware, const std::string& card_root, uint32_t now_ms) {
    std::lock_guard<std::mutex> host_guard(host_lock_);
    if (stopped_) return;
    const std::string dir = (hardware.card.status().state == CardShareState::Home && !card_root.empty())
                                ? (card_root + "/Melodee/Controllers")
                                : std::string();
    if (dir != last_controllers_dir_) {
        last_controllers_dir_ = dir;
        host_.set_controllers_dir(dir);
    }

    if (!last_port_scan_ms_ || now_ms - last_port_scan_ms_ >= 500) {
        last_port_scan_ms_ = now_ms ? now_ms : 1;
        std::vector<PortInfo> ports;
        ports.reserve(hardware.midi.ports.size());
        for (const auto& mp : hardware.midi.ports) {
            ports.push_back({mp.address, mp.card, mp.name, mp.driver, mp.input, mp.output, mp.surface});
        }
        host_.update_ports(ports, uint64_t(now_ms));
        active_count_.store(unsigned(host_.active_count()), std::memory_order_relaxed);
    }

    HostState state_copy;
    bool push_state = false;
    {
        std::lock_guard<std::mutex> lock(state_lock_);
        if (have_state_ && state_seq_ != last_pushed_seq_) {
            state_copy = latest_state_;
            last_pushed_seq_ = state_seq_;
            push_state = true;
        }
    }
    host_.tick(uint64_t(now_ms), push_state ? &state_copy : nullptr);
}

void ControllerBridge::shutdown() {
    std::lock_guard<std::mutex> host_guard(host_lock_);
    if (stopped_) return;
    stopped_ = true;
    host_.shutdown();
    active_count_.store(0, std::memory_order_relaxed);
}

std::string ControllerBridge::status() const {
    return "melodee_controllers=" + std::to_string(active_count_.load(std::memory_order_relaxed));
}

void ControllerBridge::apply_action(Shell& shell, const Action& a, uint32_t now_ms) {
    const std::string_view layer(a.layer);
    switch (a.kind) {
    case Action::Kind::KnobTurn: {
        const int index = a.index;
        if (index < 0 || a.delta == 0) return;
        if (layer == "mixer") {
            if (index >= int(track_count)) return;
            shell.console(now_ms, [&](Context& c) {
                if (external_control_blocked(c.ui)) return;
                const unsigned base = (c.ui.track / 8u) * 8u;
                const unsigned t = (index < 8) ? ((base + unsigned(index)) % track_count) : unsigned(index);
                const int next = std::clamp(int(c.project.tracks[t].mix.level) + a.delta, 0, 127);
                apply_track_level(c, t, next, index, now_ms, true);
            });
            return;
        }
        bool blocked = false;
        shell.view([&](const Context& c) { blocked = external_control_blocked(c.ui); return 0; });
        if (blocked) return;

        if (index < 8 && shell.console_knob_turn(unsigned(index), a.delta, a.fine, now_ms)) {
            shell.console(now_ms, [&](Context& c) {
                if (external_control_blocked(c.ui)) return;
                const auto play = pad_play_knobs(c.project, c.ui);
                if (!play.on || !play.knobs[size_t(index)].bound()) return;
                const auto& b = play.knobs[size_t(index)];
                mark_controller_knob(c.ui, index, now_ms, nullptr, nullptr, 0.0f, false, uint16_t(b.kind), b.id,
                                     int8_t(c.ui.track % track_count),
                                     int8_t(c.project.tracks[c.ui.track % track_count].last_pad % sampler_pads));
            });
            return;
        }
        if (index < 6) {
            bool handled_plugin = false;
            shell.console(now_ms, [&](Context& c) {
                auto& ui = c.ui;
                const auto win = plugin_window_knobs(c.project, ui, c.pattern());
                if (!win.on) return;
                handled_plugin = true;
                if (external_control_blocked(ui)) return;
                const auto& b = win.knobs[size_t(index)];
                if (!b.bound()) return;
                if (ui.shift) ui.shift_used = true;
                ui.turning = -1;
                if (a.fine) {
                    c.fine_edit(b, a.delta);
                } else {
                    const auto* card = plugin_card(ui.plugin_panel, b.id);
                    if (card && card->steps >= 2) c.apply(b, plugin_param_step(*card, b.value, a.delta));
                    else c.apply(b, std::clamp(b.value + a.delta * 8, b.min, b.max));
                }
                const unsigned shown = plugin_binding_shown(b.id);
                if (shown >= ui.plugin_panel.row * 3u && shown < ui.plugin_panel.row * 3u + 3u) {
                    release(ui.pots[shown - ui.plugin_panel.row * 3u]);
                }
                const auto* card = plugin_card(ui.plugin_panel, b.id);
                if (card) {
                    mark_controller_knob(ui, index, now_ms, card->name, card->text,
                                         float(card->value) / float(plugin_param_max), false,
                                         uint16_t(b.kind), b.id, int8_t(ui.track % track_count), -1);
                } else {
                    mark_controller_knob(ui, index, now_ms, nullptr, nullptr, 0.0f, false,
                                         uint16_t(b.kind), b.id, int8_t(ui.track % track_count), -1);
                }
            });
            if (handled_plugin) return;
        }
        if (index < 3) {
            shell.console_turn(unsigned(index), false, a.delta, a.fine, now_ms);
            shell.console(now_ms, [&](Context& c) {
                if (external_control_blocked(c.ui)) return;
                const auto b = page_bindings(c.project, c.ui, c.pattern(), false)[size_t(index)];
                if (b.bound()) {
                    const unsigned tr = c.ui.track % track_count;
                    const int8_t pad = is_pad_binding(b.kind) ? int8_t(c.project.tracks[tr].last_pad % sampler_pads) : -1;
                    mark_controller_knob(c.ui, index, now_ms, nullptr, nullptr, 0.0f, false,
                                         uint16_t(b.kind), b.id, int8_t(tr), pad);
                }
            });
        } else if (index < 6) {
            bool distinct_shift = false;
            shell.view([&](const Context& c) {
                const unsigned card = unsigned(index - 3);
                const unsigned tr = c.ui.track % track_count;
                const auto& pat = c.patterns.at[tr][c.project.tracks[tr].pattern % pattern_count];
                const auto main_b = page_bindings(c.project, c.ui, pat, false)[card];
                const auto shift_b = page_bindings(c.project, c.ui, pat, true)[card];
                distinct_shift = shift_b.bound() && !(shift_b.kind == main_b.kind && shift_b.id == main_b.id);
                return 0;
            });
            if (!distinct_shift) return;
            shell.console_turn(unsigned(index - 3), true, a.delta, a.fine, now_ms);
            shell.console(now_ms, [&](Context& c) {
                if (external_control_blocked(c.ui)) return;
                const auto b = page_bindings(c.project, c.ui, c.pattern(), true)[size_t(index - 3)];
                if (b.bound()) {
                    const unsigned tr = c.ui.track % track_count;
                    const int8_t pad = is_pad_binding(b.kind) ? int8_t(c.project.tracks[tr].last_pad % sampler_pads) : -1;
                    mark_controller_knob(c.ui, index, now_ms, nullptr, nullptr, 0.0f, false,
                                         uint16_t(b.kind), b.id, int8_t(tr), pad);
                }
            });
        } else if (index == 6) {
            shell.console_turn(3, false, a.delta, a.fine, now_ms);
            shell.console(now_ms, [&](Context& c) {
                if (external_control_blocked(c.ui)) return;
                const auto job = fader_job(c.project, c.ui);
                if (job.binding.bound()) mark_controller_knob(c.ui, 6, now_ms, nullptr, nullptr, 0.0f, false,
                                                              uint16_t(job.binding.kind), job.binding.id,
                                                              int8_t(c.ui.track % track_count), -1);
            });
        } else if (index == 7) {
            shell.console(now_ms, [&](Context& c) {
                if (external_control_blocked(c.ui)) return;
                const unsigned t = c.ui.track % track_count;
                const int next = std::clamp(int(c.project.tracks[t].mix.level) + a.delta, 0, 127);
                apply_track_level(c, t, next, 7, now_ms, false);
            });
        }
        return;
    }
    case Action::Kind::KnobSet: {
        const int index = a.index;
        const int pos = std::clamp(a.value, 0, 127);
        if (index < 0) return;
        if (layer == "mixer") {
            if (index >= int(track_count)) return;
            shell.console(now_ms, [&](Context& c) {
                if (external_control_blocked(c.ui)) return;
                const unsigned base = (c.ui.track / 8u) * 8u;
                const unsigned t = (index < 8) ? ((base + unsigned(index)) % track_count) : unsigned(index);
                apply_track_level(c, t, pos, index, now_ms, true);
            });
            return;
        }
        shell.console(now_ms, [&](Context& c) {
            auto& ui = c.ui;
            if (external_control_blocked(ui)) return;
            if (const auto play = pad_play_knobs(c.project, ui); play.on) {
                if (index >= 8) return;
                const auto& b = play.knobs[size_t(index)];
                if (!b.bound()) return;
                ui.knob_turned = int8_t(index);
                ui.knob_turned_at = now_ms;
                ui.turning = -1;
                c.apply(b, b.at(pos));
                mark_controller_knob(ui, index, now_ms, nullptr, nullptr, 0.0f, false, uint16_t(b.kind), b.id,
                                     int8_t(ui.track % track_count),
                                     int8_t(c.project.tracks[ui.track % track_count].last_pad % sampler_pads));
                return;
            }
            if (index < 6) {
                if (const auto win = plugin_window_knobs(c.project, ui, c.pattern()); win.on) {
                    const auto& b = win.knobs[size_t(index)];
                    if (!b.bound()) return;
                    if (ui.shift) ui.shift_used = true;
                    ui.turning = -1;
                    c.apply(b, b.at(pos));
                    const unsigned shown = plugin_binding_shown(b.id);
                    if (shown >= ui.plugin_panel.row * 3u && shown < ui.plugin_panel.row * 3u + 3u) {
                        release(ui.pots[shown - ui.plugin_panel.row * 3u]);
                    }
                    const auto* card = plugin_card(ui.plugin_panel, b.id);
                    if (card) {
                        mark_controller_knob(ui, index, now_ms, card->name, card->text,
                                             float(card->value) / float(plugin_param_max), false,
                                             uint16_t(b.kind), b.id, int8_t(ui.track % track_count), -1);
                    } else {
                        mark_controller_knob(ui, index, now_ms, nullptr, nullptr, 0.0f, false,
                                             uint16_t(b.kind), b.id, int8_t(ui.track % track_count), -1);
                    }
                    return;
                }
                const bool shifted = index >= 3;
                const unsigned card = unsigned(index % 3);
                const auto main_b = page_bindings(c.project, ui, c.pattern(), false)[card];
                auto bindings = page_bindings(c.project, ui, c.pattern(), shifted);
                if (!ui.browse.up() && ui.page == PageId::Samples &&
                    (bindings[card].kind == Binding::Kind::BrowseStart ||
                     bindings[card].kind == Binding::Kind::BrowseEnd ||
                     bindings[card].kind == Binding::Kind::BrowseZoom) &&
                    c.browse_open(bindings[card].kind == Binding::Kind::BrowseZoom
                                      ? unsigned(bindings[card].id)
                                      : bindings[card].kind == Binding::Kind::BrowseEnd)) {
                    bindings = page_bindings(c.project, ui, c.pattern(), shifted);
                }
                if (focus_handle(ui, bindings[card])) {
                    bindings = page_bindings(c.project, ui, c.pattern(), shifted);
                }
                const auto& b = bindings[card];
                if (!b.bound()) return;
                if (shifted && b.kind == main_b.kind && b.id == main_b.id) return;
                if (shifted) ui.shift_used = true;
                if (ui.seq_held) ui.seq_used = true;
                if (ui.erase) ui.erase_used = true;
                if (ui.levels_held) ui.levels_used = true;
                if (ui.sheet_open && ui.page == PageId::Roll) ui.sheet_open = false;
                if (shifted == ui.shift) {
                    ui.turning = int8_t(card);
                    ui.turned_at = now_ms;
                } else {
                    ui.turning = -1;
                }
                ui.last_pot = int8_t(card);
                ui.last_pot_shift = shifted;
                learn_fader(c, b, card);
                c.apply(b, b.at(pos));
                release(ui.pots[card]);
                const unsigned tr = ui.track % track_count;
                const int8_t pad = is_pad_binding(b.kind) ? int8_t(c.project.tracks[tr].last_pad % sampler_pads) : -1;
                mark_controller_knob(ui, index, now_ms, nullptr, nullptr, 0.0f, false,
                                     uint16_t(b.kind), b.id, int8_t(tr), pad);
            } else if (index == 6) {
                const auto job = fader_job(c.project, ui);
                if (!job.binding.bound()) return;
                ui.fader_moved_at = now_ms;
                c.apply(job.binding, job.binding.at(pos));
                mark_controller_knob(ui, 6, now_ms, nullptr, nullptr, 0.0f, false,
                                     uint16_t(job.binding.kind), job.binding.id,
                                     int8_t(ui.track % track_count), -1);
            } else if (index == 7) {
                apply_track_level(c, ui.track % track_count, pos, 7, now_ms, false);
            }
        });
        return;
    }
    case Action::Kind::Wheel: {
        if (a.delta == 0) return;
        bool ext_shift = false;
        for (const auto& h : ext_holds_) {
            if (h.used && h.shift) {
                ext_shift = true;
                break;
            }
        }
        bool blocked = false;
        bool need_shift = false;
        shell.view([&](const Context& c) {
            blocked = external_control_blocked(c.ui);
            need_shift = a.shift && !c.ui.shift && !ext_shift;
            return 0;
        });
        if (blocked) return;
        if (need_shift) {
            send_button(shell, SurfaceButton::Shift, true, now_ms);
            shell.console(now_ms, [](Context& c) { c.ui.shift_used = true; });
        }
        shell.console_wheel(a.delta, now_ms);
        if (need_shift) send_button(shell, SurfaceButton::Shift, false, now_ms);
        return;
    }
    case Action::Kind::Shift: {
        auto find_hold = [&](uint32_t sid, bool create) -> SourceHolds* {
            SourceHolds* free_slot = nullptr;
            for (auto& h : ext_holds_) {
                if (h.used && h.source_id == sid) return &h;
                if (!h.used && !free_slot) free_slot = &h;
            }
            if (!create || !free_slot) return nullptr;
            *free_slot = {};
            free_slot->used = true;
            free_slot->source_id = sid;
            return free_slot;
        };
        auto any_shift_held = [&]() {
            for (const auto& h : ext_holds_) if (h.used && h.shift) return true;
            return false;
        };
        if (a.down) {
            bool blocked = false;
            shell.view([&](const Context& c) { blocked = external_control_blocked(c.ui); return 0; });
            if (blocked) return;
            auto* slot = find_hold(a.source_id, true);
            if (!slot) return;
            const bool was_any = any_shift_held();
            slot->shift = true;
            if (!was_any) send_button(shell, SurfaceButton::Shift, true, now_ms);
        } else {
            auto* slot = find_hold(a.source_id, false);
            if (!slot || !slot->shift) return;
            slot->shift = false;
            if (!slot->press_mask) slot->used = false;
            if (!any_shift_held()) send_button(shell, SurfaceButton::Shift, false, now_ms);
        }
        return;
    }
    case Action::Kind::Press: {
        const std::string_view ctl(a.control);
        auto blocked_now = [&]() {
            bool blocked = false;
            shell.view([&](const Context& c) { blocked = external_control_blocked(c.ui); return 0; });
            return blocked;
        };
        auto find_hold = [&](uint32_t sid, bool create) -> SourceHolds* {
            SourceHolds* free_slot = nullptr;
            for (auto& h : ext_holds_) {
                if (h.used && h.source_id == sid) return &h;
                if (!h.used && !free_slot) free_slot = &h;
            }
            if (!create || !free_slot) return nullptr;
            *free_slot = {};
            free_slot->used = true;
            free_slot->source_id = sid;
            return free_slot;
        };
        auto any_press_held = [&](uint16_t mask) {
            for (const auto& h : ext_holds_) if (h.used && (h.press_mask & mask)) return true;
            return false;
        };
        auto handle_hold_button = [&](unsigned bit, SurfaceButton btn, bool cancel_tap_on_block) {
            const uint16_t mask = uint16_t(1u << bit);
            if (a.down) {
                if (blocked_now()) return;
                auto* slot = find_hold(a.source_id, true);
                if (!slot) return;
                const bool was_any = any_press_held(mask);
                slot->press_mask |= mask;
                if (!was_any) send_button(shell, btn, true, now_ms);
            } else {
                auto* slot = find_hold(a.source_id, false);
                if (!slot || !(slot->press_mask & mask)) return;
                slot->press_mask &= uint16_t(~mask);
                if (!slot->shift && !slot->press_mask) slot->used = false;
                if (!any_press_held(mask)) {
                    if (cancel_tap_on_block && (a.cleanup_only || blocked_now())) {
                        send_button(shell, btn, false, now_ms, true);
                    } else {
                        send_button(shell, btn, false, now_ms);
                    }
                }
            }
        };
        if (ctl == "wheel_push") {
            handle_hold_button(0, SurfaceButton::WheelPush, true);
        } else if (ctl == "minus") {
            handle_hold_button(1, SurfaceButton::Minus, true);
        } else if (ctl == "plus") {
            handle_hold_button(2, SurfaceButton::Plus, true);
        } else if (ctl == "play") {
            handle_hold_button(3, SurfaceButton::Play, false);
        } else if (ctl == "play_continue") {
            if (a.down && !blocked_now()) shell.console(now_ms, [](Context& c) { if (c.ui.shift) c.ui.shift_used = true; c.play_continue(); });
        } else if (ctl == "stop") {
            handle_hold_button(4, SurfaceButton::Stop, false);
        } else if (ctl == "record") {
            handle_hold_button(5, SurfaceButton::SeqRecord, false);
        } else if (ctl == "sample_record" || ctl == "overdub") {
            handle_hold_button(6, SurfaceButton::SampleRecord, false);
        } else if (ctl == "quantize") {
            if (a.down && !blocked_now()) shell.console(now_ms, [](Context& c) { if (c.ui.shift) c.ui.shift_used = true; c.time_correct(); });
        } else if (ctl == "rec_quantize") {
            if (a.down && !blocked_now()) {
                shell.console(now_ms, [](Context& c) {
                    if (c.ui.shift) c.ui.shift_used = true;
                    auto& settings = c.ui.settings;
                    settings.rec_quantize = !settings.rec_quantize;
                    const std::string said = std::string("Rec Quantize") + (settings.rec_quantize ? " on" : " off");
                    c.notice(ui::Icon::Magnet, said, said);
                    if (c.store) c.store->save_settings(settings.text());
                    if (stock_sequencer()) {
                        c.project.stock_seq.on = true;
                        c.project.stock_seq.rec_quantize = settings.rec_quantize;
                        c.dirty = true;
                    }
                });
            }
        } else if (ctl == "capture") {
            if (a.down && !blocked_now()) shell.console(now_ms, [](Context& c) { if (c.ui.shift) c.ui.shift_used = true; c.capture(); });
        } else if (ctl == "metronome") {
            if (a.down && !blocked_now()) {
                shell.console(now_ms, [](Context& c) {
                    if (c.ui.shift) c.ui.shift_used = true;
                    c.set_click((c.ui.settings.click + 1u) % 3u);
                    static const char* const modes[] {"Metronome off", "Metronome on", "Metronome on rec"};
                    static const char* const stock[] {"Metronome off", "Metronome on", "Metronome: rec"};
                    c.notice(ui::Icon::Metro, modes[c.ui.settings.click % 3u], stock[c.ui.settings.click % 3u]);
                });
            }
        } else if (ctl == "loop") {
            handle_hold_button(7, SurfaceButton::Loop, false);
        } else if (ctl == "tap_tempo") {
            handle_hold_button(8, SurfaceButton::TapTempo, false);
        } else if (ctl == "bank_next") {
            handle_hold_button(9, SurfaceButton::PadBank, true);
        } else if (ctl == "undo") {
            if (a.down && !blocked_now()) shell.console(now_ms, [](Context& c) { c.undo(); });
        } else if (ctl == "redo") {
            if (a.down && !blocked_now()) shell.console(now_ms, [](Context& c) { c.redo(); });
        } else if (ctl == "panic") {
            if (a.down && !blocked_now()) shell.midi_panic(now_ms);
        } else if (ctl == "back") {
            if (a.down && !blocked_now()) shell.console(now_ms, [](Context& c) { c.back(); });
        }
        return;
    }
    case Action::Kind::ReleaseAll: {
        bool had_shift = false;
        uint16_t had_press_mask = 0;
        for (auto& h : ext_holds_) {
            if (!h.used) continue;
            if (h.shift) had_shift = true;
            had_press_mask |= h.press_mask;
            h = {};
        }
        if (had_shift) send_button(shell, SurfaceButton::Shift, false, now_ms);
        static constexpr SurfaceButton kHoldButtons[10] = {
            SurfaceButton::WheelPush,
            SurfaceButton::Minus,
            SurfaceButton::Plus,
            SurfaceButton::Play,
            SurfaceButton::Stop,
            SurfaceButton::SeqRecord,
            SurfaceButton::SampleRecord,
            SurfaceButton::Loop,
            SurfaceButton::TapTempo,
            SurfaceButton::PadBank,
        };
        static constexpr bool kCancelOnBlock[10] = {
            true, true, true, false, false, false, false, false, false, true
        };
        for (unsigned bit = 0; bit < 10; ++bit) {
            if (had_press_mask & uint16_t(1u << bit)) {
                send_button(shell, kHoldButtons[bit], false, now_ms, kCancelOnBlock[bit]);
            }
        }
        return;
    }
    case Action::Kind::None:
        return;
    }
}

} // namespace melodee::controllers
