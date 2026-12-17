// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/screen_reader.h"
#include <cctype>

namespace melodee {

namespace {

void add(std::string& text, const std::string& part) {
    if (part.empty()) return;
    if (!text.empty()) text += ' ';
    text += part;
    if (text.back() != '.' && text.back() != '?' && text.back() != '!') text += '.';
}

} // namespace

std::string ScreenReader::next(const View& now, uint32_t at, const char* quit_hint) {
    if (!(now == seen)) {
        seen = now;
        changed = at;
    }
    if (started && seen == said) return {};
    if (at - changed < debounce_ms) return {};
    std::string text;
    if (!started) {
        started = true;
        add(text, "Melodee");
        add(text, speakable(seen.view));
        add(text, speakable(seen.track));
        add(text, quit_hint ? quit_hint : "");
    } else if (seen.view != said.view) {
        add(text, speakable(seen.view));
        add(text, speakable(seen.track));
    } else if (seen.track != said.track) {
        add(text, speakable(seen.track));
    }
    if (!seen.knob.empty() && seen.knob != said.knob) add(text, speakable(seen.knob));
    if (!seen.message.empty() && seen.message != said.message) add(text, speakable(seen.message));
    said = seen;
    return text;
}

std::string ScreenReader::page_name(PageId page) {
    switch (page) {
    case PageId::Stage: return "Play";
    case PageId::Keys: return "Keys and Scale";
    case PageId::Sounds: return "Sounds";
    case PageId::Edit: return "Edit";
    case PageId::Roll: return "Piano roll";
    case PageId::Motion: return "Motion";
    case PageId::Patterns: return "Clips";
    case PageId::Song: return "Song";
    case PageId::InputConfig: return "Audio input";
    case PageId::Rack: return "Effect chain";
    case PageId::Sends: return "Sends";
    case PageId::Bus: return "Bus effects";
    case PageId::Master: return "Master effects";
    case PageId::Pads: return "Pads";
    case PageId::Samples: return "Load sample";
    case PageId::Trim: return "Trim";
    case PageId::Chop: return "Chop";
    case PageId::Record: return "Sampling";
    case PageId::Project: return "Projects";
    case PageId::Tempo: return "Tempo";
    case PageId::PadPage: return "Pad";
    case PageId::PlayPage: return "Pad play";
    case PageId::EnvelopePage: return "Envelope";
    case PageId::FilterPage: return "Filter";
    case PageId::FollowPage: return "Follow";
    case PageId::CloudPage: return "Cloud";
    case PageId::Punch: return "Pad FX";
    case PageId::SettingsPage: return "Setup";
    case PageId::System: return "System";
    case PageId::Network: return "Network";
    case PageId::PadFx: return "Pad effects";
    case PageId::TimeCorrect: return "Quantize";
    case PageId::StepEdit: return "Step edit";
    case PageId::PadMix: return "Pad mix";
    case PageId::PadFilterPage: return "Pad filter";
    case PageId::FilterEnvPage: return "Filter envelope";
    case PageId::KnobFx: return "Knob FX";
    case PageId::Compressor: return "Compressor";
    case PageId::FlexBeat: return "Flex Beat";
    case PageId::FaderPage: return "Fader";
    case PageId::MidiConfig: return "MIDI settings";
    case PageId::CardAccess: return "Card access";
    case PageId::Tracks: return "Tracks";
    case PageId::Looper: return "Looper";
    case PageId::Plugins: return "Load plug-in";
    case PageId::Modules: return "Get more";
    case PageId::PluginPresets: return "Presets";
    case PageId::LayersPage: return "Layers";
    case PageId::ModPage: return "Modulators";
    case PageId::Print: return "Print";
    case PageId::Scenes: return "Scenes";
    case PageId::AutoSample: return "Auto sample";
    case PageId::Stems: return "Stems";
    case PageId::Mixer: return "Mixer";
    case PageId::Overview: return "Set overview";
    case PageId::Workflow: return "Workflow";
    default: return "Page";
    }
}

std::string ScreenReader::speakable(const std::string& text) {
    std::string out;
    size_t n = 0;
    while (n < text.size()) {
        if (std::isspace(static_cast<unsigned char>(text[n]))) {
            if (!out.empty() && out.back() != ' ') out += ' ';
            ++n;
            continue;
        }
        size_t end = n;
        while (end < text.size() && !std::isspace(static_cast<unsigned char>(text[end]))) ++end;
        std::string word = text.substr(n, end - n);
        size_t letters = 0, capitals = 0;
        for (char c : word) {
            letters += std::isalpha(static_cast<unsigned char>(c)) != 0;
            capitals += std::isupper(static_cast<unsigned char>(c)) != 0;
        }
        if (letters >= 4 && capitals == letters)
            for (char& c : word) c = char(std::tolower(static_cast<unsigned char>(c)));
        out += word;
        n = end;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

} // namespace melodee
