// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/undo_scope.h"
#include "melodee/shell/mixer_channels.h"
#include "melodee/shell/features.h"
#include "melodee/shell/stage_map.h"
#include "melodee/shell/pattern_name.h"

namespace melodee {
using Kind = Binding::Kind;

namespace {
UndoScope pad_scope(const UiState& ui, const Project& project) {
    const auto& t = project.tracks[ui.track % track_count];
    if (!t.sampled()) return {};
    return {UndoScope::Kind::Pad, uint8_t(ui.track % track_count), uint16_t(t.last_pad % sampler_pads)};
}
UndoScope of(UndoScope::Kind kind, const UiState& ui, unsigned index = 0) { return {kind, uint8_t(ui.track % track_count), uint16_t(index)}; }

} // namespace

MixState mix_of(const Project& p) {
    MixState m {};
    for (unsigned t = 0; t < track_count; ++t) {
        const auto& x = p.tracks[t].mix;
        m.level[t] = x.level; m.pan[t] = x.pan; m.sends[t] = x.sends; m.outs[t] = x.out;
    }
    for (unsigned b = 0; b < bus_count; ++b) m.returns[b] = p.buses[b].level;
    for (unsigned n = 0; n < strip_channels; ++n) m.strips[n] = p.strip(n);
    for (unsigned sub = 0; sub < sub_count; ++sub) {
        const auto& x = p.subs[sub].mix;
        m.sub_level[sub] = x.level; m.sub_pan[sub] = x.pan;
        for (unsigned b = 0; b < bus_count; ++b) m.sub_sends[sub][b] = x.sends[b];
    }
    m.input_wet = p.input_wet;
    return m;
}
SoundState sound_of(const Track& t) {
    SoundState s {};
    s.params = t.params;
    s.mods = t.mods;
    return s;
}
MasterState master_of(const Project& p) {
    MasterState m {};
    m.knob_choice = p.knob_fx.choice; m.knob_kind = p.knob_fx.kind; m.knob_bypass = p.knob_fx.bypass; m.knob_params = p.knob_fx.params;
    m.knob_a = p.knob_fx.a; m.knob_b = p.knob_fx.b; m.knob_morph = p.knob_fx.morph;
    m.compressor = p.compressor; m.stock_comp = p.stock_comp; m.stock_pad_fx = p.stock_pad_fx; m.stock_knob = p.stock_knob; m.pad_fx = p.pad_fx_params; m.flex = p.flex;
    m.punch_depth = p.punch_depth; m.punch_snap = p.punch_snap; m.punch_tail = p.punch_tail; m.punch_quantize = p.punch_quantize;
    m.modulators = p.modulators; m.macros = p.macros; // roadmap P4
    m.knob_pads = p.knob_fx.pads;
    return m;
}
ChopState chop_of(const UiState& ui) {
    ChopState c {};
    c.slices = ui.slices; c.hand = ui.chop_hand; c.mode = uint8_t(ui.chop_mode); c.slice = ui.chop_slice; c.amount = ui.chop_amount;
    c.sample = ui.chop_sample; c.from = ui.chop_from; c.to = ui.chop_to;
    return c;
}
TempoState tempo_of(const Project& p) { return {p.tempo, p.pattern_tempo, p.seq_tempo}; }
UndoScope binding_scope(const Project& project, const UiState& ui, const Binding& b) {
    using S = UndoScope::Kind;
    switch (b.kind) {
    case Kind::Param: case Kind::KitStep: case Kind::ModSource: case Kind::ModDest: case Kind::ModAmount: return of(S::Sound, ui);
    case Kind::Level: case Kind::Pan: case Kind::Send: case Kind::SendBus: case Kind::BusReturn: case Kind::Strip: case Kind::TrackOut: case Kind::SubMix: case Kind::InputWet: return of(S::Mix, ui);
    case Kind::NoteFxValue: return of(S::NoteFx, ui);
    case Kind::FxParam: case Kind::FxKey: return of(S::Chain, ui, unsigned(b.id) / 64);
    // Roadmap P4: a modulator's settings and a macro's targets, with the master's; a macro's turn and the picks are not kept.
    case Kind::ModKind: case Kind::ModShape: case Kind::ModSync: case Kind::ModRate: case Kind::ModInput: case Kind::ModAttack:
    case Kind::ModRelease: case Kind::ModDepth: case Kind::MacroLow: case Kind::MacroHigh: return of(S::Master, ui);
    case Kind::PadPitch: case Kind::PadLevel: case Kind::PadPan: case Kind::PadStart: case Kind::PadEnd: case Kind::PadFine:
    case Kind::PadPlayMode: case Kind::PadGroup: case Kind::PadReverse: case Kind::PadAttack: case Kind::PadDecay: case Kind::PadRelease:
    case Kind::PadSustain: case Kind::PadLoopPoint:
    case Kind::PadLoop: case Kind::PadMono: case Kind::PadLink: case Kind::PadOffset: case Kind::PadVelSense: case Kind::PadDecayFrom:
    case Kind::PadFilterType: case Kind::PadCutoff: case Kind::PadResonance: case Kind::PadFAttack: case Kind::PadFDecay:
    case Kind::PadFSustain: case Kind::PadFRelease: case Kind::PadFAmount: case Kind::PadWarp: case Kind::PadBeats:
    case Kind::LayerLow: case Kind::LayerHigh: case Kind::LayerPitch: case Kind::LayerGain: case Kind::LayerPlayMode: case Kind::PadLoopXfade:
    case Kind::PadColour: case Kind::PadSend: case Kind::PadCloud: case Kind::PadOut: case Kind::PadStep: case Kind::PadFineStep:
    case Kind::ZoneTune: case Kind::ZoneLevel: // round 3 "instrument C": the pad's state holds its trims
        return pad_scope(ui, project);
    case Kind::ChopMode: case Kind::ChopAmount: case Kind::ChopStart: case Kind::ChopEnd: return of(S::Chop, ui);
    case Kind::KnobParam: case Kind::CompAttack: case Kind::CompRelease: case Kind::CompAmount: case Kind::CompBoost:
    case Kind::PadFxParam: case Kind::FlexMode: case Kind::FlexMix: case Kind::PunchDepth: case Kind::PunchSnap: case Kind::PunchTail:
        return of(S::Master, ui);
    case Kind::SongPattern: case Kind::SongLength: return b.id >= 0 ? of(S::Song, ui) : UndoScope {};
    case Kind::Tempo: return of(S::Tempo, ui);
    case Kind::SongTempo: case Kind::SongTempoShape: return of(S::Song, ui); // roadmap P5: the song's tempo lane
    case Kind::StepLength: case Kind::StepVelocity: case Kind::StepChance: case Kind::EventVelocity: case Kind::EventLength:
    case Kind::EventChance: case Kind::StepRatchet: case Kind::StepRamp: case Kind::StepPitchRamp: case Kind::EventRatchet:
    case Kind::EventRamp: case Kind::EventPitchRamp: case Kind::StepCondition: case Kind::EventCondition: case Kind::Lock:
    case Kind::StepSound: case Kind::StepSlice: case Kind::StepPlay:
    case Kind::LaneLength: case Kind::FeelStrength: case Kind::FeelSwing: case Kind::FeelHumanize: case Kind::FeelVelocity:
    case Kind::GrooveFrom: case Kind::GrooveAmount: case Kind::EuclidHits: case Kind::EuclidSteps: case Kind::EuclidRotate: case Kind::EventNudge: case Kind::MarksRamp:
    case Kind::MarksVelocity:
    case Kind::FollowAction: case Kind::FollowOther: case Kind::FollowAfter: case Kind::FollowChance: // roadmap P5: a pattern's follow action
    case Kind::PatternProgram: // a MIDI track's pattern's own program
    case Kind::StockLength: case Kind::StockBars: case Kind::RtSwing: // the stock app's sequence length and RT Swing
    case Kind::PatternLength: case Kind::PatternSteps: case Kind::Division: // issue 172: its length (Free too) and its Q
    case Kind::RegionGain: case Kind::RegionStart: case Kind::RegionEnd: case Kind::RegionFadeIn: case Kind::RegionFadeOut:
    case Kind::RegionReverse: case Kind::RegionWarp: case Kind::RegionBpm: case Kind::RegionSemi: case Kind::RegionFine: // an audio track's take
        return pattern_scope(project, ui);
    // Not kept, each named (no default), so that the compiler asks about a new kind (issue 172).
    // The view, cursors, lists, sheets and what the next note or take will be: nothing of the project.
    case Kind::None: case Kind::Jump: case Kind::Audition: case Kind::SongZoom: case Kind::TrimZoom: case Kind::ChopZoom:
    case Kind::RollZoom: case Kind::BrowseStart: case Kind::BrowseEnd: case Kind::BrowseZoom: case Kind::FileJump: case Kind::PluginJump:
    case Kind::ProjectJump: case Kind::ProjectSort: case Kind::StemsMake: case Kind::NameSuggest: case Kind::NameChar: case Kind::NamePlace: case Kind::NameFolder:
    case Kind::SoundList: case Kind::NewEngine: case Kind::NewSound: case Kind::NewSource: case Kind::NewPort: case Kind::NewChannel:
    case Kind::TrackPick: case Kind::LoopPick: case Kind::LayerPick: case Kind::ZonePick: case Kind::ModPick: case Kind::MacroPick:
    case Kind::EntryLength: case Kind::EntryVelocity: case Kind::EntryChance: case Kind::VaryAmount: case Kind::TcShift: case Kind::TcSwing:
    case Kind::AutoLow: case Kind::AutoHigh: case Kind::AutoStep: case Kind::AutoLayers: case Kind::AutoHold: case Kind::AutoTail:
    case Kind::AutoTap: case Kind::AutoLoop: case Kind::AutoLevel: case Kind::PrintTapPick: case Kind::PrintTailPick:
    case Kind::BuildRoot: case Kind::BuildChord: case Kind::BuildInvert: case Kind::JamFrom: case Kind::JamTo: case Kind::MidiSysexFile:
    case Kind::MotionLane: // turned as the lane's own card, which has its scope
    // The settings, and what records.
    case Kind::Features: case Kind::UsageLog: case Kind::SettingRow: case Kind::MidiRow: case Kind::ClickLevel: case Kind::PreviewLevel:
    case Kind::RecThreshold: case Kind::RecLength: case Kind::RecGain: case Kind::RecSource: case Kind::RecTap:
    case Kind::NoteSound: case Kind::NotePlay: case Kind::NoteBends: case Kind::NoteRange: case Kind::NoteSensitivity: // a clip they rewrite is the take's own step (note_take.cpp)
    case Kind::InputMonitor: case Kind::AudioSource: case Kind::AudioMonitorMode:
    // Played: the wheel, the bend, a macro, a mute, the pattern launched, the Looper.
    case Kind::ModWheel: case Kind::PitchBend: case Kind::MacroValue: case Kind::PadMute: case Kind::TrackMute: case Kind::TrackPattern:
    case Kind::LoopLength: case Kind::LoopLevel: case Kind::LoopFeedback: case Kind::LoopQuantize: case Kind::LoopThen:
    case Kind::LoopPan: case Kind::LoopSend: case Kind::LoopBus: case Kind::LoopSource:
    // Of the project or a whole track, with no scope that holds them.
    case Kind::Root: case Kind::Scale: case Kind::Swing: case Kind::TimeSignature: case Kind::StockSignature: case Kind::StockDivision:
    case Kind::SceneTempo: case Kind::SceneColour: case Kind::TrackSpeed: case Kind::Engine: case Kind::StageSound: case Kind::PluginParam:
    case Kind::PluginTurn: case Kind::Layout: case Kind::Transpose: case Kind::ProgKey: case Kind::ProgVoicing:
    case Kind::LevelsType: case Kind::LevelsLow: case Kind::LevelsHigh: case Kind::MidiPort: case Kind::MidiDrumNote:
    case Kind::ArpMode: case Kind::ArpRate: case Kind::ArpOctaves: case Kind::ArpGate: case Kind::ArpHold: case Kind::ArpOn:
    case Kind::ChordType: case Kind::ChordVoicing: case Kind::ChordInvert: case Kind::ChordOn:
        return {};
    }
    return {};
}

bool print_covers(const std::array<TrackFreeze, track_count>& freeze, const UndoScope& s) {
    using S = UndoScope::Kind;
    const unsigned t = s.track % track_count;
    switch (s.kind) {
    case S::Sound: case S::Pad: case S::NoteFx: return freeze[t].frozen(); // its notes were printed through its MIDI FX
    case S::Pattern: return freeze[t].state == FreezeState::Deep || (freeze[t].frozen() && freeze[t].plays(s.index)); // deep: a clip without a print is silent
    case S::Chain:
        if (s.index < track_count) return freeze[s.index].frozen() && freeze[s.index].tap == PrintTap::PostFx; // Pre FX prints hold no chain
        if (s.index >= pad_chain_base) return freeze[(s.index - pad_chain_base) / sampler_pads % track_count].frozen();
        return false;
    default: return false;
    }
}

UndoScope freeze_scope(const Project& project, const UiState& ui, const Binding& b) {
    switch (b.kind) {
    case Kind::PadColour: return {}; // a pad's colour is not heard: no print holds it
    case Kind::Swing: case Kind::TcShift: case Kind::TcSwing:
        return pattern_scope(project, ui);
    case Kind::TrackSpeed: case Kind::StageSound: case Kind::PluginParam: case Kind::ArpMode: case Kind::ArpRate: case Kind::ArpOctaves:
    case Kind::ArpGate: case Kind::ArpHold: case Kind::ArpOn: case Kind::ChordType: case Kind::ChordVoicing: case Kind::ChordInvert: case Kind::ChordOn:
        return of(UndoScope::Kind::Sound, ui); // the plug-in's values, the arp and chords play into the print
    default: return binding_scope(project, ui, b);
    }
}

UndoScope pattern_scope(const Project& project, const UiState& ui) {
    return of(UndoScope::Kind::Pattern, ui, project.tracks[ui.track % track_count].pattern % pattern_count);
}

UndoScope press_scope(const Project& project, const UiState& ui, SurfaceButton button, bool pad) {
    using S = UndoScope::Kind;
    using B = SurfaceButton;
    if (ui.seq_held) return {}; // the Sequence layer: launches and pages; a copy keeps its own edit (shell/seq_layer.cpp)
    if (!pad && ui.page == PageId::Song && !ui.shift && !ui.song_export && (button == B::Loop || button == B::NoteRepeat)) return of(S::Song, ui); // the brace, the clip's repeats
    if (!pad && (button == B::Loop || (button == B::Chop && ui.shift))) return pad_scope(ui, project);
    if (const int door = fx_door_chain(project, ui); !pad && button == B::Mute && !ui.shift && !ui.mute_latch && !ui.fx_panel && door >= 0)
        return of(S::Chain, ui, unsigned(door)); // a door to a chain ((b) step 6): a tap switches the effect in hand
    if (!pad && (button == B::KnobFx || button == B::Mute || button == B::NoteRepeat || button == B::PadBank || button == B::Play
                 || button == B::Stop || button == B::SeqRecord)) return {}; // modes and the transport, not edits
    switch (ui.page) {
    case PageId::Song: return of(S::Song, ui);
    case PageId::Mixer: // its FX block edits the channel's chain; the master's COMP the printed Compressor
        if (mixer_fx_lit(ui) && channel_chain(mixer_strip(ui)) >= 0) return of(S::Chain, ui, unsigned(channel_chain(mixer_strip(ui))));
        if (mixer_master_comp(ui)) return of(S::Master, ui);
        return of(S::Mix, ui);
    case PageId::Rack: // the input's B3 REC WET is the mixer's, not its chain's
        if (button == B::TopRight && !pad && !ui.shift && !ui.picker_open && !ui.sheet_open && ui.fx_sub == UiState::fx_sub_input) return of(S::Mix, ui);
        return of(S::Chain, ui, page_chain(project, ui));
    case PageId::Bus: case PageId::Master: case PageId::PadFx: return of(S::Chain, ui, page_chain(project, ui));
    case PageId::KnobFx: case PageId::Compressor: case PageId::FlexBeat: case PageId::Punch: return of(S::Master, ui);
    case PageId::Chop: // a pad picks and plays a slice (no step; a take is one, Context::open_take, Erase + pad in it too);
        return pad && (!ui.erase || ui.chop_take_at) ? UndoScope {} : of(S::Chop, ui); // else Erase + pad is a step
    case PageId::Trim: case PageId::PadMix: case PageId::EnvelopePage: case PageId::PadPage: case PageId::PlayPage:
    case PageId::PadFilterPage: case PageId::FilterEnvPage: case PageId::Pads: case PageId::LayersPage:
        return pad_scope(ui, project);
    case PageId::Edit: return of(S::Sound, ui);
    case PageId::Roll: case PageId::StepEdit: return pattern_scope(project, ui); // notes written, toggled, moved
    case PageId::Stage: { // a kit's TRIM: Shift + B1 Loop Lock and Shift + B2 Normalize, as on the old Trim
        if (const int door = fx_door_chain(project, ui); door >= 0 && !pad) return of(S::Chain, ui, unsigned(door)); // FX: ERASE on the effect in hand
        const auto& t = project.tracks[ui.track % track_count];
        bool kit_page = stage_kit_page(stage_page_now(ui, t, stage_skip(project, ui, t)).kind) != PageId::Count;
        return kit_page && ui.shift && !pad ? pad_scope(ui, project) : UndoScope {};
    }
    default: return {};
    }
}

std::string scope_name(const Project& project, const UiState& ui, const UndoScope& s) {
    using S = UndoScope::Kind;
    switch (s.kind) {
    case S::Pad: { char label[4]; pad_label(s.index, label); return label; }
    case S::Mix: return "Mix";
    case S::Chain:
        if (s.index >= pad_chain_base) { char label[4]; pad_label((s.index - pad_chain_base) % sampler_pads, label); return std::string(label) + " FX"; }
        if (s.index == master_chain) return "Master FX";
        if (s.index == input_chain) return "Input FX";
        if (is_sub_chain(s.index)) return "S" + std::to_string(s.index - sub_chain(0) + 1) + " FX";
        if (is_loop_chain(s.index)) return "L" + std::to_string(s.index - loop_chain(0) + 1) + " FX";
        if (s.index >= track_count) return std::string("Bus ") + char('A' + (s.index - track_count) % bus_count) + " FX";
        return "T" + std::to_string(s.index + 1) + " FX";
    case S::Master:
        switch (ui.page) {
        case PageId::Compressor: return "Compressor";
        case PageId::FlexBeat: return "Flex Beat";
        case PageId::Punch: return "Pad FX";
        default: return "Knob FX";
        }
    case S::Sound: return "T" + std::to_string(s.track + 1) + " sound";
    case S::Song: return "Song";
    case S::Chop: return "Chop";
    case S::Tempo: return "Tempo";
    case S::NoteFx: return "T" + std::to_string(s.track + 1) + " MIDI FX";
    case S::Pattern: return "T" + std::to_string(s.track + 1) + " " + pattern_name(s.index);
    default: (void)project; return {};
    }
}

} // namespace melodee
