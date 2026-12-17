// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The words the Name sheet's keys find besides the built-in ones (shell/t9.h): the names of the project, its tracks,
// scenes, markers and samples, of the projects listed and the sounds of one's own; and the words typed and kept before
// (Settings::name_words).
#include "melodee/shell/context.h"
#include "melodee/shell/project_store.h"
#include <cstring>

namespace melodee {

void Context::name_words() {
    auto& book = typer.book;
    const std::string kept = ui.settings.name_words.data();
    if (kept != name_words_read) { book.learn(kept); name_words_read = kept; }
    if (ui.settings.name_abc != typer.abc_kept) typer.abc = typer.abc_kept = ui.settings.name_abc; // settings read since
    ui.name.abc = typer.abc;
    auto use = [&](const char* text, size_t room) { book.use({text, strnlen(text, room)}); };
    use(project.name, sizeof(project.name));
    for (const auto& t : project.tracks) if (t.used()) use(t.name, sizeof(t.name));
    for (const auto& s : project.scenes) use(s.name, sizeof(s.name));
    for (const auto& m : project.song.markers) use(m.name, sizeof(m.name));
    const auto& samples = project.samples;
    for (size_t n = 0; n < samples.size(); ++n) if (samples[n].used()) use(samples[n].name, sizeof(samples[n].name));
    for (const auto& s : user_sounds) use(s.name, sizeof(s.name));
    if (!store) return;
    ProjectStore::View v;
    store->view(v);
    for (const auto& entry : v.entries) book.use(entry.name);
}

void Context::keep_name_words(const std::string& name) {
    typer.book.learn(name);
    auto& kept = ui.settings.name_words;
    std::string all = kept_words(kept.data(), name, kept.size() - 1);
    if (all == kept.data() && ui.settings.name_abc == typer.abc) return;
    ui.settings.name_abc = typer.abc_kept = typer.abc;
    kept.fill(0);
    all.copy(kept.data(), kept.size() - 1);
    name_words_read = all;
    if (store) store->save_settings(ui.settings.text());
}

} // namespace melodee
