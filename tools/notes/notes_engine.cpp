// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
//
// The note program Melodee runs beside itself for Record to notes (src/melodee/shell/note_program.h,
// tools/notes/build.py): a network trained on guitar finds where notes begin.
//
//   melodee-notes <model> <sound> <cores>
//
// <model> is the network as tools/notes/convert_model.py writes it. <sound> is mono at 16 kHz, raw 32-bit floats. It
// prints "progress N" (0 to 100) as it goes, then "start SECONDS KEY STRENGTH" for each note (a strength of 1 is a
// note, less a faint one) and "done". What goes wrong is one line on stderr, and it ends with 1.
//
// It takes only what nothing else wants (SCHED_IDLE), of any core: Melodee keeps its own threads on the first, where one
// it starts would stay. It ends with Melodee, and first when memory runs out. It opens no connection: the runtime it ships with has nothing
// in it that could.
#include "melodee/engine/note_sections.h"
#include <onnxruntime_cxx_api.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <stdexcept>
#if defined(__linux__)
#include <csignal>
#include <sched.h>
#include <sys/prctl.h>
#endif

namespace {

std::vector<float> read_sound(const char* path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto bytes = file ? long(file.tellg()) : 0L;
    if (bytes < long(sizeof(float))) throw std::runtime_error("no sound");
    std::vector<float> sound(size_t(bytes) / sizeof(float));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(sound.data()), long(sound.size() * sizeof(float)))) throw std::runtime_error("the sound could not be read");
    return sound;
}

void run(const char* model, const char* sound, int cores) {
    using namespace melodee;
    const std::vector<float> spectrum = note_spectrum(read_sound(sound));
    const unsigned frames = unsigned(spectrum.size() / section_bands);
    Ort::Env env(ORT_LOGGING_LEVEL_FATAL);
    Ort::SessionOptions options;
    options.SetIntraOpNumThreads(std::clamp(cores, 1, 4));
    options.AddConfigEntry("session.intra_op.allow_spinning", "0"); // a thread that waits leaves its core alone
    options.DisableCpuMemArena(); // a third less memory, and no slower
    options.DisableMemPattern();
    Ort::Session session(env, model, options);
    const auto memory = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);
    const int64_t shape[] {1, 1, section_frames, section_bands};
    const char* in = "mel";
    const char* out = "starts";
    std::vector<float> onsets(size_t(frames) * section_keys);
    const auto sections = section_starts(frames);
    for (size_t n = 0; n < sections.size(); ++n) {
        std::printf("progress %d\n", int(100 * n / sections.size()));
        std::fflush(stdout);
        std::vector<float> part = section_input(spectrum, sections[n]);
        const Ort::Value value = Ort::Value::CreateTensor<float>(memory, part.data(), part.size(), shape, 4);
        const auto found = session.Run(Ort::RunOptions {}, &in, &value, 1, &out, 1);
        const size_t count = size_t(section_frames) * section_keys;
        if (found[0].GetTensorTypeAndShapeInfo().GetElementCount() != count) throw std::runtime_error("another model's answer");
        const float* values = found[0].GetTensorData<float>();
        keep_section(std::vector<float>(values, values + count), sections[n], onsets);
    }
    std::printf("progress 100\n");
    for (const auto& s : start_peaks(onsets)) std::printf("start %.4f %d %.3f\n", s.seconds, int(s.key), double(s.strength));
    std::printf("done\n");
}

} // namespace

int main(int count, char** words) {
    if (count != 4) { std::fprintf(stderr, "melodee-notes <model> <sound> <cores>\n"); return 1; }
#if defined(__linux__)
    sched_param idle {};
    sched_setscheduler(0, SCHED_IDLE, &idle); // before the runtime starts its threads, which take it over
    cpu_set_t any;
    CPU_ZERO(&any);
    for (int n = 0; n < 8; ++n) CPU_SET(n, &any);
    sched_setaffinity(0, sizeof any, &any);
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    if (FILE* first = std::fopen("/proc/self/oom_score_adj", "w")) { std::fputs("1000", first); std::fclose(first); }
#endif
    try {
        run(words[1], words[2], std::atoi(words[3]));
        return 0;
    } catch (const std::exception& error) {
        std::string line = error.what();
        std::replace(line.begin(), line.end(), '\n', ' ');
        std::fprintf(stderr, "%s\n", line.c_str());
        return 1;
    }
}
