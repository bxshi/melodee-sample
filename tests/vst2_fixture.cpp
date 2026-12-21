// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// A small VST2 plug-in for tests/vst2_host.cpp, on Melodee's own VST2 interface (plugin/vst2_abi.h): Test Tone, an
// instrument whose output is its Level on both channels, with Level and Wave parameters, and its own screen
// (sdk/melodee-screen/melodee_screen.h): a bar as wide as Level in the track's colour over a dark page. The wheel turns
// Level a hundredth a detent (it asks the host for a draw and a block), Push steps Wave, Minus / Plus are not its; K1
// Level, K2 Wave, K3 nothing.
//
// With FIXTURE_NO_SCREEN set it says it has no screen (effCanDo), yet answers the vendor call with junk, as plug-ins
// that answer every vendor call do: the host must not take that as a screen.
//
// With FIXTURE_NOTES set it is Test Notes instead, a MIDI effect with no audio: every note back 7 semitones up at its
// own frame, sent while it is given the notes (processEvents) on channel 1, from processReplacing on channel 2, from a
// thread of its own on channel 3. CC 20 sends 600 starts and then the end of the first; CC 21 a start before the block
// and one far past it; CC 22 its sample rate as a key, in kHz; CC 123 key 101 started and ended. And a note of
// its own, key 100 at frame 100 of every tenth block, ended in the next.
//
// With FIXTURE_LOOP set it is Test Loop instead, an effect: once it has heard something it plays a quarter second of its
// Level about once a second for ever, whatever comes in, until it is switched off (effMainsChanged 0), which it notes as
// a line in the file FIXTURE_LOOP names.
//
// FIXTURE_TAIL is what it answers to effGetTailSize, 0 (as a plug-in that does not answer) when it is not set.
#include "melodee/plugin/vst2_abi.h"
#include <melodee_screen.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <thread>
#include <vector>

namespace {
struct Tone {
    vst2::Effect effect {};
    vst2::HostCallback host = nullptr;
    float level = 0.5f, wave = 0.0f;
    int drawnBar = -1;
    float rate = 0;
    bool looping = false;               // Test Loop: it has heard something,
    int32_t at = 0;                     // and the frame of its loop
    unsigned blocks = 0;                // Test Notes: blocks run,
    std::vector<vst2::MidiEvent> later; // and what processReplacing sends
};
Tone& of(vst2::Effect* e) { return *static_cast<Tone*>(e->object); }
Tone& of(const void* e) { return of(static_cast<vst2::Effect*>(const_cast<void*>(e))); }
vst2::TimeInfo heard {}; // the host's time as the last block of Test Tone read it
int hostScreen = -1; // what the host answered to canDo("melodeeScreen") at open

bool screenDraw(const void* plugin, const melodee_screen_frame_t* frame) {
    auto& t = of(plugin);
    int bar = int(std::lround(t.level * frame->width));
    if (!frame->redraw_all && bar == t.drawnBar) return false;
    for (uint32_t y = 0; y < frame->height; ++y)
        for (uint32_t x = 0; x < frame->width; ++x)
            frame->pixels[y * frame->stride + x] = y < 10 && int(x) < bar ? frame->colour : 0x101010u;
    t.drawnBar = bar;
    return true;
}
bool screenInput(const void* plugin, const melodee_screen_input_t* in) {
    auto& t = of(plugin);
    if (in->kind == MELODEE_SCREEN_WHEEL) t.level = std::clamp(t.level + float(in->value) * 0.01f, 0.0f, 1.0f);
    else if (in->kind == MELODEE_SCREEN_PUSH) t.wave = t.wave > 0.5f ? 0.0f : 1.0f;
    else if (in->kind == MELODEE_SCREEN_MUTE) t.level = 0.0f;
    else return false;
    // Push: its page takes Mute from now on; Mute (Level to 0): no longer.
    t.host(&t.effect, vst2::host::vendorSpecific, MELODEE_SCREEN_VST2_KEYS, in->kind == MELODEE_SCREEN_PUSH ? MELODEE_SCREEN_KEY_MUTE : 0, nullptr, 0.0f);
    t.host(&t.effect, vst2::host::vendorSpecific, MELODEE_SCREEN_VST2, MELODEE_SCREEN_RUN, nullptr, 0.0f);
    return true;
}
void screenControls(const void*, uint32_t ids[3]) {
    ids[0] = 0;
    ids[1] = 1;
    ids[2] = MELODEE_SCREEN_NO_CONTROL;
}
const melodee_screen_t screen {screenDraw, screenInput, screenControls};

vst2::MidiEvent message(int32_t at, int status, int data1, int data2) {
    vst2::MidiEvent e {};
    e.type = vst2::midiEventType;
    e.byteSize = sizeof(e);
    e.deltaFrames = at;
    e.data[0] = char(status); e.data[1] = char(data1); e.data[2] = char(data2);
    return e;
}
// At most 7 events, after one that is not MIDI (a system exclusive's type).
void send(Tone& t, std::initializer_list<vst2::MidiEvent> list) {
    auto other = message(0, 0x90, 1, 1);
    other.type = 6;
    vst2::Events<8> events {};
    events.events[events.count++] = &other;
    for (auto& e : list) events.events[events.count++] = const_cast<vst2::MidiEvent*>(&e);
    t.host(&t.effect, vst2::host::processEvents, 0, 0, &events, 0.0f);
}
void takeNotes(Tone& t, const vst2::Events<1>& list) {
    auto* const* events = list.events;
    for (int32_t n = 0; n < list.count; ++n) {
        auto e = *events[n];
        const int kind = e.data[0] & 0xf0, channel = e.data[0] & 0x0f;
        if (kind == 0xb0 && e.data[1] == 20) {
            for (int k = 0; k < 600; ++k) send(t, {message(0, 0x90, k % 100, 127)});
            send(t, {message(3, 0x90, 0, 0)}); // an end as a start without velocity
        }
        if (kind == 0xb0 && e.data[1] == 21) send(t, {message(5000, 0x90, 50, 127), message(-5, 0x90, 51, 127)});
        if (kind == 0xb0 && e.data[1] == 22) send(t, {message(0, 0x90, int(t.rate / 1000), 127)});
        if (kind == 0xb0 && channel == 0 && e.data[1] == 123) send(t, {message(0, 0x90, 101, 127), message(1, 0x80, 101, 0)});
        if (kind == 0x80 || kind == 0x90) e.data[1] = char(e.data[1] + 7);
        if (channel == 1) t.later.push_back(e);
        else if (channel == 2) std::thread([&] { send(t, {e}); }).join();
        else send(t, {e});
    }
}
void playNotes(vst2::Effect* e, float**, float**, int32_t) {
    auto& t = of(e);
    if (t.blocks && t.blocks % 10 == 0) send(t, {message(0, 0x80, 100, 0)});
    if (++t.blocks % 10 == 0) send(t, {message(100, 0x90, 100, 64)});
    for (const auto& m : t.later) send(t, {m});
    t.later.clear();
}

void copy(void* ptr, const char* text) { std::snprintf(static_cast<char*>(ptr), 64, "%s", text); }

intptr_t dispatcher(vst2::Effect* e, int32_t opcode, int32_t index, intptr_t value, void* ptr, float opt) {
    auto& t = of(e);
    const bool notes = e->numOutputs == 0;
    const bool shown = std::getenv("FIXTURE_NO_SCREEN") == nullptr && !notes;
    const auto asked = [ptr](const char* what) { return ptr && !std::strcmp(static_cast<const char*>(ptr), what); };
    switch (opcode) {
    case vst2::op::open:
        hostScreen = int(t.host(e, vst2::host::canDo, 0, 0, (void*) MELODEE_SCREEN_VST2_CANDO, 0.0f));
        return 0;
    case vst2::op::close: delete &t; return 0;
    case vst2::op::setSampleRate: t.rate = opt; return 0;
    case vst2::op::getEffectName: copy(ptr, notes ? "Test Notes" : "Test Tone"); return 1;
    case vst2::op::getVendorString: copy(ptr, "Melodee"); return 1;
    case vst2::op::getParamName: copy(ptr, index == 0 ? "Level" : "Wave"); return 0;
    case vst2::op::getParamDisplay: {
        char text[32];
        if (index == 0) std::snprintf(text, sizeof(text), "%d %%", int(std::lround(t.level * 100)));
        else std::snprintf(text, sizeof(text), "%s", t.wave > 0.5f ? "Square" : "Sine");
        copy(ptr, text);
        return 0;
    }
    case vst2::op::mainsChanged:
        if (const char* log = std::getenv("FIXTURE_LOOP"); log && !value) {
            t.looping = false;
            if (auto* f = std::fopen(log, "a")) { std::fputs("cleared\n", f); std::fclose(f); }
        }
        return 0;
    case vst2::op::getTailSize: {
        const char* tail = std::getenv("FIXTURE_TAIL");
        return tail ? intptr_t(std::atoll(tail)) : 0;
    }
    case vst2::op::canDo:
        if (asked(MELODEE_SCREEN_VST2_CANDO)) return shown ? 1 : 0;
        if (asked("sendVstMidiEvent") || asked("receiveVstMidiEvent")) return notes ? 1 : -1;
        return 0;
    case vst2::op::processEvents: if (notes) takeNotes(t, *static_cast<const vst2::Events<1>*>(ptr)); return 1;
    case vst2::op::vendorSpecific:
        if (index != MELODEE_SCREEN_VST2) return 0;
        return shown ? reinterpret_cast<intptr_t>(&screen) : 1; // junk where it has none
    default: return 0;
    }
}
void setParameter(vst2::Effect* e, int32_t index, float value) { (index == 0 ? of(e).level : of(e).wave) = value; }
float getParameter(vst2::Effect* e, int32_t index) { return index == 0 ? of(e).level : of(e).wave; }
void processReplacing(vst2::Effect* e, float**, float** outputs, int32_t frames) {
    if (const auto* time = reinterpret_cast<const vst2::TimeInfo*>(of(e).host(e, vst2::host::getTime, 0, 0, nullptr, 0.0f))) heard = *time;
    for (int32_t f = 0; f < frames; ++f) outputs[0][f] = outputs[1][f] = of(e).level;
}
void playLoop(vst2::Effect* e, float** inputs, float** outputs, int32_t frames) {
    auto& t = of(e);
    for (int32_t f = 0; f < frames; ++f) {
        if (!t.looping && std::fabs(inputs[0][f]) > 0.001f) { t.looping = true; t.at = 0; }
        outputs[0][f] = outputs[1][f] = t.looping && t.at < 12000 ? t.level : 0.0f;
        t.at = (t.at + 1) % 48000;
    }
}
} // namespace

extern "C" {
__attribute__((visibility("default"))) vst2::Effect* VSTPluginMain(vst2::HostCallback host) {
    auto* t = new Tone;
    t->host = host;
    auto& e = t->effect;
    e.magic = vst2::magic;
    e.dispatcher = dispatcher;
    e.setParameter = setParameter;
    e.getParameter = getParameter;
    e.numPrograms = 0;
    e.numParams = 2;
    e.numInputs = 0;
    e.numOutputs = 2;
    e.flags = vst2::flag::canReplace | vst2::flag::isSynth;
    e.object = t;
    e.uniqueId = ('T' << 24) | ('s' << 16) | ('T' << 8) | 'n';
    e.version = 1;
    e.processReplacing = processReplacing;
    if (std::getenv("FIXTURE_NOTES")) {
        e.numParams = e.numOutputs = 0;
        e.flags = vst2::flag::canReplace;
        e.processReplacing = playNotes;
    }
    if (std::getenv("FIXTURE_LOOP")) {
        e.numInputs = e.numOutputs = e.numParams = 2; // with FIXTURE_NOTES set too
        e.flags = vst2::flag::canReplace;
        e.processReplacing = playLoop;
    }
    return &e;
}
// What the host answered to canDo("melodeeScreen") when the last one opened: 1 yes.
__attribute__((visibility("default"))) int fixture_host_screen() { return hostScreen; }
__attribute__((visibility("default"))) void fixture_time(vst2::TimeInfo* out) { *out = heard; }
}
