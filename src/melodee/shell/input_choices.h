// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/model/input_config.h"
#include "melodee/model/project.h"
#include "melodee/shell/app_profile.h"
#include <algorithm>
#include <array>
#include <cstdint>

// K1 Source on Record and Input Config: the eight inputs, then each track
// that makes a sound of its own (a synth, the 909, another kit), as the old
// plugins listed their synths after the MPC's inputs. The kit a take goes
// onto is left out (it cannot record itself), and so are empty and MIDI
// tracks. A code is an InputSource below Track, else Track + the track.
namespace melodee {

constexpr unsigned input_track_code = unsigned(InputSource::Track);

inline unsigned input_code(const InputConfig& in) {
    return in.source == InputSource::Track ? input_track_code + in.track % track_count : unsigned(in.source);
}
inline bool sounding_track(const Track& t) { return t.engine != EngineKind::None && t.engine != EngineKind::Midi; }

// Sample Record there makes a clip of the notes heard (shell/note_take.cpp), not a sample.
inline bool note_take_track(const Track& t) {
    return app_profile().record_notes && !stock_record()
        && (t.engine == EngineKind::Plugin || t.engine == EngineKind::Keygroup || t.engine == EngineKind::Midi);
}

// How far its notes bend, in semitones: the setting, to match the synth's own; a keygroup's is always 2.
inline unsigned note_bend_range(const Track& t, const NoteTake& take) {
    return t.engine == EngineKind::Keygroup ? 2 : note_ranges[take.range % note_ranges.size()];
}

// Record's KNOB FX (Shift + B2) lit: Knob FX is put on the input and Knob FX itself is on, so it is heard there.
inline bool rec_fx_heard(const InputConfig& in, const KnobFx& k) { return in.fx && k.active(); }

struct InputChoices {
    std::array<uint8_t, input_track_code + track_count> codes {};
    unsigned count = 0;
    unsigned index_of(unsigned code) const {
        for (unsigned n = 0; n < count; ++n) if (codes[n] == code) return n;
        return 0;
    }
    unsigned code_at(int index) const { return codes[unsigned(std::clamp(index, 0, int(count) - 1))]; }
};

// `selected`: the track in view (where a take goes onto it, it is not a source). The code in use stays
// listed even when its track no longer sounds, so the knob shows where it is.
inline InputChoices input_choices(const Project& project, unsigned selected, const InputConfig& in) {
    InputChoices out;
    for (unsigned s = 0; s < input_track_code; ++s) out.codes[out.count++] = uint8_t(s);
    unsigned now = input_code(in);
    const auto& own = project.tracks[selected % track_count];
    const bool takes = own.engine == EngineKind::Sampler || note_take_track(own);
    for (unsigned t = 0; t < track_count; ++t) {
        bool usable = sounding_track(project.tracks[t]) && !(takes && t == selected % track_count);
        if (usable || input_track_code + t == now) out.codes[out.count++] = uint8_t(input_track_code + t);
    }
    return out;
}

} // namespace melodee
