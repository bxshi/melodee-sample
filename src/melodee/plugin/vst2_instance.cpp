// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/plugin/vst2_instance.h"
#include "melodee/plugin/host_time.h"
#include "melodee/plugin/idle_gate.h"

#include "melodee/plugin/screen_ids.h"

#include <cstring>
#include <dlfcn.h>
#include <utility>

namespace melodee {
using namespace juce;

namespace
{
// The instance being opened: VSTPluginMain and effOpen call the host before
// the effect pointer is known to us.
thread_local Vst2Instance* opening = nullptr;
thread_local double openingRate = 0.0;
thread_local int openingBlock = 0;
// The plug-in whose processBlock() this thread is in: what another thread sends is not taken.
thread_local const Vst2Instance* playing = nullptr;

// NODELETE: a plug-in with a static C++ runtime (zig's libc++) leaves exit handlers that crash Melodee once unmapped.
void* openLibrary (const File& file)
{
    return dlopen (file.getFullPathName().toRawUTF8(), RTLD_NOW | RTLD_LOCAL | RTLD_NODELETE);
}

vst2::EntryPoint entryPointOf (void* library)
{
    if (auto* main = dlsym (library, "VSTPluginMain"))
        return reinterpret_cast<vst2::EntryPoint> (main);
    return reinterpret_cast<vst2::EntryPoint> (dlsym (library, "main"));
}

AudioChannelSet channelSet (int channels)
{
    return channels == 1 ? AudioChannelSet::mono()
         : channels == 2 ? AudioChannelSet::stereo()
                         : AudioChannelSet::discreteChannels (channels);
}

} // namespace

class Vst2Instance::Parameter final : public AudioPluginInstance::HostedParameter
{
public:
    Parameter (Vst2Instance& owner, int index)
        : owner (owner), index (index), initial (owner.effect->getParameter (owner.effect, index)) {}

    float getValue() const override { return owner.effect->getParameter (owner.effect, index); }
    void setValue (float value) override { owner.effect->setParameter (owner.effect, index, value); }
    float getDefaultValue() const override { return initial; }
    String getName (int maximum) const override { return owner.dispatchString (vst2::op::getParamName, index).substring (0, maximum); }
    String getLabel() const override { return owner.dispatchString (vst2::op::getParamLabel, index); }
    String getParameterID() const override { return String (index); }
    float getValueForText (const String& text) const override { return text.getFloatValue(); }

    // VST2 can only display the current value.
    String getText (float value, int maximum) const override
    {
        if (std::abs (value - getValue()) < 1.0e-6f)
            return owner.dispatchString (vst2::op::getParamDisplay, index).trim().substring (0, maximum);
        return String (value, 3);
    }

private:
    Vst2Instance& owner;
    const int index;
    const float initial;
};

AudioProcessor::BusesProperties Vst2Instance::busesOf (const vst2::Effect& effect)
{
    BusesProperties buses;
    // An effect with four inputs: stereo in and a stereo sidechain in 3 and 4, as VST2 hosts give one.
    if (effect.numInputs == 4 && (effect.flags & vst2::flag::isSynth) == 0)
        buses = buses.withInput ("Input", AudioChannelSet::stereo(), true).withInput ("Sidechain", AudioChannelSet::stereo(), true);
    else if (effect.numInputs > 0)
        buses = buses.withInput ("Input", channelSet (effect.numInputs), true);
    if (effect.numOutputs > 0)
        buses = buses.withOutput ("Output", channelSet (effect.numOutputs), true);
    return buses;
}

bool Vst2Instance::exportsEntryPoint (const File& file, String& error)
{
    void* library = openLibrary (file);
    if (library == nullptr)
    {
        error = dlerror();
        return false;
    }
    const bool found = entryPointOf (library) != nullptr;
    if (! found)
        error = "no VSTPluginMain";
    dlclose (library);
    return found;
}

std::unique_ptr<Vst2Instance> Vst2Instance::load (const File& file, double rate, int block, String& error)
{
    void* library = openLibrary (file);
    if (library == nullptr)
    {
        error = dlerror();
        return {};
    }
    auto entry = entryPointOf (library);
    if (entry == nullptr)
    {
        error = "no VSTPluginMain";
        dlclose (library);
        return {};
    }
    openingRate = rate;
    openingBlock = block;
    auto* effect = entry (&Vst2Instance::hostCallback);
    if (effect == nullptr || effect->magic != vst2::magic)
    {
        error = "VSTPluginMain returned no effect";
        dlclose (library);
        return {};
    }
    if ((effect->flags & vst2::flag::canReplace) == 0 || effect->processReplacing == nullptr)
    {
        error = "plug-in has no processReplacing";
        effect->dispatcher (effect, vst2::op::close, 0, 0, nullptr, 0.0f);
        dlclose (library);
        return {};
    }
    return std::unique_ptr<Vst2Instance> (new Vst2Instance (library, effect, file, rate, block));
}

Vst2Instance::Vst2Instance (void* libraryToOwn, vst2::Effect* effectToOwn, const File& fileLoaded, double r, int b)
    : AudioPluginInstance (busesOf (*effectToOwn)), library (libraryToOwn), effect (effectToOwn),
      file (fileLoaded), rate (r), block (b)
{
    effect->reserved2 = reinterpret_cast<intptr_t> (this);
    opening = this;
    dispatch (vst2::op::open);
    dispatch (vst2::op::setSampleRate, 0, 0, nullptr, (float) rate);
    dispatch (vst2::op::setBlockSize, 0, block);
    opening = nullptr;

    name = dispatchString (vst2::op::getEffectName);
    if (name.isEmpty())
        name = dispatchString (vst2::op::getProductString);
    if (name.isEmpty())
        name = file.getFileNameWithoutExtension();
    vendor = dispatchString (vst2::op::getVendorString);
    midiIn = (effect->flags & vst2::flag::isSynth) != 0
          || dispatch (vst2::op::canDo, 0, 0, (void*) "receiveVstMidiEvent") > 0;
    midiOut = dispatch (vst2::op::canDo, 0, 0, (void*) "sendVstMidiEvent") > 0;

    for (int i = 0; i < effect->numParams; ++i)
        addHostedParameter (std::make_unique<Parameter> (*this, i));

    // Its own screen: only from a plug-in that says it has one, so a vendor call's answer is never taken on trust. The
    // SDK's IDs first, then Melodee's earlier ones (plugin/screen_ids.h).
    screen = sample_host::vst2_screen ([this] (int32_t op, int32_t index, intptr_t value, void* ptr) { return dispatch (op, index, value, ptr); });
    if (screen == nullptr && dispatch (vst2::op::canDo, 0, 0, (void*) legacy_screen::vst2_can_do) == 1)
    {
        auto* table = reinterpret_cast<const sample_screen*> (dispatch (vst2::op::vendorSpecific, legacy_screen::vst2));
        if (sample_host::screen_complete (table))
            screen = table;
    }

    vst2::setTime (timeInfo, false, 0.0, 0.0, 0.0, 120.0, 4, 4); // stopped at the top until the first block says
    midiEvents.resize (std::size (events.events));
    for (size_t i = 0; i < midiEvents.size(); ++i)
        events.events[i] = &midiEvents[i];
}

Vst2Instance::~Vst2Instance()
{
    if (active)
        releaseResources();
    dispatch (vst2::op::close);
    dlclose (library);
}

intptr_t Vst2Instance::dispatch (int32_t opcode, int32_t index, intptr_t value, void* ptr, float opt) const
{
    if (opcode == vst2::op::processEvents) // the audio thread's: never behind the lock
        return effect->dispatcher (effect, opcode, index, value, ptr, opt);
    std::lock_guard<std::recursive_mutex> held (mainLock);
    return effect->dispatcher (effect, opcode, index, value, ptr, opt);
}

bool Vst2Instance::screenDraw (const sample_screen_frame& frame, bool& changed)
{
    std::unique_lock<std::recursive_mutex> held (mainLock, std::try_to_lock);
    if (! held.owns_lock() || screen == nullptr) return false;
    changed = screen->draw (effect, &frame);
    return true;
}

bool Vst2Instance::screenInput (const sample_screen_input& input, bool& used)
{
    std::unique_lock<std::recursive_mutex> held (mainLock, std::try_to_lock);
    if (! held.owns_lock() || screen == nullptr) return false;
    used = screen->input (effect, &input);
    return true;
}

bool Vst2Instance::screenControls (std::array<int, 3>& indices)
{
    std::unique_lock<std::recursive_mutex> held (mainLock, std::try_to_lock);
    if (! held.owns_lock() || screen == nullptr) return false;
    uint32_t ids[3] { SAMPLE_SCREEN_NO_CONTROL, SAMPLE_SCREEN_NO_CONTROL, SAMPLE_SCREEN_NO_CONTROL };
    screen->controls (effect, ids);
    for (size_t k = 0; k < 3; ++k) // a VST2 parameter's ID is its index, as getParameters() has them
        indices[k] = ids[k] != SAMPLE_SCREEN_NO_CONTROL && ids[k] < (uint32_t) effect->numParams ? (int) ids[k] : -1;
    return true;
}

String Vst2Instance::dispatchString (int32_t opcode, int32_t index) const
{
    char text[256] = {};
    dispatch (opcode, index, 0, text);
    text[sizeof (text) - 1] = 0;
    return String::fromUTF8 (text).trim();
}

intptr_t Vst2Instance::hostCallback (vst2::Effect* effect, int32_t opcode, int32_t index, intptr_t value, void* ptr, float)
{
    auto* self = effect != nullptr && effect->reserved2 != 0 ? reinterpret_cast<Vst2Instance*> (effect->reserved2) : opening;
    const auto copy = [ptr] (const char* text) { if (ptr != nullptr) std::strcpy ((char*) ptr, text); return (intptr_t) 1; };

    switch (opcode)
    {
        case vst2::host::version: return vst2::hostVersion;
        case vst2::host::currentId: return effect != nullptr ? effect->uniqueId : 0;
        case vst2::host::getSampleRate: return (intptr_t) (self != nullptr ? self->rate : openingRate);
        case vst2::host::getBlockSize: return self != nullptr ? self->block : openingBlock;
        case vst2::host::getTime: return self != nullptr ? (intptr_t) &self->timeInfo : 0;
        case vst2::host::getVendorString: return copy ("Melodee");
        case vst2::host::getProductString: return copy ("Melodee");
        case vst2::host::getVendorVersion: return 1;
        case vst2::host::getLanguage: return 1;
        case vst2::host::getCurrentProcessLevel: return 0;
        case vst2::host::canDo:
        {
            const char* asked = (const char*) ptr;
            if (sample_host::vst2_host_can_do (asked, true, true) == 1)
                return 1;
            for (const char* yes : { "sendVstEvents", "sendVstMidiEvent", "sendVstTimeInfo", "receiveVstEvents", "receiveVstMidiEvent",
                                     legacy_screen::vst2_can_do, legacy_screen::vst2_keys_can_do })
                if (asked != nullptr && std::strcmp (asked, yes) == 0)
                    return 1;
            return 0;
        }
        case vst2::host::vendorSpecific: // its own screen: a draw asked for, and maybe a block run; the keys it takes (any thread)
            if (sample_host::vst2_host_vendor (index) == sample_host::Vst2ScreenCall::Pads && self != nullptr) { // issue 99
                self->pads.set (static_cast<const uint32_t*> (ptr));
                return 1;
            }
            if ((sample_host::vst2_host_vendor (index) == sample_host::Vst2ScreenCall::Keys || index == legacy_screen::vst2_keys) && self != nullptr) {
                self->keys.store (uint32_t (value), std::memory_order_release);
                return 1;
            }
            if ((sample_host::vst2_host_vendor (index) != sample_host::Vst2ScreenCall::Redraw && index != legacy_screen::vst2) || self == nullptr) return 0;
            self->redraw.store (true, std::memory_order_release);
            if ((value & SAMPLE_SCREEN_RUN) != 0) self->runAsked.store (true, std::memory_order_release);
            return 1;
        case vst2::host::processEvents: // notes it sends, while it is given its events or while it plays
        {
            if (self == nullptr || playing != self || ptr == nullptr) return 0;
            const auto& list = *static_cast<const vst2::Events<1>*> (ptr);
            vst2::MidiEvent* const* sentEvents = list.events;
            for (int32_t i = 0; i < list.count; ++i)
                if (const auto* e = sentEvents[i]; e != nullptr && e->type == vst2::midiEventType)
                    self->sent.midi (e->deltaFrames, (unsigned) self->sentFrames, (uint8_t) e->data[0], (uint8_t) e->data[1], (uint8_t) e->data[2]);
            return 1;
        }
        case vst2::host::automate:
        case vst2::host::idle:
        case vst2::host::ioChanged:
        case vst2::host::updateDisplay:
        case vst2::host::beginEdit:
        case vst2::host::endEdit:
            return 0;
        default:
            if (self != nullptr && opcode >= 0 && opcode < (int32_t) self->unanswered.size())
                self->unanswered[(size_t) opcode] = true;
            return 0;
    }
}

String Vst2Instance::unansweredHostOpcodes() const
{
    StringArray list;
    for (size_t i = 0; i < unanswered.size(); ++i)
        if (unanswered[i])
            list.add (String ((int) i));
    return list.joinIntoString (", ");
}

void Vst2Instance::fillInPluginDescription (PluginDescription& description) const
{
    description.name = description.descriptiveName = name;
    description.pluginFormatName = "VST";
    description.category = (effect->flags & vst2::flag::isSynth) != 0 ? "Synth" : "Effect";
    description.manufacturerName = vendor;
    description.version = String (effect->version);
    description.fileOrIdentifier = file.getFullPathName();
    description.uniqueId = description.deprecatedUid = effect->uniqueId;
    description.isInstrument = (effect->flags & vst2::flag::isSynth) != 0;
    description.numInputChannels = effect->numInputs;
    description.numOutputChannels = effect->numOutputs;
}

void Vst2Instance::prepareToPlay (double newRate, int newBlock)
{
    if (active)
        releaseResources();
    rate = newRate;
    block = newBlock;
    setRateAndBufferSizeDetails (rate, block);
    dispatch (vst2::op::setSampleRate, 0, 0, nullptr, (float) rate);
    dispatch (vst2::op::setBlockSize, 0, block);

    inputs.assign ((size_t) std::max (1, effect->numInputs) * (size_t) block, 0.0f);
    outputs.assign ((size_t) std::max (1, effect->numOutputs) * (size_t) block, 0.0f);
    inputPointers.resize ((size_t) std::max (1, effect->numInputs));
    outputPointers.resize ((size_t) std::max (1, effect->numOutputs));
    for (size_t c = 0; c < inputPointers.size(); ++c)
        inputPointers[c] = inputs.data() + c * (size_t) block;
    for (size_t c = 0; c < outputPointers.size(); ++c)
        outputPointers[c] = outputs.data() + c * (size_t) block;

    timeInfo.sampleRate = rate;
    dispatch (vst2::op::mainsChanged, 0, 1);
    dispatch (vst2::op::startProcess);
    active = true;
    setLatencySamples (std::max (0, (int) effect->initialDelay)); // roadmap P4: delay compensation
}

void Vst2Instance::releaseResources()
{
    if (! active)
        return;
    dispatch (vst2::op::stopProcess);
    dispatch (vst2::op::mainsChanged, 0, 0);
    active = false;
}

void Vst2Instance::reset()
{
    std::lock_guard<std::recursive_mutex> held (mainLock);
    if (! active) return;
    dispatch (vst2::op::stopProcess);
    dispatch (vst2::op::mainsChanged, 0, 0);
    dispatch (vst2::op::mainsChanged, 0, 1);
    dispatch (vst2::op::startProcess);
}

void Vst2Instance::processBlock (AudioBuffer<float>& buffer, MidiBuffer& midi)
{
    const int frames = std::min (buffer.getNumSamples(), block);
    runAsked.store (false, std::memory_order_relaxed); // this block is the one it asked for
    sent.clear();
    sentFrames = frames;
    const auto* outer = std::exchange (playing, this);

    int count = 0;
    for (const auto metadata : midi)
    {
        if (count == (int) midiEvents.size() || metadata.numBytes > 3 || metadata.samplePosition >= frames)
            continue;
        auto& event = midiEvents[(size_t) count++];
        event = {};
        event.type = vst2::midiEventType;
        event.byteSize = sizeof (vst2::MidiEvent);
        event.deltaFrames = metadata.samplePosition;
        std::memcpy (event.data, metadata.data, (size_t) metadata.numBytes);
    }
    if (count > 0)
    {
        events.count = count;
        dispatch (vst2::op::processEvents, 0, 0, &events);
    }

    const auto time = hostTime (getPlayHead());
    vst2::setTime (timeInfo, time.playing, (double) time.samples, time.ppq, time.barStart, time.bpm,
                   time.numerator, time.denominator, time.loopStart, time.loopEnd);
    for (int c = 0; c < effect->numInputs; ++c)
    {
        if (c < buffer.getNumChannels())
            std::memcpy (inputPointers[(size_t) c], buffer.getReadPointer (c), sizeof (float) * (size_t) frames);
        else
            std::memset (inputPointers[(size_t) c], 0, sizeof (float) * (size_t) frames);
    }
    effect->processReplacing (effect, inputPointers.data(), outputPointers.data(), frames);
    playing = outer;
    sent.replace (midi);
    for (int c = 0; c < buffer.getNumChannels(); ++c)
    {
        if (c < effect->numOutputs)
            buffer.copyFrom (c, 0, outputPointers[(size_t) c], frames);
        else
            buffer.clear (c, 0, frames);
    }
}

double Vst2Instance::getTailLengthSeconds() const
{
    const auto samples = dispatch (vst2::op::getTailSize);
    // 0: it does not know (a looper or a freeze among them). 1: none. INT32_MAX: no end, as JUCE's plug-ins say it.
    if (samples <= 0) return IdleGate::unknown_tail_seconds;
    if (samples >= INT32_MAX) return IdleGate::endless_tail;
    return (double) samples / rate;
}

int Vst2Instance::getCurrentProgram()
{
    return (int) dispatch (vst2::op::getProgram);
}

void Vst2Instance::setCurrentProgram (int index)
{
    dispatch (vst2::op::setProgram, 0, index);
}

const String Vst2Instance::getProgramName (int index)
{
    char text[256] = {};
    if (dispatch (vst2::op::getProgramNameIndexed, index, -1, text) == 0 && index == getCurrentProgram())
        dispatch (vst2::op::getProgramName, 0, 0, text);
    text[sizeof (text) - 1] = 0;
    return String::fromUTF8 (text).trim();
}

// Saved as vst2::state (plugin/vst2_abi.h): "MVS2", a kind byte, then the
// plug-in's own chunk or every parameter's value as floats.
void Vst2Instance::getStateInformation (MemoryBlock& state)
{
    if (fxbState)
        return writeFxb (state);
    state.reset();
    state.append (vst2::state::tag, sizeof (vst2::state::tag));
    if ((effect->flags & vst2::flag::programChunks) != 0)
    {
        void* data = nullptr;
        const auto size = dispatch (vst2::op::getChunk, 0, 0, &data);
        state.append (&vst2::state::chunk, 1);
        if (data != nullptr && size > 0)
            state.append (data, (size_t) size);
        return;
    }
    state.append (&vst2::state::parameters, 1);
    for (int i = 0; i < effect->numParams; ++i)
    {
        const float value = effect->getParameter (effect, i);
        state.append (&value, sizeof (value));
    }
}

void Vst2Instance::setStateInformation (const void* data, int size)
{
    if (size >= 28 && std::memcmp (data, "CcnK", 4) == 0)
        return readFxb (static_cast<const uint8*> (data), (size_t) size);
    if (size < 5 || std::memcmp (data, vst2::state::tag, sizeof (vst2::state::tag)) != 0)
        return;
    const auto* bytes = static_cast<const uint8*> (data);
    const auto kind = bytes[4];
    const auto* body = bytes + 5;
    const auto bodySize = size - 5;
    if (kind == vst2::state::chunk || kind == vst2::state::programChunk) // a bank's chunk, or one program's (an MPC preset's)
    {
        dispatch (vst2::op::setChunk, kind == vst2::state::programChunk ? 1 : 0, bodySize, const_cast<uint8*> (body));
        return;
    }
    if (kind != vst2::state::parameters)
        return;
    for (int i = 0; i < std::min (effect->numParams, bodySize / (int) sizeof (float)); ++i)
    {
        float value;
        std::memcpy (&value, body + i * (int) sizeof (float), sizeof (value));
        effect->setParameter (effect, i, value);
    }
}

// JUCE's fxb, big-endian: a header of 'CcnK', a size (0), the kind, the format's version (1), the plug-in's id and
// version and its program count, 128 bytes kept free; then each program ('CcnK', 0, 'FxCk', 1, id, version, the
// parameter count, its name in 28 bytes, the values), or for a plug-in that keeps a chunk the bank's chunk with its size.
// The program in use is written as it is now and the others as switching to each gives them, the program in use then
// set again with its values as they were.
namespace
{
    void putWord (MemoryBlock& out, uint32 word)
    {
        const uint8 bytes[4] { uint8 (word >> 24), uint8 (word >> 16), uint8 (word >> 8), uint8 (word) };
        out.append (bytes, 4);
    }
    void putTag (MemoryBlock& out, const char* tag) { out.append (tag, 4); }
    uint32 wordAt (const uint8* data, size_t at)
    {
        return (uint32) data[at] << 24 | (uint32) data[at + 1] << 16 | (uint32) data[at + 2] << 8 | data[at + 3];
    }
}

void Vst2Instance::writeFxb (MemoryBlock& out)
{
    out.reset();
    const bool chunk = (effect->flags & vst2::flag::programChunks) != 0;
    // A plug-in with no programs is written as one (JUCE wrote it with none, and so no values).
    const int programs = std::max (1, effect->numPrograms);
    putTag (out, "CcnK");
    putWord (out, 0);
    putTag (out, chunk ? "FBCh" : "FxBk");
    putWord (out, 1);
    putWord (out, (uint32) effect->uniqueId);
    putWord (out, (uint32) effect->version);
    putWord (out, (uint32) programs);
    const char future[128] {};
    out.append (future, sizeof (future));
    if (chunk)
    {
        void* data = nullptr;
        const auto size = dispatch (vst2::op::getChunk, 0, 0, &data);
        putWord (out, (uint32) (data != nullptr && size > 0 ? size : 0));
        if (data != nullptr && size > 0)
            out.append (data, (size_t) size);
        return;
    }
    const int params = std::max (0, effect->numParams);
    auto values = [&] { std::vector<float> v ((size_t) params); for (int i = 0; i < params; ++i) v[(size_t) i] = effect->getParameter (effect, i); return v; };
    auto program = [&] (const std::vector<float>& v) {
        MemoryBlock block;
        putTag (block, "CcnK");
        putWord (block, 0);
        putTag (block, "FxCk");
        putWord (block, 1);
        putWord (block, (uint32) effect->uniqueId);
        putWord (block, (uint32) effect->version);
        putWord (block, (uint32) params);
        char name[28] {};
        char text[256] {};
        dispatch (vst2::op::getProgramName, 0, 0, text);
        String::fromUTF8 (text).copyToUTF8 (name, sizeof (name) - 1);
        block.append (name, sizeof (name));
        for (float f : v)
        {
            uint32 bits;
            std::memcpy (&bits, &f, 4);
            putWord (block, bits);
        }
        return block;
    };
    std::vector<MemoryBlock> blocks ((size_t) programs);
    const auto now = values();
    const int current = (int) dispatch (vst2::op::getProgram);
    if (current >= 0 && current < programs)
        blocks[(size_t) current] = program (now);
    for (int i = 0; i < programs; ++i)
    {
        if (i == current)
            continue;
        dispatch (vst2::op::setProgram, 0, i);
        blocks[(size_t) i] = program (values());
    }
    if (programs > 1 || current != 0)
    {
        dispatch (vst2::op::setProgram, 0, current);
        for (int i = 0; i < params; ++i)
            effect->setParameter (effect, i, now[(size_t) i]);
    }
    for (const auto& block : blocks)
        out.append (block.getData(), block.getSize());
}

bool Vst2Instance::readFxbProgram (const uint8* data, size_t size, size_t at)
{
    if (at + 56 > size || std::memcmp (data + at, "CcnK", 4) != 0 || std::memcmp (data + at + 8, "FxCk", 4) != 0)
        return false;
    const size_t count = std::min<size_t> (wordAt (data, at + 24), (size - at - 56) / 4);
    if (effect->numPrograms > 0)
    {
        char name[29] {};
        std::memcpy (name, data + at + 28, 28);
        dispatch (vst2::op::setProgramName, 0, 0, name);
    }
    for (size_t i = 0; i < count && i < (size_t) std::max (0, effect->numParams); ++i)
    {
        const uint32 bits = wordAt (data, at + 56 + 4 * i);
        float value;
        std::memcpy (&value, &bits, 4);
        effect->setParameter (effect, (int32_t) i, value);
    }
    return true;
}

void Vst2Instance::readFxb (const uint8* data, size_t size)
{
    if (std::memcmp (data + 8, "FxCk", 4) == 0)
    {
        readFxbProgram (data, size, 0);
        return;
    }
    if (std::memcmp (data + 8, "FBCh", 4) == 0 || std::memcmp (data + 8, "FPCh", 4) == 0)
    {
        const bool bank = data[10] == 'C';
        const size_t at = bank ? 156 : 56; // the chunk's size: after the bank's free bytes, or the program's name
        if (at + 4 > size)
            return;
        const size_t length = std::min<size_t> (wordAt (data, at), size - at - 4);
        dispatch (vst2::op::setChunk, bank ? 0 : 1, (intptr_t) length, const_cast<uint8*> (data + at + 4));
        return;
    }
    if (std::memcmp (data + 8, "FxBk", 4) != 0 || size < 156 + 56)
        return;
    const int programs = (int) wordAt (data, 24);
    const size_t length = 56 + (size_t) wordAt (data, 156 + 24) * 4;
    const int current = (int) dispatch (vst2::op::getProgram);
    for (int i = 0; i < programs; ++i)
    {
        if (i == current)
            continue;
        if (156 + (size_t) i * length >= size)
            return;
        dispatch (vst2::op::setProgram, 0, i);
        readFxbProgram (data, size, 156 + (size_t) i * length);
    }
    if (programs > 1)
        dispatch (vst2::op::setProgram, 0, current);
    if (current >= 0 && current < std::max (programs, 1))
        readFxbProgram (data, size, 156 + (size_t) current * length);
}

} // namespace melodee
