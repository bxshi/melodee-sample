// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The question asked before an erase or a loss (shell/ask.cpp), over the
// page, as one template: the question in words ("Clear pattern 2?"), one or
// two short plain lines saying what goes and whether undo brings it back,
// what it is about as a chip at the foot, and the undo keys when it can be
// undone; B1 CANCEL, B3 the verb in REC.
#include "melodee/pages/ask_words.h"
#include "melodee/pages/common.h"
#include "melodee/engine/engine_info.h"
#include "melodee/shell/app_profile.h"
#include "melodee/shell/ask.h"
#include "melodee/shell/bindings.h"
#include "melodee/shell/delete_jobs.h"
#include "melodee/shell/module_list.h"
#include "melodee/shell/step_edit.h"
#include "melodee/shell/update.h"
#include "melodee/ui/widgets.h"
#include "melodee/shell/pattern_name.h"

namespace melodee {
using namespace ui;

namespace {



// "1 note", "24 notes".
juce::String count_of(unsigned n, const char* one, const char* many) { return juce::String(n) + " " + (n == 1 ? one : many); }

} // namespace

bool ask_words(const Snapshot& s, AskWords& words) {
    using Ask = UiState::Ask;
    const auto& t = s.track();
    unsigned track = s.ui.track % track_count, playing = t.pattern % pattern_count;
    words = AskWords {};
    ConfirmSheet& sheet = words.sheet;
    juce::String& verb = words.verb;
    juce::String& cancel = words.cancel;
    juce::String& middle = words.middle; // B2, a second way to do it (New project's KIT)
    Icon& verb_glyph = words.verb_glyph;
    juce::Colour& accent = words.accent; // the verb's: red for a loss
    const juce::String undo_line = "Undo brings them back.";
    switch (s.ui.ask) {
    case Ask::EraseKeyEvents: { // Erase + a pad
        unsigned count = 0;
        for (const auto& e : s.pattern.events) count += e.key == s.ui.ask_target;
        juce::String pad(key_label(t, int(s.ui.ask_target)));
        if (key_is_pad(t, int(s.ui.ask_target)) && stock_sequencer()) { // a kit pad in the stock app's sequencer (sample-purist): its words
            sheet.title = "Erase Events";
            sheet.lines = {"Erase all events for Pad " + pad + "?", count_of(count, "note", "notes") + ". " + (count == 1 ? "Undo brings it back." : undo_line)};
        } else {
            sheet.title = key_is_pad(t, int(s.ui.ask_target)) ? "Erase pad " + pad + "?" : "Erase " + pad + " here?";
            sheet.lines = {(count == 1 ? juce::String("Its note") : "Its " + count_of(count, "note", "notes")) + " in this clip go" + (count == 1 ? "es." : "."),
                           count == 1 ? juce::String("Undo brings it back.") : undo_line};
        }
        sheet.chip = juce::String(pattern_name(playing));
        sheet.chip_colour = colour_of(s);
        sheet.name = "TRACK " + juce::String(track + 1);
        sheet.undo = true;
        break;
    }
    case Ask::EraseLane: { // Erase + a pot on Motion
        unsigned moves = s.pattern.lane_points(lane_param(int(s.ui.ask_target)), lane_pad(int(s.ui.ask_target))); // the selected pattern's
        sheet.icon = Icon::Motion;
        sheet.title = "Erase this lane?";
        sheet.lines = {count_of(moves, "move", "moves") + " of " + name_case(juce::String(lane_name(t, int(s.ui.ask_target), &s.project))) + (moves == 1 ? " goes." : " go."),
                       moves == 1 ? juce::String("Undo brings it back.") : undo_line};
        sheet.chip = juce::String(pattern_name(playing));
        sheet.chip_colour = colour_of(s);
        sheet.name = "TRACK " + juce::String(track + 1);
        sheet.undo = true;
        break;
    }
    case Ask::ClearPattern: { // Seq held + Erase + a pad
        unsigned pattern = unsigned(s.ui.ask_target) % pattern_count;
        unsigned notes = s.sketches[track][pattern].count, moves = s.sketches[track][pattern].moves;
        const bool take = s.sketches[track][pattern].audio.used(); // an audio track's (issue 135)
        juce::String what = take && !notes ? juce::String("Its audio") : count_of(notes, "note", "notes");
        if (take && notes) what += " and its audio";
        if (moves) what += " and " + count_of(moves, "motion move", "motion moves");
        const bool one = take ? !notes && !moves : notes + moves == 1;
        sheet.title = "Clear clip " + juce::String(pattern_cell_name(pattern)) + "?";
        sheet.lines = {what + " of track " + juce::String(track + 1) + (one ? " goes." : " go."),
                       one ? juce::String("Undo brings it back.") : undo_line};
        sheet.chip = juce::String(pattern_name(pattern));
        sheet.chip_colour = colour_of(s);
        sheet.name = "TRACK " + juce::String(track + 1);
        sheet.undo = true;
        verb = "CLEAR";
        break;
    }
    case Ask::ClearTrack: { // Pad Bank held + Erase + a pad
        unsigned which = unsigned(s.ui.ask_target) % track_count, filled = 0;
        const auto& target = s.project.tracks[which];
        for (const auto& sketch : s.sketches[which]) filled += sketch.count + sketch.moves > 0;
        juce::String what = !target.used() ? juce::String("Its ") + count_of(filled, "clip", "clips")
                          : juce::String(target.engine == EngineKind::Sampler ? "Its kit" : "Its sound") + (filled ? " and " + count_of(filled, "clip", "clips") : "");
        bool one = target.used() ? !filled : filled == 1;
        sheet.title = "Clear track " + juce::String(which + 1) + "?";
        sheet.lines = {what + (one ? " goes." : " go."), one ? juce::String("Undo brings it back.") : undo_line};
        sheet.chip = target.used() ? juce::String(engine_info(target.engine).name) : juce::String("EMPTY");
        sheet.chip_colour = track_colour(which);
        sheet.name = "TRACK " + juce::String(which + 1);
        sheet.undo = true;
        verb = "CLEAR";
        break;
    }
    case Ask::ResetSettings:
        sheet.icon = Icon::Undo;
        sheet.title = "Reset the settings?";
        sheet.lines = {"Settings go back to factory.", "Projects stay."};
        verb = "RESET"; verb_glyph = Icon::Check;
        break;
    case Ask::NewProject: {
        sheet.icon = Icon::Plus;
        sheet.title = "Start a new project?";
        juce::String name = s.project.name[0] ? juce::String::fromUTF8(s.project.name) : juce::String("This project");
        if (s.ui.ask_target == 1) sheet.lines = {name + " is saved first.", ""};
        else if (s.ui.ask_target == 2) sheet.lines = {"This project was never saved.", "Its changes are lost."};
        else if (s.ui.ask_target == 3) sheet.lines = {name + " stays as last saved.", "Its changes are lost."}; // Autosave Off
        else sheet.lines = {name + " has nothing unsaved.", ""};
        verb = "NEW"; verb_glyph = Icon::Check;
        if (s.ui.ask_target != 2 && s.ui.ask_target != 3) { accent = colour::text; sheet.accent = colour::text; } // nothing lost: no red
        if (!app_profile().stock_projects) middle = "KIT"; // B3: no tracks, the track types on track 1; B2: the MPC's factory kit on track 1
        break;
    }
    case Ask::TakeCardBack:
        sheet.icon = Icon::Card;
        sheet.title = "Eject anyway?";
        sheet.lines = {"The card is still mounted.", "Files being written may break."};
        verb = "EJECT"; verb_glyph = Icon::Check;
        break;
    case Ask::ClearLoop: {
        unsigned loop = unsigned(s.ui.ask_target) % 4;
        sheet.icon = Icon::Loop;
        sheet.title = "Clear loop " + juce::String(loop + 1) + "?";
        sheet.lines = {"Its audio and its layers go.", "Undo can't bring them back."};
        sheet.chip = "L" + juce::String(loop + 1);
        sheet.chip_colour = loop_colour(loop);
        verb = "CLEAR";
        break;
    }
    case Ask::LooperOff:
        sheet.icon = Icon::Power;
        sheet.title = "Turn the Looper off?";
        sheet.lines = {"Its four loops are cleared.", "Undo can't bring them back."};
        verb = "TURN OFF"; verb_glyph = Icon::Power;
        break;
    case Ask::InstallUpdate: // newer release on the card (shell/update.h)
        sheet.icon = Icon::Card;
        sheet.title = "Update to " + juce::String(s.ui.update.version) + "?";
        sheet.lines = {"The project is saved first,", "then Melodee restarts."};
        if (s.ui.ask_target == 1) { // its save was late (a plug-in busy): as with Autosave Off
            juce::String name = s.project.name[0] ? juce::String::fromUTF8(s.project.name) : juce::String("This project");
            sheet.lines = {name + " stays as last saved.", "Its changes are lost."};
        }
        sheet.chip = juce::String("INSTALLED ") + melodee_version();
        sheet.chip_colour = colour::sec;
        verb = "INSTALL"; verb_glyph = Icon::Check; cancel = "LATER";
        if (s.ui.ask_target != 1) { accent = colour::text; sheet.accent = colour::text; } // nothing lost (saved first): no red
        break;
    case Ask::DeleteFile: { // Erase in a browser (shell/delete_jobs.h): a file, a folder, a program, a plug-in
        const auto what = DeleteWhat(s.ui.ask_target);
        const bool plugin = what == DeleteWhat::Plugin || what == DeleteWhat::PluginFolder;
        sheet.icon = Icon::Trash;
        sheet.title = "Delete from the card?";
        sheet.lines = {what == DeleteWhat::Folder || what == DeleteWhat::PluginFolder ? "The folder and all in it go."
                       : what == DeleteWhat::Program ? "The program and its samples go."
                       : plugin ? "The plug-in goes." : "The file goes.",
                       "Undo can't bring it back."};
        sheet.chip = juce::String::fromUTF8(s.ui.ask_name.data()).toUpperCase();
        sheet.chip_colour = colour::sec;
        verb = "DELETE";
        break;
    }
    case Ask::RemoveModule: { // GET MORE's REMOVE (shell/module_jobs.cpp): a Schwung module, as the web page asks, or a plug-in
        sheet.icon = Icon::Trash;
        sheet.title = "Remove from the card?";
        const auto lines = module_remove_lines(RemoveAsks(s.ui.ask_target));
        sheet.lines = {juce::String(lines[0]), juce::String(lines[1])};
        sheet.chip = juce::String::fromUTF8(s.ui.ask_name.data()).toUpperCase();
        sheet.chip_colour = colour::sec;
        verb = "REMOVE";
        break;
    }
    case Ask::ReplacePlugin: { // a picked plug-in over one in use (shell/plugin_jobs.cpp)
        sheet.icon = Icon::Plug;
        sheet.title = "Replace " + juce::String::fromUTF8(s.ui.ask_name.data()) + "?";
        sheet.lines = {"Its sound and settings go.", undo_line};
        sheet.undo = true;
        const auto target = s.ui.plugin_target;
        sheet.chip = target == UiState::PluginTarget::Instrument ? "TRACK " + juce::String(track + 1) : target == UiState::PluginTarget::NoteFx ? juce::String("MIDI FX") : juce::String("EFFECT");
        sheet.chip_colour = colour_of(s);
        verb = "REPLACE"; verb_glyph = Icon::Swap;
        break;
    }
    case Ask::Rechop: { // issue 24 (3b): Chop renumbers slices that slice hits play (Context::chop_change)
        unsigned hits = unsigned(std::max(0, int(s.ui.ask_target)));
        sheet.icon = Icon::Scissors;
        const juce::String name = s.ui.chop_sample < sample_slots ? juce::String::fromUTF8(s.project.samples[s.ui.chop_sample].name) : juce::String();
        sheet.title = "Rechop " + name + "?";
        sheet.lines = {count_of(hits, "slice hit changes", "slice hits change") + " sound.", hits == 1 ? juce::String("Undo brings it back.") : undo_line};
        sheet.chip = "TRACK " + juce::String(track + 1);
        sheet.chip_colour = colour_of(s);
        sheet.undo = true;
        verb = "RECHOP"; verb_glyph = Icon::Scissors;
        break;
    }
    case Ask::MissingSamples: { // stock_projects: a Load's samples not found, as the stock app asks (ProjectStore::settle_missing)
        const unsigned count = unsigned(std::max(0, int(s.ui.ask_target)));
        sheet.icon = Icon::Card;
        sheet.title = count == 1 ? juce::String("Sample not found") : juce::String(count) + " samples not found.";
        sheet.lines = {juce::String::fromUTF8(s.ui.ask_name.data()), count == 1 ? juce::String() : juce::String("Resolving the issue will remove them from your project.")};
        verb = "RESOLVE"; verb_glyph = Icon::Check; cancel = "ABORT";
        break;
    }
    case Ask::OverwriteMixdown: // app_profile stock_song: Export > Mixdown onto a file of that name, as the stock app asks
        sheet.icon = Icon::Card;
        sheet.title = "Sample Already Exists";
        sheet.lines = {"Would you like to overwrite it?"};
        verb = "YES"; verb_glyph = Icon::Check; cancel = "NO";
        break;
    case Ask::LoadProject: // app_profile stock_projects: a project picked on an app's own Load list, as the stock app asks
        sheet.icon = Icon::Folder;
        sheet.title = "Load project";
        sheet.lines = {"This will replace everything in memory.", "Do you want to continue?"};
        verb = "YES"; verb_glyph = Icon::Check; cancel = "NO";
        break;
    case Ask::DeleteProject: // the Project list's DELETE, or Erase on its row (pages/project_page.cpp)
        sheet.icon = Icon::Trash;
        sheet.title = "Delete " + juce::String::fromUTF8(s.ui.ask_name.data()) + "?";
        sheet.lines = {s.ui.ask_target == 1 ? "It is open. Its takes go too." : "Its samples and takes go too.", "Undo can't bring it back."};
        sheet.chip = juce::String::fromUTF8(s.ui.ask_name.data()).toUpperCase();
        sheet.chip_colour = colour::sec;
        verb = "DELETE";
        break;
    case Ask::RevertProject: // the Project list's REVERT (TO SAVED) on the open project
        sheet.icon = Icon::Undo;
        sheet.title = "Revert " + juce::String::fromUTF8(s.ui.ask_name.data()) + "?";
        sheet.lines = {"Changes since the last save go.", "Undo can't bring them back."};
        sheet.chip = juce::String::fromUTF8(s.ui.ask_name.data()).toUpperCase();
        sheet.chip_colour = colour::sec;
        verb = "REVERT"; verb_glyph = Icon::Undo;
        break;
    case Ask::LoadLoses: { // the Project list's LOAD while the open project's changes would be left behind
        sheet.icon = Icon::Folder;
        sheet.title = "Load " + juce::String::fromUTF8(s.ui.ask_name.data()) + "?";
        juce::String open = s.project.name[0] ? juce::String::fromUTF8(s.project.name) : juce::String("This project");
        if (s.ui.ask_target == 2) sheet.lines = {"This project was never saved.", "Its changes are lost."};
        else sheet.lines = {open + " stays as last saved.", "Its changes are lost."}; // Autosave Off
        sheet.chip = juce::String::fromUTF8(s.ui.ask_name.data()).toUpperCase();
        sheet.chip_colour = colour::sec;
        verb = "LOAD"; verb_glyph = Icon::Folder;
        break;
    }
    case Ask::ReplaceProject: // issue 183: SAVE AS under a name a project has
        sheet.icon = Icon::Save;
        sheet.title = (s.ui.ask_target ? "Save over " : "Replace ") + juce::String::fromUTF8(s.ui.ask_name.data()) + "?";
        if (s.ui.ask_target) { // its own file: nothing lost, no red
            sheet.lines = {"It is the open project.", ""};
            verb = "SAVE"; accent = colour::text; sheet.accent = colour::text;
        } else {
            sheet.lines = {"The project with that name goes.", "Undo can't bring it back."};
            verb = "REPLACE";
        }
        verb_glyph = Icon::Save;
        sheet.chip = juce::String::fromUTF8(s.ui.ask_name.data()).toUpperCase();
        sheet.chip_colour = colour::sec;
        middle = "KEEP BOTH";
        break;
    case Ask::Flatten: { // app_profile stock_sample_mode: the stock app's Resample Pad, its tail on the wheel
        char label[4];
        pad_label(t.last_pad, label);
        sheet.icon = Icon::Layers;
        sheet.title = "Flatten Pad " + juce::String(label);
        sheet.lines = {"Tail: " + juce::String(s.ui.ask_target) + "s"};
        verb = "DO IT"; verb_glyph = Icon::Check; accent = colour_of(s);
        break;
    }
    case Ask::Unfreeze: { // freeze plan F2c: an edit of a frozen track
        unsigned which = unsigned(s.ui.ask_target) % track_count;
        const bool deep = s.freeze[which].state == FreezeState::Deep; // freeze plan F2d: thawed first
        sheet.icon = deep ? Icon::DeepSnow : Icon::Snow;
        sheet.accent = colour::ice;
        sheet.title = "Unfreeze track " + juce::String(which + 1) + "?";
        if (deep) sheet.lines = {"Its plug-ins load again,", "then it plays live."};
        else sheet.lines = {"Its sound plays live again.", "Prints stay until what made them changes."};
        unsigned kept = s.prints_kept[which];
        sheet.chip = count_of(kept, "PRINT", "PRINTS");
        sheet.chip_colour = colour::ice;
        sheet.name = "TRACK " + juce::String(which + 1);
        verb = "UNFREEZE"; verb_glyph = Icon::Snow; accent = colour::ice;
        break;
    }
    default: return false;
    }
    return true;
}

void draw_ask_sheet(Paint& p, const Snapshot& s) {
    AskWords words;
    if (!ask_words(s, words)) return;
    const auto& sheet = words.sheet;
    const auto& verb = words.verb;
    const auto& cancel = words.cancel;
    const auto& middle = words.middle;
    const auto verb_glyph = words.verb_glyph;
    const auto accent = words.accent;
    p.fill(0, zone::soft_y, zone::width, zone::soft_h, colour::bg);
    { // the key the wheel is on, on a raised chip (Push presses it)
        float column = zone::width / 3.0f, x = (s.ui.ask_pick == 2 ? 2 : 0) * column;
        p.fill(x + 8, zone::soft_y + 2, column - 16, zone::soft_h - 4, colour::raised, 4);
    }
    SoftKeys keys {{cancel, middle, verb}, -1, colour::text, {KeyIcon::Back, KeyIcon::None, KeyIcon::None}};
    keys.bright = s.ui.ask_pick == 2 ? 4 : 1; // the wheel's key
    keys.glyphs[2] = verb_glyph;
    keys.tints[2] = accent;
    soft_keys(p, keys);
    p.dim_zone(zone::picture_y, zone::picture_h, 0.7f);
    p.dim_zone(zone::knobs_y, zone::knobs_h);
    confirm_sheet(p, sheet);
}

} // namespace melodee
