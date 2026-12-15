// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/engine/audio_notes.h"
#include "melodee/shell/sample_memory.h"
#include <string>
#include <vector>

// Record to notes, SOUND on Guitar or Piano: the program that finds where notes begin with a trained network (melodee-notes,
// tools/notes/notes_engine.cpp), run beside Melodee as the stem separator is (shell/stems.h). It is in the notes folder
// of the card folder the app was copied from, its library and its networks beside it (shell/stems_find.h). The card is
// mounted noexec, so the program and its library are copied into RAM, run there, and taken away after.
namespace melodee {

// The file of the network for a SOUND; null for one without.
const char* note_network(NoteSound sound);

enum class NoteProgramEnd {
    Done,
    Stopped,  // called off (HearStatus::stop)
    NotThere, // no program, or not that network beside it
    NoMemory,
    Failed,   // it did not start, stopped with an error, said something else or nothing for too long
};
struct NoteProgram {
    std::string card_top;       // the card's top folder
    const char* network = "guitar.onnx"; // note_network()'s
    unsigned cores = 3;         // it runs on what nothing else wants of them
    double patience = 60;       // seconds without a word from it; a section takes 4 to 7 on the MPC
    bool (*room)(uint64_t) = [](uint64_t bytes) { return memory_for(bytes); };
};
constexpr uint64_t note_program_memory = uint64_t(350) << 20; // with its copy in RAM

// For the thread that waits (shell/note_job.h). `sound16k` as engine/note_sections.h's sound_16k() gives it. `out` has
// the starts when it is Done, else nothing. $MELODEE_NOTES_PROGRAM and $MELODEE_NOTES_WORK: another program, another
// folder for its copy.
NoteProgramEnd run_note_program(const NoteProgram& where, const std::vector<float>& sound16k, std::vector<NoteStart>& out, HearStatus* status);

} // namespace melodee
