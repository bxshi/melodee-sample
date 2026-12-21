// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/shell/project_find.h"
#include "melodee/shell/t9.h"
#include "melodee/shell/motion_sweep.h"
#include "melodee/shell/project_samples.h"
#include "melodee/engine/command.h"
#include "melodee/model/sound_file.h"
#include "melodee/engine/effect_info.h"
#include "melodee/engine/engine_info.h"
#include "melodee/model/pad_params.h"
#include "melodee/model/project.h"
#include "melodee/model/project_file.h"
#include "melodee/model/generators.h"
#include "melodee/model/jam_log.h"
#include "melodee/plugin/plugin_screen.h"
#include "melodee/shell/auto_sample.h"
#include "melodee/shell/bindings.h"
#include "melodee/shell/capture_ring.h"
#include "melodee/shell/chain_notes.h"
#include "melodee/shell/history.h"
#include "melodee/shell/live_play.h"
#include "melodee/shell/note_job.h"
#include "melodee/shell/note_picture.h"
#include "melodee/shell/note_preview.h"
#include "melodee/shell/notice.h"
#include "melodee/shell/page_stack.h"
#include "melodee/shell/progression_tree.h"
#include "melodee/shell/save_end.h"
#include "melodee/shell/song_range.h"
#include "melodee/shell/undo_scope.h"
#include "melodee/shell/ui_state.h"
#include "melodee/shell/usage_log.h"
#include "melodee/shell/usb_host.h"
#include <array>
#include <atomic>
#include <bitset>
#include <vector>
#include <memory>
#include <optional>
#include <cstdint>
#include <functional>
#include <string>

// What a page's controls may do, on the MIDI thread: change the project and
// the UI state, and send the matching Commands to the audio thread. Each
// method keeps the model and the audio mirror in step.
namespace schwung {
class Manager;
struct ManagerState;
struct ModuleState;
} // namespace schwung
namespace store { class Store; }

namespace melodee {

class EngineHost;
class PluginRack;
class PrintEngine;
class AudioTracks;
struct AudioTakeDone;
struct PluginFile;
class SampleLibrary;
struct FrameView;
class ProjectStore;
struct StockEmptyPads;
class InputRoute;
struct CardLink;
class UpdateLink;
struct LoadedSample;

// A way out of the open project waiting for its save (task 8F, shell/ask.h leave_saved()): the question it asks where
// leaving would lose the changes (its kind; None: nothing held), whether it asks it first, what it opens and the Set
// Overview's way, or the lesson it starts.
struct HeldLeave {
    // A question's yes (the changes' fate said already); asked first where the changes would go (LOAD, the Set
    // Overview's ways out); asked first whatever is so (NEW, whose question also says what happens to them).
    enum class Asks : uint8_t { No, IfLost, Always };
    UiState::Ask kind = UiState::Ask::None;
    Asks asks = Asks::No;
    bool kit = false;                  // NEW with KIT
    uint8_t lesson = 0;                // a lesson's number + 1 (shell/lesson_jobs.h)
    uint8_t again = 0;                 // saved again for a change made while its save was on its way
    std::string path, name;            // LOAD's project (Context::load_asked, UiState::ask_name)
    int8_t way = -1, track = -1;       // the Set Overview's (UiState::overview_way, overview_way_track)
    int16_t pad = -1;                  // and its pad (UiState::overview_way_pad)
    bool held() const { return kind != UiState::Ask::None || lesson; }
};

class Context {
public:
    Context(Project& project, PatternBank& patterns, UiState& ui, EngineHost& host)
        : project(project), patterns(patterns), ui(ui), host(host) { edits.gate = &Context::edit_gate; edits.gate_owner = this; edits.clock = &now; }
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;
    Project& project;
    PatternBank& patterns;
    UiState& ui;
    // Seq Record into the song (song_tick()).
    uint16_t recording_tracks = 0;                    // tracks whose launch is being written
    std::array<uint16_t, track_count> recording_from {}; // where each one's clip begins
    unsigned seen_song_bar = ~0u;
    int recording_punch = -1;                          // the punch being written, -1 none
    SongPunch punch_take {};
    void record_launch(unsigned track, unsigned pattern, LaunchAt at);
    void place_launch(unsigned track, unsigned pattern, unsigned bar);
    // A launch waiting for the bar it takes over on (Launch: Pattern end), its clip written then; 0 none.
    std::array<uint16_t, track_count> record_wait_bar {};
    std::array<uint8_t, track_count> record_wait_pattern {};
    void finish_launches(uint16_t tracks = 0xffff);
    void begin_punch(unsigned kind, uint8_t target, uint8_t depth);
    void end_punch();
    unsigned song_sixteenth() const;                   // where the song is, in sixteenths
    // While Seq Record is on: the edit the take becomes in the history when it goes off.
    std::unique_ptr<Edit> take_edit;
    // Notes the take wrote that are still held: their length is what was played.
    struct Held { int32_t key = -1; uint8_t track = 0, pattern = 0; uint32_t tick = 0, since = 0; };
    std::array<Held, 16> held_notes {};
    int take_track = -1, take_pattern = -1;
    bool in_take(unsigned t, unsigned p) const { return take_edit && take_track == int(t) && take_pattern == int(p); } // Seq Record on this pattern
    // Free length (shell/free_length.h): the take growing its pattern a bar at a time (track -1: none); whether the
    // audio thread counts it from its own bar yet, where it was last seen, whether it reached 128 bars, and whether it
    // is an audio track's take (D13-B: it grows once the take has begun at the pattern's top).
    struct FreeTake { int track = -1, pattern = -1; bool rebased = false, full = false, audio = false; uint32_t seen = 0; };
    FreeTake free_take;
    void start_free(unsigned t, unsigned p, bool song, bool audio = false); // a take on an empty Free pattern begins
    void end_free();                                    // and ends: the pattern's length, as played
    void free_tick();                                   // often: it grows; K1's card
    void set_free();                                    // K1 below 1 bar: Free again
    void stop_growing(unsigned t, unsigned p);          // a length set by hand ends the growing
    bool played_song = false; // the last Play was the song's
    EngineHost& host;
    uint32_t now = 0; // ms, set for each control
    // CLOCK_MONOTONIC ns the control or MIDI message being handled came in (its receive stamp; 0: none, a timer's
    // or a remote press): its notes play a block after that frame (EngineHost::send_at) and Seq Record places
    // them where they were heard.
    uint64_t hit_ns = 0;

    Track& track() { return project.tracks[ui.track % track_count]; }
    Pattern& pattern() { return patterns.at[ui.track % track_count][track().pattern % pattern_count]; }

    void send(const Command& command);
    // Pages
    void open(PageId page);
    void back();
    void select_track(unsigned track);
    // Stage (pages/stage_page.cpp): PRESET's sound turned to `at` (its place in sound_list()), loading once the
    // turning has stopped stage_preset_ms; stage_tick() loads it then. Push on an empty track: it becomes what
    // the page in view says (SYNTH, KIT, MIDI).
    void preset_turn(int at);
    void plugin_preset_turn(int delta); // Stage PRESETS on a PLUGIN track: the next preset, loaded as preset_turn's
    void stage_tick(uint32_t at); // often (ms); UINT32_MAX loads a waiting sound now
    void stage_new();
    // Sound
    void play_pad(unsigned pad, uint8_t velocity, bool down); // the selected track, through its layout
    void note(unsigned track, int key, int velocity);         // velocity 0: off
    void set_param(unsigned track, int id, int value);
    void load_sound(unsigned track, EngineKind kind, unsigned sound);
    void audition(int sound);                                 // -1: back to the loaded sound
    void apply(const Binding& binding, int value);            // a pot's new value
    bool show_drawn(Binding& binding);                        // drawing on Motion, a point under the cursor: its value in
                                                              // `binding`, and true (a turn sets that point, apply())
    void set_route(unsigned route, const ModRoute& value);   // the selected track's mod matrix
    void pressure(unsigned pad, uint8_t value);             // poly aftertouch from a held pad
    // Punch: a pad of the Punch page (hold to punch), Push with it held to
    // lock it on (Push again unlocks).
    // Pad FX (parity phase 7b, shell/pad_fx.cpp): four at once, B1 latch, pressure as depth.
    void punch_pad(unsigned pad, bool down, uint8_t velocity = 0); // velocity: stock_pad_fx()'s depth (0: full)
    void latch_punch();                                     // B1 (or Push): the punch last pressed latched, or let go
    void punch_release(bool latched_too = false);           // let go of every punch a pad holds (and the latched ones)
    bool punch_pressure(unsigned pad, uint8_t value);       // a held punch's depth from its pad's pressure
    void set_punch_target(unsigned target);                 // 0 the master, 1 the selected track (everything lets go)
    void step_punch_bank(int way);                          // Melodee 1, Melodee 2, MPC
    void toggle_punch_quantize();                           // Shift + B3: punches on the snap grid while playing, or at once
    void set_pad_fx_param(unsigned mpc, unsigned param, int value); // an MPC Pad FX's K1-K3
    void send_stock_pad_fx(unsigned mpc, unsigned n); // the stock app's value to the engine (stock_pad_fx())
    void sync_live();                                       // the newest four engaged punches into the live slots
    // pad-fx C (round 2): the punches heard as spans (ui.spans), each from where it starts (its grid line, quantized) to where it
    // let go, its depth the deepest its pad's pressure gave; B3 KEEP lays the last pass's into the selected
    // track's pattern, where they fell (one undo), and Erase + KEEP takes the kept ones out.
    void open_span(int kind, uint8_t depth);
    void close_span(int kind);
    void keep_punches();
    void erase_punches();
    void erase_kept_punch(unsigned pad); // Erase + pad: that pad's punch out of the pattern wherever it is kept (one undo)
    uint8_t punch_target_now() const;
    void record_flex(unsigned pad);                         // Seq Record: Flex Beat's pad on Motion
    void flex_pad(unsigned pad);                            // Flex Beat: pad 1 Empty, 2-16 its effects
    void set_flex(unsigned what, int value);                // as Command::FlexBeat's index: 1 mode, 2 mix, 3 quantize
    void change_setting(unsigned row, int way);             // one step along a Settings row, kept on the card
    void apply_usb_port();                                  // the USB HOST row changed: ask the service thread to switch (shell/usb_host.h)
    void set_look(unsigned row, unsigned value);            // Settings' Palette or Font row to one value, kept on the card
    void set_setting(unsigned row, unsigned value);         // K1 on a Settings row: its value as a list (a row that reopens the audio
                                                            // device or the camera waits for the knob to rest, record_tick)
    void toggle_favourite();                                // the sound under the Sounds cursor, else the loaded one
    // The Name sheet: what is named, its first text and how long it may be.
    void open_name(NameTarget target, const std::string& initial, unsigned limit, bool capitals);
    void finish_name();                                     // Done: the name goes where it was asked for
    void cancel_name();                                     // CANCEL: a plug-in's page that asked is told so
    void name_project(bool as_new);                         // Save (no file yet) or Save as new: a name first
    void rename_project(const std::string& path, const std::string& name); // Rename on the file sheet
    void file_moved(const std::string& path); // its file is there now (ProjectStore::take_moves)
    void name_marker(unsigned bar);                         // Shift + Push on a marker
    void save_sound();                                      // Shift + Sample Select away from Sounds, synth tracks
    void save_sample();                                     // Shift + Sample Select on a kit: Save Sample, a name asked for, then flatten_pad(name)
    // Shift + Sample Select on Samples: the SAVE BANK sheet (which of the kit's filled banks go in one bank file), or
    // with one bank filled its Name sheet at once. save_bank_pick(): a bank's card, picked or not; save_bank_name():
    // SAVE (the banks picked) or WHOLE KIT (every filled bank), then the Name sheet.
    void save_bank();
    void save_bank_pick(unsigned bank);
    void save_bank_name(bool whole);
    void save_kit();                                        // a browser's options: the Name sheet for Save Kit (the whole kit as a project in Kits)
    NameTyper typer;                                        // what the sheet's keys type (shell/t9.h)
    std::string name_words_read;                            // Settings::name_words as the typer has them
    void name_words();                                      // its words: the names in use and the ones kept in Settings (shell/name_words.cpp)
    void keep_name_words(const std::string& name);          // a name typed and kept: its words first from now on
    std::string name_path;                                  // Rename: the file being renamed
    std::string name_project_text;                          // SAVE AS into a new folder: the project's name, while the folder's is typed
    SaveFolders save_folders;                               // what its K3 picks from (ui.name.folder)
    // Issue 183: a project's typed name, in a folder of the projects' (issue 168; `in_folder`) or the one in view. One a
    // project has already asks (UiState::Ask::ReplaceProject): CANCEL goes back to the Name sheet (`sheet`), KEEP BOTH
    // puts a number after the name, REPLACE saves over that project.
    struct NamedSave {
        std::string folder, name;
        bool in_folder = false;
        NameTarget sheet = NameTarget::None;
    };
    NamedSave save_asked; // while it asks
    enum class NameTaken : uint8_t { Ask, KeepBoth, Replace };
    void save_named(const NamedSave& to, NameTaken taken = NameTaken::Ask);
    // FIND in the project list (shell/project_find.cpp).
    void open_find();
    void find_tick();          // the text changed, or the card's projects are read: what is found
    void find_move(int by);    // the wheel, Minus and Plus
    bool find_go();            // the one in hand: its folder listed, its sheet open; false with none
    std::vector<ProjectFound> find_all;
    std::vector<uint32_t> find_hits;
    std::vector<FindRow> find_rows; // in view, from ui.find.first
    std::string find_text;
    unsigned name_bar = 0;                                  // Marker: its bar
    // Sounds of one's own on the card, copied in by the shell; the k-th of an engine's.
    std::vector<UserSound> user_sounds;
    const UserSound* user_sound(EngineKind engine, unsigned k) const;
    unsigned user_sound_count(EngineKind engine) const;
    // Seq Record while the song plays: pattern launches become clips from the
    // next bar, growing a bar at a time; punches land on the song's punch lane.
    void song_tick();                                       // MIDI thread, often: follows the song's bar
    // Jam capture (model/jam_log.h, shell/jam_jobs.cpp): each run outside Song, a bar at a time, kept as a jam when
    // it stops; JAMS (Song's Shift + B1) lists them: B2 plays the picked one's FROM-TO, B3 (or Push) lays it after
    // the song's end, ERASE deletes it (one undo). The jams are saved with the project (a JAMS section).
    JamLog jam;              // the run being logged
    JamList jams;            // the runs kept
    std::shared_ptr<const JamList> jam_view; // the screen's copy, new on each change
    JamBar jam_now;          // the bar playing, logged when the next begins or the transport stops
    bool jam_running = false;
    uint32_t jam_bar_seen = 0;
    int jam_scene = -1;      // a sequence launched: the bar it takes over on gets its marker
    uint32_t jam_scene_bar = 0; // that bar (Launch: Pattern end, maybe bars on)
    bool jam_auditioning = false; // B2 on JAMS: the engine plays the jam as its song until it stops
    bool jam_audition_heard = false; // and the engine has started it
    void jam_tick();
    void open_jams(bool open);
    void pick_jam(int delta);     // the wheel and -/+ on JAMS: older (+) or newer (-)
    void take_jam();
    void erase_jam();
    void audition_jam();          // B2 on JAMS: the picked jam's FROM-TO played as a song; again, it stops
    void end_audition();          // the engine's song back to the project's
    void publish_jams();          // the screen's copy and the counts, after any change to `jams`
    void send_song(const Song& song); // a song to the audio thread (sync_song sends the project's)
    // Shift's second jobs.
    void double_length();     // Shift + Pad 3 (Double Seq): the pattern twice as long, played twice
    void half_length();       // Shift + Pad 2 (Half Seq): the first half only
    // Shift + Pad 6 / 7: every note twice as far apart (what falls past the end goes), or half as far. `resize` (the
    // Move's Shift + Loop held + Left / Right): the length goes with them, twice as long (none lost; not past the
    // longest a pattern may be) or half.
    void half_speed(bool resize = false);
    void double_speed(bool resize = false);
    void time_correct();      // Time Correct's B3: the chosen notes onto Q, swung and shifted; one undo
    void toggle_reverse();    // Shift + Loop: the last pad's reverse (on Chop, the slice in hand's)
    // Sample Mode jobs on the last pad hit (parity phase 4, shell/sample_mode.cpp).
    void toggle_loop();       // Loop
    void toggle_note_on();    // Shift + Chop: Note On (Gate) or One shot
    void toggle_loop_lock();  // Shift + B1 on Trim: the loop point back on the start, or free
    void tune_pad();          // Shift + B1 on Tune: the pad's Fine so the note a hit plays is in tune (shell/pad_tuner.h)
    void normalize();         // Shift + B2 on Trim: the region's loudest point to 0 dB, one undo
    void keep_chop();         // Chop's slices as its sample's chop, written into the WAV when changed: before its region changes or a save
    void write_chops();       // every chop changed since, into its sample's WAV file (shell/mpc_wav_slices.h), off this thread
    std::vector<std::pair<unsigned, SampleChop>> chops_due; // the slots and chops write_chops() last sent (issue 90: into the project's copies too)
    std::string chop_file(const std::string& path) const; // the file a sample's chop goes into ("": none yet, or one Melodee only reads)
    unsigned free_unused_samples(); // roadmap P3, as the project is saved: slots nothing uses any more freed; how many
    bool restore_chop();      // the sample's chop (its WAV's slices, or changed here), whatever the pad's region; false: none
    // Chop's B1 CANCEL (D14-A): the chop as Chop opened with it (chop_visit, taken as open() brings Chop up) put back,
    // and its sample's chop as the WAV held it then: written back when this visit wrote it (a save on Chop). A chop
    // Chop made on opening (`fresh`, the file had none) is then left out of the next save (chop_dropped). The undo
    // step is the press's (the Chop scope). True when the slices changed.
    struct ChopVisit { bool open = false, fresh = false; ChopState ui {}; SampleChop kept {}; };
    ChopVisit chop_visit;
    uint16_t chop_dropped = no_sample; // keep_chop writes no chop of Chop's for this sample (CANCEL on a fresh chop)
    bool chop_cancel();
    void layer_load();        // Shift + B1 on Layers (roadmap P3): Samples, its Push onto the layer in hand
    void layer_clear();       // Shift + B2 on Layers: the layer in hand (2-4) taken off the pad
    void load_layer(const std::string& path, const std::string& name, uint32_t start = 0, uint32_t end = 0); // Push on Samples opened by layer_load()
    void toggle_warp_mode();  // Shift + Pad 15: Warp by Time stretch or Pitch (the kit's Follow how)
    void set_recording(bool on); // a take begins; when it ends it goes into the history
    void start_armed();          // Play: an armed Seq Record's take begins; on a frozen track "Unfreeze track N?" instead
    void seq_record();           // Seq Record: stopped, arm (Play starts the take); playing, record at once; recording, stop recording
    void sync_punches();
    // Mix
    void set_mute(unsigned track, bool on);
    // Issue 179: a track muted as heard now: where its Motion's mute lane put it, else (and while a press waits for its
    // step of Q) as set. A press on MUTE turns this.
    bool track_muted(unsigned track) const;
    void record_mute(unsigned track, bool on, uint32_t snap);
    void set_solo(unsigned track, bool on);
    // Issue 40: with Mute quantize on (Settings > SEQ) and the transport running, a mute or solo of the track waits for
    // the next step of its pattern's Q: that step in ticks as the track plays it; 0 at once.
    uint32_t mute_grid(unsigned track) const;
    // The mixer's channels by strip number (shell/mixer_channels.h): a track's, a submix's or (mute only) a bus's.
    void set_channel_mute(unsigned strip, bool on);
    void set_channel_solo(unsigned strip, bool on);
    // The mixer's channel in hand's effect chain page (Shift + Knob FX there; Push on its FX block's plus with
    // `picker`: the picker open on the chain's free slot). The input's: Input Config, it has no chain.
    void open_mixer_chain(bool picker);
    void open_input_chain(bool from_record); // the input's effects, B1 back to Record or to the mixer
    // Push on Stage's FX ((b) step 6): the effect in hand on its FX page (a kit's last pad's on PadFx); on the plus
    // (`picker`) the picker on that chain, which comes back to Stage.
    void open_stage_chain(bool picker);
    void door_picker(unsigned chain, UiState::PickerDoor door); // the picker on chain's plus, opened through `door`
    // The effect picker closed (an effect added, a plug-in picked or backed out of): back through the door it came
    // from (the mixer, Stage); a chain page's own stays.
    void picker_done();
    // Steps
    void set_step(unsigned track, unsigned step, const Step& value);
    // The pattern's notes changed in the model: the audio thread gets a copy to play.
    void sync_pattern(unsigned track, unsigned pattern);
    void free_retired();           // pattern copies the audio thread is done with
    // Motion: a pot move while recording and playing (`lane` as in
    // bindings.h: a parameter, or a kit pad's value on one pad); Erase + pot
    // on Motion (one undo).
    void write_moved(unsigned track, unsigned pattern, uint32_t at, int lane, int value, uint32_t snap);
    void record_motion(int lane, int value, uint32_t snap = 0); // snap: on the next multiple of that many ticks (issue 40)
    void record_pressure(unsigned t, int key, int value);  // a held key's pressure on track `t`, as its PRESSURE lane
    void record_pad_motion(PadParam which, int value);
    void clear_lane(int lane);
    // Roadmap P1: Motion is each pattern's own. A pot turned with a step (Steps) or a note (Roll, a pad held on it)
    // held writes a lock there: `lane` holds `value` from `tick` for `hold` ticks. Recorded moves reach the audio
    // thread at most every motion_sync_ms (a pattern copy each), flush_motion() sending the last when it is due.
    void write_lock(int lane, uint32_t tick, uint32_t hold, int value);
    // Erase + pot on a lock card (Binding::Kind::Lock): that lane's lock on the held step or note (or the caret's step
    // on LOCK) out, its notes kept, in the same undo step as a turn. False when it held none ("No lock on ..." when
    // `say_none`).
    bool clear_lock(const Binding& b, bool say_none);
    void sync_motion(unsigned track, unsigned pattern);
    void flush_motion();
    void take_arp_notes(); // Seq Record: the arp's (Note Repeat's) notes as they played, into their patterns
    // A feel value (roadmap P1, Binding::Kind FeelStrength .. GrooveAmount) of the selected track's pattern playing,
    // heard at once: the audio thread gets its notes as they now play (shell/feel_jobs.cpp).
    void set_feel(Binding::Kind kind, int value);
    // Generators (roadmap P1, shell/generator_jobs.cpp): Steps' EUCLID row on the last pad's lane, and its VARY sheet's
    // variations of the pattern into the next empty one.
    void set_euclid(Binding::Kind kind, int value);
    // A track's playback speed (roadmap P1, model/pattern.h speeds): its patterns sent again, scaled (shell/feel_jobs.cpp).
    void set_speed(unsigned track, int speed);
    void set_direction(unsigned track, unsigned direction); // Elektron's per track direction (model/step_order.h)
    void cycle_direction();                                 // Shift + Loop on Patterns: FWD, REV, RND in turn
    void vary(Variation v);
    static constexpr uint32_t motion_sync_ms = 40;
    int motion_waiting = -1;  // track << 8 | pattern whose recorded motion the audio thread has not had yet
    uint32_t motion_synced = 0;
    // Undo and redo (Shift + Minus / Plus): pad deletes and copies, takes,
    // and pattern edits made through edit_pattern() go into the one history.
    History edits;
    Edit begin_edit(const char* what, unsigned t, int p, bool song); // what may change, as it is now
    bool commit_edit(Edit&& edit);                                    // as it is after; kept if anything changed. False: refused (edit_gate())
    void apply_edit(const Edit& edit, bool after);
    void swap_plugin(Edit& edit, bool after); // a plug-in replaced, undone or done again (shell/plugin_jobs.cpp)
    // Plug-ins the newest edit let go of, their states kept in it before sync() lets them go (shell/plugin_jobs.cpp);
    // undone, each opens again with its state, and done again, its state is taken once more.
    void keep_let_go();
    void restore_let_go(Edit& edit, bool after);
    unsigned let_go_pushes = 0; // History::pushes when keep_let_go() last looked
    void restore_song(const Song& value);
    void restore_motion(const TrackMotion& value); // a track's patterns' motion as it was (an effect moved or removed)
    TrackMotion track_motion(unsigned track) const;
    void undo();
    void redo();
    // Parity phase 10 (shell/undo_scope.cpp): a pot's turns are one step per control, closed by another control, any
    // press, or gesture_quiet_ms still; a press on a page is one step of what the page edits (PageEdit).
    struct Gesture { std::unique_ptr<Edit> edit; UndoScope scope; uint32_t key = 0, last = 0; };
    Gesture gesture;
    void touch_gesture(const Binding& binding);  // before a pot changes a value
    void touch_scope(const UndoScope& scope, uint32_t key); // the same for a control with no card (the fader's nudge)
    void close_gesture();                         // the open gesture kept, if it changed anything
    // Roll R0: a pad held on Roll, Steps or Step Edit is one step of the pattern from press to release; the
    // wheel, pots, fader and buttons used meanwhile on the same pattern are part of it. Undo while it is
    // held keeps it first, so the note just written is what goes.
    struct Hold { std::unique_ptr<Edit> edit; UndoScope scope; unsigned pad = 0, pushes = 0; };
    Hold hold;
    void open_hold(unsigned pad);                 // before a pad's press
    void close_hold(unsigned pad);                // after its release: kept, if it changed anything
    bool held(const UndoScope& scope) const { return hold.edit && hold.scope == scope; }
    std::unique_ptr<Edit> scope_edit(const UndoScope& scope, const std::string& what); // what may change, as it is now
    bool finish_scope(Edit& edit);                // as it is after; false when nothing changed
    void restore_mix(const MixState& value);
    void restore_effects(const MixEffects& value); // the buses and submixes a kit brought, or as they were
    void restore_sound(unsigned track, const SoundState& value);
    void restore_master(const MasterState& value);
    void restore_chain(unsigned chain, const Chain& value);
    void restore_note_fx(unsigned track, const NoteFxChain& value);
    void restore_chop(const ChopState& value);
    // A notice over the header for a moment (shell/notice.h, N9-A): a glyph and one to three words, a name in
    // notice_name() counted as one. `stock`: the stock app's words, put up in their place under the stock profile
    // (stock_notices(): the app's pages show them as the stock app's pop-ups).
    void notice(ui::Icon glyph, const std::string& words);
    void notice(ui::Icon glyph, const std::string& words, const std::string& stock);
    // What an erase or change took, for 3 s with the undo keys beside it (D1-A; draw_notice).
    void undo_notice(ui::Icon glyph, const std::string& words, UiState::NoticeUndo kind = UiState::NoticeUndo::Erased);
    // The header's job pill (shell/job_pill.cpp), each tick after the jobs' own ticks: the job that runs, from the
    // state that is set while it runs, so it is on from its start to its end, whichever way it ends.
    void job_tick();
    void delete_pad(unsigned kit);                           // Erase + pad on a kit, stopped: the pad empty
    void close_pad_gap(unsigned kit);                        // Erase + an empty pad, stopped: the pads after it down one, through its bank and the next
    void erase_pad_notes(unsigned kit);                      // recording, stopped: its notes out of the pattern, one edit
    // Erase + pad on a kit while playing, as on the MPC: the pad's notes go as the playhead passes them, only while
    // both are held (shell/erase_copy.cpp). Every pad held at once, and the whole hold, is one undo (or part of a take).
    // motion: Motion's lane in hand while Erase is held and the pattern plays (-1 none), its points going as the
    // playhead passes them, as held pads' notes do.
    struct LiveErase { std::unique_ptr<Edit> edit; std::array<int16_t, 16> keys {}; uint16_t pads = 0; uint8_t track = 0, pattern = 0; int from = -1; bool found = false; int motion = -1; };
    LiveErase live_erase;
    MotionSweep motion_sweep; // Seq Record: the move being recorded (record_motion)
    void live_erase_press(unsigned pad, unsigned kit);
    bool live_motion_erase_press(); // Erase down on Motion: false when nothing plays or the pattern holds no motion
    void live_motion_erase_cancel(); // Erase + K on Motion: the lane in hand's points the pass took come back
    void live_erase_release(unsigned pad);
    void live_erase_tick(); // each frame: the notes passed since the last one
    void live_erase_end();
    // Flex Beat on Motion: a pad picked in Loop with Seq Record on, until the pattern comes round (flex_take_tick()).
    // `start`: that pass's point on the start is written.
    struct FlexTake { bool on = false, start = false; uint8_t track = 0, pattern = 0; };
    FlexTake flex_take;
    void flex_take_tick(); // each frame: an effect still looping near the pattern's end gets a point on its start
    void copy_pad(unsigned from_track, unsigned from, unsigned to); // Shift + Erase, pad, pad: sound and effects, onto the selected track
    void restore_pattern(unsigned track, unsigned pattern, const Pattern& value);
    void restore_pad(unsigned track, unsigned kit, const PadState& value);
    void send_trims(unsigned track, unsigned kit); // round 3 "instrument C": the pad's zone trims, afresh
    // Runs `change` on a pattern of a track (and its motion) and keeps it as one edit, if it changed anything.
    // During a take on that same pattern it is part of the take instead: one undo for both. False: refused (edit_gate()).
    template <class Change> bool edit_pattern(unsigned t, unsigned p, const char* what, Change&& change) {
        if (in_take(t, p)) { change(); return true; }
        Edit edit = begin_edit(what, t, int(p), false);
        change();
        return commit_edit(std::move(edit));
    }
    // Patterns (their cards: length, Q, swing; Shift: any bars, time signature, click)
    void launch(unsigned track, unsigned pattern, LaunchAt at); // starts on its bar while playing (a chain ends: one tapped)
    // Launch (Settings, shell/launch_at.cpp): while playing, a pattern or sequence launched by hand takes over as the
    // one playing ends (Pattern end, the stock app's) or on the next bar. hand_launch(): which, for one track's
    // pattern or a sequence. launch_tick(): the tick a launch sent now takes over on, as the audio thread works it out
    // (EngineHost::launch_tick()) from where the tracks are (stopped, now); song_launch_bar(): the bar Seq Record
    // writes it on while the song plays. A notice of a launch that waits has the clock (N9-A).
    LaunchAt hand_launch(bool sequence) const;
    uint32_t launch_tick(LaunchAt at, unsigned track) const;
    // The tick each track's last launch sent while playing (not on Song) takes over on; Seq Record places a hit made
    // before it in the launched pattern, before its top (launch_waits(), shell/launch_place.h).
    std::array<uint32_t, track_count> launch_from {};
    // The selected track's launch still waits at tick `ticks`: `position` is the launched pattern's place for a hit
    // then (below 0: its last bars). False when none waits.
    bool launch_waits(uint32_t ticks, int& position) const;
    unsigned song_launch_bar(LaunchAt at, unsigned track) const;
    // Sequence links (model/scene_links.h, shell/scene_jobs.cpp): a pattern picked by hand, launched and kept in the
    // sequence in hand (not while the song plays); true when that sequence kept nothing before. Without `at`, as
    // Launch says; an edit's pick (an undo, a new take, a capture) is NextBar. pick_off(): the track off by hand (on
    // its bar while playing), kept so; track_off(): off without keeping (a sequence launch).
    bool pick(unsigned track, unsigned pattern);
    bool pick(unsigned track, unsigned pattern, LaunchAt at);
    bool pick_off(unsigned track);
    void track_off(unsigned track, LaunchAt at);
    bool keep(unsigned track, int target); // target: a pattern or scene_stops
    uint32_t stopped_now() const;          // tracks a follow action's STOP stopped, while patterns play
    // seq-sheet2 B (round 2, shell/chain_jobs.cpp): the pattern chain. chain_start() makes the selected track's chain
    // that one pattern, chain_add() puts another after the last (Seq held, a pad tapped after the first); chain_tick(),
    // each frame, queues a chained track's next pattern in the last bar of the one playing, so it begins as that ends.
    void chain_start(unsigned pattern);
    void chain_add(unsigned pattern);
    void chain_sequence(unsigned pattern, bool first); // a chain of sequences: the selected track's chain, every track following it
    int8_t chain_lead = -1;                            // the track whose chain launches sequences (-1: chains are one track's)
    void chain_tick();
    void sequence_chain_tick(unsigned t, uint32_t bar);
    std::array<bool, track_count> chain_queued {}; // the next of the chain is queued for the bar line
    std::array<uint32_t, track_count> chain_queued_start {}; // the pass playing when it was queued (EngineHost::start_of)
    // A chain of sequences: the tick the lead's sequence in the chain began (or begins, queued; UINT32_MAX: at Play).
    std::array<uint32_t, track_count> chain_from {};
    std::array<uint32_t, track_count> chain_seen {}; // and where the playhead was at the last look (moved back: from there)
    bool chaining = false;                         // chain_tick() launching: the chain stays
    // Roadmap P5 (shell/scene_jobs.cpp): scenes, a pattern or off kept for each track with a name and tempo of its own
    // (Seq held + Shift + pad, or a pad on SCENES), and patterns' follow actions (model/follow.h; the audio thread
    // brings them).
    void launch_scene(unsigned scene, bool quiet = false); // each track on its kept pattern: a sequence (shell/sequences.h); quiet: no notice (the chain)
    void set_scene_tempo(unsigned scene, int tenths); // below 30 BPM: none of its own
    void set_scene_colour(unsigned scene, int colour); // 0 none, 1-16 a track colour (issue 19)
    void scene_colour_kept(unsigned scene, uint8_t before); // the colour sheet's DONE: one undo step from `before`
    void name_scene(unsigned scene);                  // the Name sheet
    void name_track(unsigned t);                      // the Name sheet: a name of its own, kept when its sound changes
    void clear_scene(unsigned scene);                 // its kept patterns, name, tempo and colour; one undo
    void set_follow(Binding::Kind kind, int value);   // the selected track's pattern's
    void follow_to_column();                          // and onto the pattern every other track is on, one undo
    void capture_scene(unsigned scene);               // CAPTURE: what every track is on kept in the sequence, one undo
    void copy_scene(unsigned from, unsigned to);      // Shift + Erase on Sequences: `to` a copy, its patterns copied; one undo
    void keep_mute(unsigned track, bool on);          // a mute by hand, kept in the sequence in hand (not while the song plays)
    void follow_tick();                               // MIDI thread, often: chains told, what came followed
    std::array<uint32_t, track_count> follows_seen {};
    std::array<bool, track_count> chained_sent {};
    uint32_t scene_clips_at = 0; // ms: the engine's scene clips last told (follow_tick())
    uint8_t name_scene_at = 0;
    uint8_t name_track_at = 0;
    // Roadmap P5 (shell/scene_jobs.cpp): the song's tempo lane, a point at `bar` (0 tenths: none there), its shape.
    void set_song_tempo(unsigned bar, int tenths);
    void set_song_tempo_shape(unsigned bar, bool ramp);
    void clear_pattern(unsigned track, unsigned pattern);
    // A pattern onto another of `track`; from_track, when given, is where it comes from.
    void copy_pattern(unsigned track, unsigned from, unsigned to, int from_track = -1);
    void set_length(uint32_t ticks);                         // the selected track's pattern
    void set_division(Division division);
    void set_signature(unsigned index);                      // the project's; patterns of whole bars keep their bar count
    void set_seq_tempo(bool on);                             // Push on Tempo: BPM per pattern (SEQ) or global (GBL)
    void locate(int way);                                    // the wheel on Patterns: by a beat (Shift: by Q)
    unsigned tempo_now() const; // the project's (BPM per pattern: the lead's); roadmap P5: the song's lane where it plays
    // Plug-ins (shell/plugin_jobs.cpp, docs/MELODEE.md): the rack (set by the app); the picker opened for the selected
    // PLUGIN track's instrument or for a chain's slot; Push on a plug-in there; a card's value; the rack kept in step
    // with the project and the panel of the plug-in in view refreshed (often, from the shell's tick).
    PluginRack* plugins = nullptr;
    void open_plugin_picker(UiState::PluginTarget target, unsigned chain = 0, unsigned slot = 0);
    void aim_plugin(UiState::PluginTarget target, unsigned chain, unsigned slot); // where the next choose_plugin() goes
    void choose_plugin(const PluginFile& file);
    void close_plugin_picker();               // PLUG-INS left with nothing picked: the page it came from
    void see_plugin_rows(const std::vector<PluginFile>& files, bool note_fx);      // keeps the MIDI FX list's rows as seen
    void plugin_list_asked();                 // another list in PLUG-INS: the cursor on its first row, none of the old ones left
    int plugin_row_seen(const std::vector<PluginFile>& files, bool note_fx) const; // the row under the cursor (seen_row()), -1 none
    void set_plugin_param(int32_t id, int value);
    void open_plugin_presets(unsigned entry); // PRESETS for that plug-in; B1 there comes back here
    void toggle_plugin_transport(unsigned entry); // TRANSPORT on or off for that plug-in (PluginRef::transport)
    void choose_plugin_program(int index);    // that program, by its place in the plug-in's list (Stage's wheel)
    void pick_plugin_program(unsigned entry, int program); // a program by its number in the plug-in (a companion's pick)
    // Receive program change: Plug-in (shell/program_in.h): the plug-in of each PLUGIN track in `tracks` (a bit a
    // track) to the preset at `place` in its list; the header says which.
    void midi_program(uint16_t tracks, unsigned place);
    // Send program change (shell/program_in.h): a preset picked here for plug-in `entry`, at `place` in its list, queued
    // for each channel it goes out on; MidiIo's next pump sends them (Bank Select, then the Program Change).
    struct ProgramOut { uint8_t channel = 1; unsigned place = 0; };
    std::vector<ProgramOut> programs_out;
    void send_program(unsigned entry, unsigned place);
    // Remote preset CC (MIDI Config): the selected track's presets `steps` on (- back), whatever page is open: a
    // PLUGIN track's as PRESETS' wheel turns them (loaded once the knob rests), a MIDI track's PROGRAM (sent at once).
    void remote_preset(int steps);
    // Push on a Remote CC row (midi_row_learns()): the next CCs in take it (MidiIo), for learn_ms or until Push again;
    // midi_learning() while it waits (on MIDI Config only); learned_midi() once it has one.
    void midi_learn(unsigned row);
    bool midi_learning() const;
    void learned_midi(unsigned row);
    void companion_requests(); // what companion screens asked for, made here (plugin/companion_screen.h)
    void push_plugin_preset();                // PRESETS' Push: into the folder under the cursor, or load the preset
    void back_plugin_presets();               // PRESETS' B1: out of the folder in view, else back where it came from
    void plugins_tick(uint32_t now);
    // Purist's Knob FX on a card VST2 effect (phase 9; knob_fx.cpp): the card's list read once, the plug-in's values
    // read into Project::stock_knob once it opens, each knob's value text.
    void stock_vst_tick();
    // The insert's plug-in entry set to its VST2 effect's library (`fresh`: opened again at its defaults even if it was).
    void stock_vst_plugin(bool fresh);
    uint32_t stock_vst_synced = 0; // the plug-in's generation whose values were read
    int plugin_in_focus() const; // the entry the page in view shows, -1 none
    bool plugin_screen_input(ScreenKey key, int value); // an input handed to the plug-in screen in view (shell/screen_view.h); false: none
    // The plug-in page in view as the rack is told of it (entry no_plugin: none): each tick, and before each input, so
    // the input is the one in view's (PluginRack::screen_input()); then the input, false when the rack did not take it.
    ScreenView plugin_screen_view();
    bool send_screen_input(unsigned entry, const ScreenInput& input);
    bool plugin_screen_key(ScreenKey key); // MUTE or ERASE tapped: to the plug-in's own page when it takes the key; false: Melodee's job
    // A knob turned on a plug-in's own page that takes the knobs (screen_key_knobs): `index` the device's knob, 0-7
    // on the Move (0-2 K1-K3, 3-5 their Shift cards), handed to it. False: the page in view takes none (the cards' own job then).
    bool plugin_screen_knob(unsigned index, int delta);
    // A knob touched or let go, and a pad (pressed: `value` its velocity; let go: 0; `pressure`: pressed harder), on
    // such a page: handed to it (Schwung's knob overlay, its keyboard on the pads). plugin_screen_pad() true: the
    // page has the pads as its keys now (screen_key_pads), so the pad plays nothing; a pad pressed harder goes to the
    // page only then.
    bool plugin_screen_touch(unsigned index, bool down);
    bool plugin_screen_pad(bool pressure, unsigned index, int value);
    void plugin_page_action(unsigned entry, const ScreenAction& action); // a page's ask (plugins_tick())
    // Back on a plug-in's own page (its page under B1-B3, or an effect's full page): to the page where it takes Back
    // (screen_key_back), which goes up a level or, at its top, has the shell leave it (plugins_tick()); elsewhere the
    // page is left at once. False: no such page in view.
    bool plugin_screen_back();
    // The MPC's B1 on a plug-in's own page below its top (screen_key_up, asked now): up a level of it. False at its
    // top (or no such page): B1's own job.
    bool plugin_screen_up();
    // A pot over a page that takes its knobs a set at a time (plugin/plugin_screen.h ScreenKnobs): its knob `k` of the
    // set in hand touched, and turned `detents` where it is no parameter. False: no such page in view.
    bool plugin_screen_pot(unsigned k, int detents);
    // The name a plug-in's page asked for (ScreenAction::Kind::Name), on the naming screen; its answer to that page.
    uint8_t name_plugin_entry = no_plugin;
    void plugin_screen_leave(); // out of the plug-in's own page: Stage's EDIT (the Device View's sound), or the chain
    void sync_plugins();         // the rack told what the project uses now (PluginRack::sync)
    void split_shared_plugins(); // a copy's second user of an entry gets one of its own
    uint32_t plugin_panel_at = 0;
    unsigned plugin_view_seen = ~0u;
    std::vector<std::pair<std::string, int32_t>> plugin_rows_seen; // the MIDI FX list's rows as last seen: path and id
    std::string plugin_asked; // the plug-in Ask::ReplacePlugin asks about: its path, and its id in a bundle of several
    int32_t plugin_asked_id = 0;
    unsigned plugin_card_seen = 0; // the web page's changes to the card the picker has listed again for
    bool plugin_came_back = true; // false after going up (or a web page change), until the cursor lands on the row asked for
    // Where the plug-in list was left for each kind of slot (an instrument's, an effect's; a MIDI FX's has a list of its
    // own): each opens in its own, never in another kind's folder, where nothing would fit it. "" the Plugins folder.
    std::array<std::string, 2> plugin_folders {};
    // GET MORE (shell/module_jobs.cpp, pages/modules_page.cpp): Schwung's modules from its catalog, installed, updated
    // and removed by the app's manager (schwung/manager.h, set by the app where Melodee installs them itself: the MPC),
    // as the web page's Get more tab does, for the slot the picker was opened for. Its state looked at a few times a
    // second while the page is open or a job of it is under way, kept as `modules_view` for the screen; each result
    // that came since said once (`modules_said`).
    schwung::Manager* modules = nullptr;
    std::shared_ptr<const schwung::ManagerState> modules_view;
    uint32_t modules_looked = 0;
    uint64_t modules_said = ~0ull;
    // Ellic Studio's plug-in list (store/store.h, set by the app beside the manager), on the same page from the Get
    // more row ending the main Plugins list; the page shows the one UiState::modules_source says. Each is looked at,
    // and its results said, while the other works too: a result waits while the other's is still over the header.
    store::Store* plugin_store = nullptr;
    std::shared_ptr<const schwung::ManagerState> plugin_store_view;
    uint32_t plugin_store_looked = 0;
    uint64_t plugin_store_said = ~0ull;
    uint8_t result_said_of = 0;   // whose result was said last, and when
    uint32_t result_said_at = 0;
    const std::shared_ptr<const schwung::ManagerState>& catalog_view() const { return ui.modules_source == UiState::modules_store ? plugin_store_view : modules_view; }
    void open_modules(uint8_t source = UiState::modules_schwung); // the picker's Get more row: the catalog for its slot's kind
    void open_module_group(unsigned group); // a group of the plug-in list (module_list.h); 0: the top again, on its folder's row
    void open_folder_in_hand();             // Push or B3 OPEN on a group's folder row, if that is the one under the cursor
    void close_modules();         // B1 BACK: the picker again, on that row
    void modules_tick(uint32_t now);
    void look_at_modules(uint8_t source); // its state now, the cursor kept on its module as the rows change
    const schwung::ModuleState* module_in_hand() const; // the row under the cursor, null none (a group's folder)
    void module_b3();             // INSTALL, UPDATE, INSTALL AGAIN or LOAD on the module in hand; OPEN a group; TRY AGAIN offline
    void module_remove();         // REMOVE: asked first (Ask::RemoveModule), refused while another needs it
    void module_remove_asked();   // its yes: "Card changed" where added files would go now and the question said they stay
    void module_try_again();      // the catalog fetched again
    std::string module_asked;     // the module REMOVE asks about, and whose it is
    uint8_t module_asked_of = 0;
    // LOAD: the module's folder listed by the rack (its thread reads the card), then picked as the picker picks it.
    // A plain folder there (a plug-in's folder holding its .clap or .vst3) is listed in turn, for the plug-in in it.
    std::string module_loading, module_loading_in; // its folder's name, and the folder listed for it
    bool module_loading_inside = false;            // that plain folder is the one listed
    unsigned module_loading_track = 0;             // the track in hand at the press: another by the time it is listed, none loads
    uint32_t module_loading_at = 0;
    uint32_t module_loading_list = 0;              // that listing's number (PluginRack::browse()): no older rows are picked from
    // Prints (freeze plan F2a, shell/print_jobs.cpp): the engine (set by the app), the project's prints (PRNT, saved
    // and loaded with it), patterns of one track to print (a bit each; none: the one it plays), and their results
    // taken in, often, from the shell's tick.
    PrintEngine* printer = nullptr;
    PrintTable prints;
    // Freeze plan F3, audio tracks (shell/audio_jobs.cpp): the thread that maps their takes and writes new ones (made
    // once the app's print engine is set: none in the host tests), what each track's pack was made from, which were
    // let go by the audio thread (a track load, another project), the take armed or recording (-1 none) and whether the
    // audio thread has said it is (so its end can be told), the tracks whose takes it keeps quiet, the takes' overviews.
    std::shared_ptr<AudioTracks> audio_tracks;
    std::array<std::vector<std::pair<uint8_t, AudioRegion>>, track_count> audio_sent;
    std::array<uint32_t, track_count> audio_serial {};
    uint32_t audio_stale = 0xffff;
    std::string audio_sent_path;
    int audio_take_track = -1;
    bool audio_began = false;
    bool audio_prune = false; // a project just opened: its folder's takes no pattern plays go (once it has a file)
    // An imported MPC project's takes (shell/project_store.h LoadedProject::audio_from): where they wait until its first
    // save copies them beside it. takes_folder(): where this project's takes are ("" none yet: save first).
    std::string audio_staging_from;
    std::string takes_folder() const;
    uint32_t audio_quiet_sent = 0;
    std::shared_ptr<const TakePeaks> audio_peaks; // a new map on each change, shared with the screen
    void add_peaks(TakePeaks&& more);
    void sync_audio(); // each audio track's pack made again where its patterns' takes changed
    void audio_tick(); // packs made sent, packs done freed, takes recorded put in their patterns
    // Seq Record on an audio track: a take of one pass of its pattern, from where the pattern next comes round; false
    // (and a notice) when it cannot be. end_audio(): it ends now and is kept, or (not begun) is let go.
    bool record_audio(unsigned track);
    void end_audio(bool keep);
    // D13-B, a take on an empty Free pattern of an audio track (start_free() with `audio`): the pattern as it was, so a
    // take that brings nothing leaves it Free and Undo takes back the take and its length together (until the take is
    // put in). close_audio_free(): Seq Record off while it grows: its pattern ends at the end of the bar playing, or
    // in a bar's first eighth at that bar line, and the audio thread ends the take there; false when it has not begun.
    std::unique_ptr<Edit> audio_free_edit;
    bool close_audio_free();
    // D13-A, COMMIT on the Looper's sheet with an audio track in hand: the loop's frames asked of the library's thread,
    // then written as a take for the pattern that was in hand (one step Undo takes back; the pattern as long as the
    // loop's bars). Track -1: none on its way. commit_loop_take(): false (and a notice) when it cannot be.
    struct LoopTake { int track = -1; uint8_t pattern = 0, loop = 0; uint16_t tempo = 0; uint32_t ticks = 0; };
    LoopTake loop_take;
    bool commit_loop_take(unsigned loop);
    void loop_take_tick();                           // its frames handed to the audio tracks' thread once copied
    void land_loop_take(const AudioTakeDone& take); // and its file, whole, into the pattern
    // Seq Record on an audio track's lane with the song playing (shell/song_take.h): the take in a clip of its own, made
    // where it starts, in the track's first empty pattern no clip plays. The clip and the pattern go into the history as
    // Seq Record ends (one step: Undo takes back the clip and the take), the take into that step once its file is whole.
    struct SongTake {
        int track = -1;               // -1: none
        uint8_t pattern = 0;
        uint16_t bar = 0;             // where the clip starts
        unsigned last = ~0u;          // the last bar heard while the take ran (~0u: it has not run)
        bool ended = false;           // Seq Record ended: the take's file to come
        bool keep = false;            // its step kept: its clip has song_take_mark(), and the take goes in there
        unsigned pushes = 0;          // History::pushes once its step was kept
        uint32_t length = 0;          // the clip's then, ticks: no more of the take is played
        std::unique_ptr<Edit> edit;   // until Seq Record ends
    } song_take;
    unsigned song_started = 0; // the bar the song last played from (Play, Shift + Play)
    bool record_song_audio(unsigned track, unsigned bar);
    // Seq Record writes into the song, or an audio take's file for it is still to come: no bars go in or out under it.
    bool song_records() const;
    void song_take_tick();  // often: the clip grows while the take runs; the loop coming round ends it
    void end_song_take();   // Seq Record off: the clip ends with the last bar heard, and is kept
    void land_song_take(const AudioTakeDone& take);
    unsigned fill_song_take(const AudioRegion& region, bool& kept); // the take in place of every mark: how many clips play it; `kept`: there was one
    void set_region_value(const Binding& b, int value); // Stage's CLIP and FADES cards on the pattern's take
    struct PrintAsk {
        uint8_t track = 0;
        std::array<uint64_t, (pattern_count + 63) / 64> patterns {};
        bool all = false; // every pattern of the track that prints (shell/chain_notes.h)
        PrintTap tap = PrintTap::PostFx;
        PrintTail tail = PrintTail::Loop;
        enum Mode : uint8_t { Print, Freeze, Unfreeze, AutoSample } mode = Print; // freeze plan F2b: the same ask freezes the track
        AutoSampleSettings sampling; // AutoSample: `melodee-autosample`
        bool check = false;          // AutoSample: the check alone, its findings in `melodee-print status`
        bool probe_first = false;    // AutoSample: the check, then sampled as it heard (as the sheet does)
        bool deep = false; // freeze plan F2d: a deep freeze (every pattern that prints, Post FX)
    };
    void print(const PrintAsk& ask);
    void print_tick();
    // The auto sampler (shell/auto_sample.h): a plug-in track sampled a key at a time into Samples/Keygroups/<name>/,
    // then played by a new KEYGROUP track. `autosample_track`: the track being sampled, -1 none.
    std::string autosample_name(unsigned track) const;
    void autosample(unsigned track, const AutoSampleSettings& settings, bool probe_first = false);
    bool autosample_check(unsigned track, const AutoSampleSettings& settings); // the check alone (AutoFindings); false: not started
    void autosample_tick();
    void autosample_landed(const AutoSampleResult& result);
    int first_empty_track() const; // -1: none
    int8_t autosample_track = -1;
    // Flatten (shell/flatten_jobs.cpp, engine/pad_flatten.h): Shift + B1 on the pad EFFECTS page renders the kit pad
    // in hand once into Samples/Flattened/<sample> FLAT.wav on the print engine, and once the file is read it plays on
    // that pad with the values it baked back as a new pad has them, its chain empty and its baked Motion lanes gone:
    // one undo. Shift + B1 again while it renders calls it off. flatten_from: the pad as it was when it started.
    // The stock app's Resample Pad and Normalize (app_profile stock_sample_mode): the file made in the temp project's
    // folder as "<name>-Flattened" (the pad's volume, pan and Knob FX in it, the tail asked) or "<name>-Normalized" (the
    // region up to 0 dB), and the pad on it, every pad of the kit on the sample for Normalize; one undo.
    void flatten_pad(const std::string& save_as = {}); // `save_as`: Save Sample, into Samples/<save_as>.wav, the pad as it is
    void stock_normalize();
    void flatten_tick();
    void flatten_landed();
    struct FlattenFrom { uint8_t track = 0, pad = 0; PadSound sound {}; Chain chain {}; unsigned tempo = 0; bool loop = false; uint32_t loop_start = 0;
                         bool stock = false, normalize = false, extract = false, saves = false; };
    FlattenFrom flatten_from;
    // A MIDI track's instrument outside (engine/external_notes.h): the job under way is one; the input whose sound
    // the input's ring and meter are given while the sheet is on a MIDI track or its job runs (-1: Input Config's own).
    bool autosample_outside = false, autosample_playing_told = false;
    int8_t autosample_source = -1;
    // The AUTO SAMPLE sheet: Sample Record again on a plug-in track's PRINT. B3 (or Push) SAMPLE starts it, B1 or
    // Sample Record calls it off, B2 the next row of cards.
    void open_auto_sheet();
    void auto_sheet_go();
    void auto_sheet_cancel();
    void auto_sheet_row(int way);
    void auto_sheet_set(Binding::Kind kind, int value);
    AutoSampleSettings auto_last {}; // the settings sampled with last, for the next sheet
    // Freeze plan F2b (shell/print_jobs.cpp): a track frozen plays its prints instead of its engine and chain (the
    // patterns asked; none: every pattern that prints). What is missing or changed is printed first; the track plays
    // live until every print is ready, then switches on a bar line. Unfreezing is at once and keeps the prints.
    // Each freeze asked has a serial: the prints of one a later ask replaced are dropped. `freeze_waiting`: a bit a
    // track whose prints wait for the print engine. refreeze(): the track's prints checked and played again (after
    // the audio thread took the track anew: a copy, an undo, a move).
    void freeze(const PrintAsk& ask);
    void unfreeze(unsigned track);
    void refreeze(unsigned track);
    bool frozen(unsigned track) const { return prints.freeze[track % track_count].frozen(); }
    std::array<uint32_t, track_count> freeze_serial {};
    uint32_t freeze_waiting = 0;
    // The clips without notes a deep freeze prints by itself once the track plays them (print_tick()), apart from its
    // freeze until they are printed. Not saved; let go with a project load, a new freeze and a track put in its place (restore_track()).
    std::array<AddedPrints, track_count> added_prints {};
    // Freeze plan F2d: a deep freeze also lets go of the track's plug-in and its chain's plug-ins (PluginRack::sync's
    // `asleep`): its pads play nothing and only its prints sound. `deep_hold`: deep-frozen tracks whose plug-ins stay
    // until their prints play and the engine sleeps (`deep_sent`: when their pack went, ms). Unfreezing one thaws it:
    // `thawing` tracks reload their plug-ins with the state they were let go with, the prints playing meanwhile, and go
    // live once every one is open (thaw_tick()). plugins_asleep(): the tracks whose plug-ins are let go now.
    bool deep(unsigned track) const { return prints.freeze[track % track_count].state == FreezeState::Deep; }
    uint32_t deep_hold = 0, thawing = 0;
    std::array<uint32_t, track_count> deep_sent {}, thaw_since {}, thaw_ready {};
    uint32_t thaw_took = 0; // ms, the last thaw's
    // For `melodee-freeze status` (any thread): the deep-frozen tracks, the thawing ones, the last thaw's ms.
    std::atomic<uint32_t> deep_now {0}, thawing_now {0}, thaw_took_now {0};
    uint32_t plugins_asleep() const;
    void thaw_tick();
    void go_live(unsigned track); // the freeze dropped at once (unfreeze() of a track not deep, or a thaw done)
    // Freeze plan F2c (shell/print_sheet.cpp). The PRINT sheet: opened by Sample Record on a PLUGIN or MIDI track (B3
    // PRINT on a kit's Record), its pads the patterns of the bank in view (a tap lights or leaves one out, B2 ALL), B3
    // FREEZE prints and freezes them, B1 CANCEL closes it or calls the prints off with nothing changed.
    void open_print_sheet();
    void print_sheet_pad(unsigned pad);
    void print_sheet_all();
    void print_sheet_go(bool deep_freeze = false); // freeze plan F2d: Shift + B3 DEEP FREEZE
    void deep_freeze(unsigned track);              // Shift + B3 on a frozen track's Stage
    void print_sheet_cancel();
    void print_sheet_unfreeze(); // Shift + B1 UNFREEZE, or B3 with no pattern lit on a frozen track
    // Seq held + Sample Record: while Seq stays down each pattern pad freezes or thaws its pattern; on its release the
    // track is frozen as they stand (prints made first), or unfrozen when none is left.
    void seq_print_start();
    void seq_print_pad(unsigned pad);
    void seq_print_end();
    // An edit of what a frozen track's prints are made of (its sound, kit pads, chain at Post FX, a frozen pattern):
    // print_covers() says so; frozen_edit() also asks "Unfreeze track N?" (B3 UNFREEZE) and the edit must not
    // happen. Every edit kept in the history passes edit_gate(): one that changed such a thing is put back and asks.
    bool print_covers(const UndoScope& scope) const;
    bool frozen_edit(const UndoScope& scope);
    bool frozen_edit(unsigned track); // anything of the track (recording)
    bool edit_covers(const Edit& edit) const;
    unsigned edit_track(const Edit& edit) const; // the frozen track an edit_covers() edit touches (an undo or redo asks too)
    static bool edit_gate(void* context, Edit& edit);
    // While Seq Record is on, a change of `scope` is the take's and keeps no step of its own; but what a frozen track
    // holds is in no take: its change goes to edit_gate() as at any time.
    bool take_keeps(const UndoScope& scope) const { return ui.recording && !print_covers(scope); }
    void ask_unfreeze(unsigned track);
    // Each track's choices at its last freeze (picks, tap, tail; kept through an unfreeze for the next PRINT sheet), and
    // its share of a block as it played live then (0: not known), for what freezing saved.
    std::array<TrackFreeze, track_count> freeze_last {};
    std::array<float, track_count> live_load {};
    TrackFreeze print_was {}; // the track's freeze before B3 FREEZE, for B1 to put back
    // Each frozen track's prints in small (PrintPeaks, shell/print_engine.h), by pattern, as their freeze was made.
    std::array<std::vector<std::pair<uint8_t, std::array<uint8_t, 96>>>, track_count> print_peaks {};
    // Sampler tracks
    SampleLibrary* library = nullptr; // set by the app; the service thread reads the files
    std::vector<std::string> prog_paths; // the card's .progression files, as the Prog layout's wheel walks them (listed when first wanted)
    SongSection song_section;             // in hand on Song (issues 60, 129, shell/song_range.h): Push places it
    std::vector<std::string> prog_places; // and each one's place in 16 Levels FILE's folders (shell/progression_tree.h)
    std::string prog_folder;              // FILE's folder in view ("" the top) and its rows
    std::vector<ProgRow> prog_view;
    // Projects on the card
    ProjectStore* store = nullptr;
    UsageLog usage;           // Settings' doors K2 (shell/usage_log.h): off until turned on
    void flush_usage();       // its lines to the card now (the project store's thread writes them)
    CardLink* card = nullptr;          // SD card access (shell/card_access.h): set by the shell
    UpdateLink* updates = nullptr;     // updates from the card (shell/update.h), set by the shell
    void card_access();                // Project's SD card access row: lend the card, open its page
    // The audio tracks' takes and the frozen tracks' prints play from files on the card, which keep it from being
    // unmounted: put down before the card is asked for, and made again once it is back (or would not go).
    enum class CardHold : uint8_t { None, PuttingDown, Asked };
    CardHold card_hold = CardHold::None;
    uint32_t card_unsent_takes = 0, card_unsent_prints = 0; // tracks the audio thread is still to be told of
    uint32_t card_hold_since = 0, card_answers = 0;
    void card_tick();
    void card_take_up(); // the takes and prints made again
    std::string project_path;         // the file this project came from or went to; empty when new
    std::string project_folder;       // the Project page's folder, relative to the root
    // The browsers keep their place: each drive's folder and row (Samples by Drive; Project 0 the card, 1 internal),
    // so B2 there and back, or leaving and coming back, lands where it was.
    struct BrowserPlace { std::string folder; uint16_t row = 0; bool set = false; };
    // The sample browser's places: where it was left for each kind of track it is opened for (a kit, a keygroup, an
    // audio track, anything else) on each drive, and the drive; one never browsed for starts at the card's top.
    static constexpr unsigned browse_kinds = 4;
    std::array<std::array<BrowserPlace, 2>, browse_kinds> files_places {};
    std::array<uint8_t, browse_kinds> files_drives {};
    int files_kind = -1;             // whose place the browser shows; -1 none yet
    unsigned browse_kind() const;    // the selected track's
    void browse_for_track();         // Samples opened: the selected track's kind's place
    std::array<BrowserPlace, 2> project_places {};
    int files_row_wanted = -1;        // Samples: the row to land on once the folder asked for lists
    bool project_sheet_due = false;   // ... and its sheet opened there (FIND)
    std::string project_list_from;    // Project: the folder STARRED or RECENT was opened from, which BACK goes to (issue 182)
    std::string project_row_path;     // Project: the entry to land on once the folder lists (the open project, at first)
    std::string delete_path;          // Erase in a browser (shell/delete_jobs.h): what the question on screen would delete
    unsigned removals_seen = 0;       // the library's deletions the plug-in picker has listed again for
    bool project_list_opened = false; // the list has been opened since start, or since a project was loaded (issue 178)
    bool dirty = false;               // changed since it was saved or loaded
    // The last save (SAVE, autosave, the stock app's temp project): a plug-in's state not read whole in time (another
    // thread held it: plugin/timed_state.h). Written all the same, its values as they are now; the project stays
    // changed, so leaving it asks and the background save tries again (shell/lights.cpp).
    bool plugins_late = false;
    uint32_t sent = 0;                // commands sent to the audio thread so far (the usage log: did a press do anything)
    // Moves whenever a kit (a track's pads, their chains, its zone trims) or a pattern may have changed: with every
    // control and MIDI message that reaches the shell (Shell::surface() and its like), and where a change is told to
    // the audio thread (send()'s edits, sync_pattern(), sync_motion(), a track sent whole, a project switched to),
    // which is how changes that arrive asynchronously land (a sample loaded, an arp's notes recorded). The screen
    // copies the kits and rebuilds the pattern sketches only when it has moved (Shell::snapshot()). MIDI thread,
    // under the shell's lock.
    uint64_t heavy_serial = 1;
    bool import_unsaved = false;      // an MPC project just opened, with no file of its own: saved by hand (SAVE AS), never in the background
    // Returns the save's number (ProjectStore::save()), 0 when none was asked for.
    uint32_t save_project_to(const std::string& path, bool replace = false); // `replace`: over another project there (issue 183)
    bool autosave(); // background save (shell/autosave.h): false with no card
    uint32_t autosave_temp(); // stock_projects: the background save into the stock app's temp project (shell/project_store.h); its number

    // Task 8F: the open project counts as saved only once its file is written. Its saves on their way to the card, by
    // their numbers (`temp`: the stock app's temp project; `other`: of a project no longer open), and what is surely on
    // the card: the file, name and first-save facts as last written (`save_anchor`, taken as a save is asked for with
    // none on its way, moved on as one is written). The latest save refused: back to the anchor, changed only if the
    // project held changes that file lacks (a clean project stays clean, fix round 1), said why. save_ends() takes the
    // store's news (Shell::lights, each tick) and returns them (SavesEnded).
    struct SaveOut {
        uint32_t number = 0;
        std::string path, name, audio_sent; // the file it writes, the name and takes' place it gave the project
        bool temp = false, other = false, gone = false; // gone: its file deleted since (DELETE of the open project)
        bool changed = false;               // the project had changes as it was asked for (`dirty`)
    };
    struct SaveAnchor {
        std::string path, name, audio_sent;
        bool import_unsaved = false;
        int16_t overview_new = -1;
        bool changed = false; // the project holds changes this file lacks: a save since asked for with changes
    };
    std::vector<SaveOut> saves_out;
    SaveAnchor save_anchor;
    uint32_t last_save = 0, last_temp = 0; // the open project's latest save to its file, to the temp project
    bool save_refused = false;             // and the latest of those to its file was refused (not saved since)
    std::vector<SaveEnd> saves_ended;      // the last few ended, any project's: save_state()
    enum SavesEnded : unsigned { FileRefused = 1, TempRefused = 2 };
    unsigned save_ends();
    enum class SaveState : uint8_t { Out, Written, Refused };
    SaveState save_state(uint32_t number) const; // 0, or one ended long ago: Written
    bool file_save_out() const;            // a save of the open project to its file on its way
    uint32_t latest_save_out() const;      // the latest save of the open project on its way (its file or the temp project), 0 none
    void say_refused(SaveRefusal why, bool unsaved); // the notice: "Unsaved · card full"; nothing unsaved: "Failed · card full"
    void file_gone();                      // the open project's file deleted: it has none now
    HeldLeave held_leave; // a way out of the open project waiting for its save (shell/ask.h leave_saved())
    uint32_t temp_serial = 0; // stock_projects: the store's opening this project came from (LoadedProject::serial); 0 none
    // stock_projects: the values the open project's empty pads hold (shell/project_store.h StockEmptyPads); a sample
    // loaded onto one starts from them, as in the stock app. Null: Melodee's new pad (PadSound {}).
    std::shared_ptr<const StockEmptyPads> stock_empty;
    PadSound empty_pad(unsigned track, unsigned pad) const;
    std::string load_asked;    // the project a question opens, reverts to or deletes (UiState::Ask::LoadProject, LoadLoses, RevertProject, DeleteProject)
    // The store's loads (ProjectStore::load's numbers) as they end here (Shell::lights takes them): the latest one ended,
    // and whether it opened (the project open now, a copy of an MPC project included). One held for its missing samples
    // (`load_held`) ends when its question is answered: RESOLVE opens it later, ABORT gives it up at once.
    uint32_t load_ended = 0, load_held = 0;
    bool load_opened = false;
    void load_ends(uint32_t load, bool opened) {
        if (load == 0 || load < load_ended) return; // not a load(), or one ended already by a later one
        load_ended = load;
        load_opened = opened;
    }
    // The Set Overview's Play (shell/set_overview.h): the load it waits for (0 none), its file, and whether what it opens
    // is still to be played (Play or Stop by hand on the open project meanwhile: not; the load still awaited).
    uint32_t overview_load = 0;
    std::string overview_load_path;
    bool overview_play = false;
    bool save_internal = true; // stock_projects: the Save sheet's last place, Internal after a start, as the stock app's
    bool save_sample_internal = true; // stock_record: Save Sample's last place, Internal after a start
    bool mixdown_internal = true;     // stock_song: the song's mixdown's last place, Internal after a start
    bool mixdown_overwrite = false;   // stock_song: the mixdown's file there already, Yes answered
    // stock_browser: the preview's level for the stock app's Preview Vol (UiState::preview_volume) heard at full velocity
    // through the kit's volume, as the stock app plays a preview at the file's own level (40 log10 v + 6 dB).
    uint8_t stock_preview_level() const;
    uint32_t save_project();          // to its file, or a new one; the save's number
    void save_and_say();              // SAVE (pages/project_page.cpp): to its file now, the header saying so
    void new_project(bool kit = false); // every track empty (kit: track 1 an empty kit)
    // Parity phase 10 (shell/project_jobs.cpp): New project asks first (B3 / B1); Load Kit.
    void ask_new_project();                   // the question, with what happens to unsaved changes
    // Its B3: saved first if it has a file, then a new one with no tracks and the track types on track 1 (B2 KIT: the
    // factory kit on track 1, Stage). `save` false: left as last saved (asked so). False: not started yet, held until
    // that save is written (shell/ask.h leave_saved()), or asked first as with Autosave Off (a late save, one refused).
    bool start_new_project(bool kit = false, bool save = true);
    std::string lesson_return;                // a lesson runs (shell/lesson_jobs.h): the file of the project open before it, "" none
    void load_kit_file(const std::string& path, const std::string& name, bool ask = false); // a project's kit onto the selected track, once loaded (ask: the LOAD KIT sheet first)
    // That kit onto the selected track, one undo; `effects`: with the buses and submixes its pads use (issue 109).
    void load_kit(const Project& from, const std::string& name, bool effects = true);
    std::string kit_from;                     // the file Load Kit waits for
    // Samples' LOAD KIT sheet: Push on a KIT over a kit track reads it, then asks which of its filled banks go into
    // which of the track's banks (ui.kit_sheet); LOAD puts those in as one undo, WHOLE KIT loads it as Load Kit.
    bool kit_ask = false;                     // the kit Load Kit waits for opens the sheet
    std::unique_ptr<Project> kit_held;        // the kit read, while the sheet is open
    void load_kit_banks(bool whole = false);  // LOAD: the banks picked; whole: WHOLE KIT of a bank file (banks_held)
    void kit_sheet_step(unsigned bank);       // a bank's card: the kit's next filled bank into it, then none
    // Kit bank files (shell/project_jobs.cpp, model/project_file.h): Push on one in the Samples browser
    // loads it into the selected kit's bank in view, once the service thread has read it; a file of several banks
    // opens the LOAD KIT sheet, each of its banks into the bank it was saved from at first.
    void load_bank_file(const std::string& path, const std::string& name);
    // Into bank `into`, one undo; `missing`: pads already known to have no file, counted in the notice.
    void load_bank(const BankFile& bank, const std::string& name, unsigned into, unsigned missing = 0);
    void load_bank_set(std::unique_ptr<BankSet> set, const std::string& name); // several banks: the LOAD KIT sheet
    std::unique_ptr<BankSet> banks_held;      // the bank file read, while the sheet is open (kit_held is then empty)
    std::string bank_from;                    // the file Load Bank waits for
    // Switches the whole app to `project`: the audio thread gets a copy, samples reload.
    // `plugin_states`: what its file kept of each plug-in (none: each opens at its defaults).
    // `prints`: what its file kept of its prints (none: none).
    void switch_to(const Project& project, const PatternBank& patterns, const std::string& path,
                   const std::array<std::vector<uint8_t>, max_plugins>* plugin_states = nullptr, const PrintTable* prints = nullptr);
    // The device's rate changed (Settings' SAMPLE RATE): the same project again, so the audio thread works out every
    // engine and effect anew at it. It stops playback. False when the queue was full (try again).
    bool reformat();
    // A whole project to the audio thread (switch_to, reformat). Where the host parks (EngineHost::park), the audio
    // thread fades out and goes still while reload_tick() builds the project here, so however big it is no block runs
    // late; a pack still waiting for the park gives way to a newer one. Otherwise a Reload, built on the audio thread.
    bool send_reload(ProjectPack* pack, bool keep_loops);
    // Each pass of the MIDI thread's loop: the parked build once the audio thread is still, and the Loading sheet
    // until the project's samples are in; then the heap the last project left is given back.
    void reload_tick();
    struct Reloading {
        ProjectPack* pack = nullptr;
        bool keep_loops = false;
        uint32_t serial = 0, since = 0; // the park's, and when it was asked for (ms)
        uint64_t blocks = 0;            // the audio thread's blocks then: none since means it is not running
    };
    Reloading reloading;
    uint32_t load_us = 0; // the last parked build's time, for status
    // The sheet goes when everything is in, or when nothing has come in for loading_most_ms (a file that will not
    // read must not hold the controls).
    static constexpr uint32_t park_patience_ms = 3000, park_stalled_ms = 250, loading_most_ms = 20000;
    std::bitset<sample_slots> loading_instruments; // the project's sample slots that hold an instrument, a bit each (switch_to)
    uint32_t loading_moved = 0;       // when something last came in (ms)
    unsigned samples_to_load = sample_slots; // next sample slot to (re)load after a switch
    // Issue 90: the files found on the card for samples the project opened without, named in their place and read;
    // marked to save, so the next save copies them in. `asked`: how many were looked for.
    void relink_samples(const std::vector<RelinkedSample>& found, unsigned asked);
    void find_kit_samples(); // a kit or bank loaded with files not where it names them: looked for the same way
    std::vector<uint16_t> slots_waiting;     // slots sample_slot() named while the library's queue was full: asked for again each pass
    // Roadmap P4 (docs/MIDI_TRACKS.md M4-M5): SysEx files read for MIDI tracks, waiting for MidiIo to send them; the
    // input each MIDI track was last told it plays, and when (sent again a second on, a track reload forgets it).
    struct SysexOut { uint8_t track = 0; std::vector<uint8_t> bytes; };
    std::vector<SysexOut> sysex_queue;
    std::array<int8_t, track_count> midi_audio_sent {};
    uint32_t midi_audio_at = 0;
    PadSound& pad() { return track().pads[track().last_pad % sampler_pads]; }
    void send_pad(unsigned track, unsigned pad);
    int sample_slot(const std::string& path, const std::string& name); // the project's slot for a file, asking for it to load
    void rechop();                                                     // Chop's slices from its type and amount
    Slices type_chop(bool* capped = nullptr) const;                    // what the type and amount cut now (no hand cuts)
    void chop_tap(unsigned pad, uint8_t velocity);                     // Chop: a pad (a slice through its kit pad, or Manual's taps)
    void chop_play_part(unsigned part);                                // Chop: the region from its sixteenth `part` (0-15) on, heard (a device's steps)
    // Issue 24, slice hits (model/slice_hits.h). Chop's pads: the slice played through its kit pad (all the pad has, and
    // the slice's own Reverse); while Seq Record runs also written as the pad's note with the slice's number; let go,
    // as long as it was held. False: no pad of the track holds Chop's sample (the pad auditions the file instead).
    bool slice_hit(unsigned pad, unsigned slice, uint8_t velocity);
    void slice_release(unsigned pad);
    void reverse_slice();                                              // Shift + Loop on Chop: the slice in hand's own Reverse
    std::array<int32_t, 16> chop_held {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1}; // each pad's slice hit, held
    int chop_kit_pad() const;                                          // the kit pad slice hits on Chop's sample play (-1 none)
    const Slices& live_chop(unsigned sample) const;                      // a sample's chop as slice hits play it: Chop's own while it holds it
    SlotTable<Slices> chops_sent;                                      // each sample's chop as the audio thread holds it
    void sync_chops();                                                 // the chops that changed since, to the audio thread
    // 3b: a change of Chop's slices from slice `first` on (another type or amount, Split, Merge, Erase) that slice hits
    // on those slices would hear asks first (Ask::Rechop), once a visit to Chop; else it is made at once.
    void chop_change(unsigned first, std::function<void()> change);
    std::function<void()> chop_pending;                                // the change the question waits to make
    void chop_tick(uint32_t ms);                                       // Chop: a take played out ends; a moved cut heard once
    void chop_jump(int delta);                                         // Chop: SHIFT + wheel, the cut onto the next hit
    void chop_erase(unsigned slice);                                   // Chop: Erase + pad, Erase: the slice joins its neighbour
    void chop_clear();                                                 // Chop: Erase + Chop, every cut out
    void chop_clean_key();                                             // Chop on Auto: B2 CLEAN on or off (shell/stems_jobs.cpp)
    unsigned chop_cut_slot() const;                                    // the slot Auto's cuts are found in: CLEAN's stem, else the sample
    std::unique_ptr<Edit> chop_take_edit;                              // Chop's take in progress: one undo step
    void open_take();                                                  // before a take begins (pad 1, the red after one)
    void end_take(uint32_t ms = 0);                                    // the take kept as one step; stopped short, the red stays
    uint32_t zero_cut(uint32_t frame) const;                           // Chop: a cut on a zero crossing, with Zero Snap on
    void snap_slices();                                                // Chop: every cut of the slices onto one
    // The wheel on a card (shell/fine_edit.cpp): a handle of Trim or Chop by a 1024th of the view on screen, a frame
    // zoomed all the way in, onto the next zero crossing that way with Zero Snap on; any other card a step.
    void fine_edit(const Binding& binding, int delta);
    void trim_moved(const FrameView& was); // a Trim or Chop handle moved: the view zoomed in keeps it in sight
    void chop_moved(const FrameView& was);
    bool exact_cut = false;                // the wheel's cut is where it goes (not pulled back by zero_cut)
    // The slices onto pads, from the first free one from `bank` on, as `play` lays them; `pattern`: a pattern of them
    // too; the pads laid. `tapped`: B3's tap, no sheet seen (D10-C): the notice names what was laid, with the undo keys.
    unsigned chop_to_pads(SlicePlay play, bool pattern, unsigned bank = 0, bool tapped = false);
    void follow_tempos(); // Follow on: each pad's own tempo, from its length as whole bars
    bool host_recording() const;                                       // a take is armed, cued or running
    // Input Config and Sample Record (parity phase 6, shell/sample_record.cpp).
    InputRoute* input = nullptr;                          // set by the app: the hardware behind the source
    void set_input_source(InputSource source, unsigned track = 0); // K1 on Input Config and Record (track: InputSource::Track)
    void set_input_tap(bool post);                        // Shift + K1 there: a track before or after its effects
    // Record with Melodee's own sound as the source (a track, the mix): from the pad tapped until the take ends, the
    // pads play the instrument instead of cutting the take (a track source: that track; Resample: the kit itself).
    bool record_keys() const;
    void record_key(unsigned pad, uint8_t velocity, bool down);
    bool record_key_held(unsigned pad) const { return (record_key_pads >> (pad % 16)) & 1u; }
    void record_octave(int way);                          // Minus / Plus meanwhile: the source track's pads an octave
    void cycle_monitor();                                 // B1: Off -> Auto -> On
    void toggle_rec_fx();                                 // Shift + B2 on Record (KNOB FX), B2 on Input Config: Rec Input FX
    void input_changed();                                 // a setting moved: the engine hears it, the card keeps it (soon)
    void record_pad(unsigned kit);                        // a pad on Record: record onto it; during a take, cut it there
    void record_press();                                  // Push on Record: arm onto the next empty pad, start now, stop
    void record_button();                                 // Sample Record on Record: a take ends; back to the pad's page
    bool take_source_free(unsigned track);                // false, with a notice: the source cannot be recorded onto `track`
    void send_take_source();                              // before RecordArm: when a Free take ends by itself, and the source
    // Record to notes (shell/note_take.cpp): Sample Record on a plug-in, keygroup or MIDI track.
    void note_take_press();                               // Push on Record there: arm, start now, stop
    void note_recall();                                   // Audio Recall there: the ring's last phrase becomes notes
    bool note_busy() const { return ui.note_state == 1 || ui.note_state == 2; } // the last take's notes still to come
    void aim_notes(unsigned track, unsigned clip);        // where the next ones go: the target, whole bars from the first note
    RecallOptions recall_options() const;                 // what the Settings page has it keep
    void live_toggle();                                   // LIVE (Shift + B3 on Record): the input plays the track
    void live_off();
    void live_tick();
    LivePlay live_play;
    uint8_t live_track = 0;
    NoteTake live_as;                                     // what it runs with
    int live_threshold = 0;
    std::function<void()> live_wake;
    void note_take_tick();                                // often: a take that ended is heard, its notes become a clip
    void note_take_drop();                                // the take and its sound let go
    bool write_notes(const HeardNotes& heard);            // into the clip the take was made for; false: nothing written
    bool rewrite_notes(std::shared_ptr<const HeardNotes> heard); // the take's clip again, as the settings are now; false: it stays
    bool note_clip_ours() const;                          // the last step is the take's and its clip is as that step left it
    void note_set(Binding::Kind kind, int value);         // a note setting turned; after a take the clip follows
    void note_knobs_step();                               // Shift + B1: NOTES; after a take NOTES, the input's, SENSITIVITY
    int note_clip(unsigned track) const;                  // the clip a take goes into: the one in hand if it holds nothing, the next; -1 none
    struct NoteTarget {
        bool on = false;
        uint8_t track = 0, pattern = 0, plugin = 0;
        EngineKind engine = EngineKind::None;             // the track's and its plug-in: another there since, and nothing is written
        uint32_t length = 0;                              // ticks as played; 0: the whole bars that hold the notes
        bool from_first = true;                           // tick 0 is the first note; false: where the loop came round
        bool faint = false;                               // heard, but nothing strong enough to write yet
        unsigned tempo = 1200;                            // as it was taken
    };
    NoteTarget note_target;
    NoteJob note_job;
    uint32_t note_finding_at = 0; // when the notes of the last take began to be looked for
    std::shared_ptr<const HeardNotes> note_heard;         // what the clip was written from, until Record is left
    std::shared_ptr<const NotePicture> note_picture;      // and as drawn, shared with the screen
    bool lay_take(const HeardNotes& heard, Pattern& clip); // into `clip`, and the picture; false: no notes
    bool draw_faint(const HeardNotes& heard); // the picture alone, all of them left out; false: none at all
    void audio_recall();                                  // Shift + Sample Record: the ring's last stretch (Recall length) onto the next empty pad
    void record_tick(uint32_t at);                        // often (ms): monitor and route wishes, settings kept, renders followed
    bool input_free(InputSource source);                  // false, with a notice, while a loop or MIDI track has its ADC side
    uint32_t settings_save_at = 0;                        // ms; 0 nothing waiting
    uint32_t settings_wait_at = 0;                        // ms: K1 last moved ui.settings_wait_row's value
    uint32_t rec_armed_at = 0;                            // ms
    bool monitor_sent = false, monitor_known = false;
    int monitor_track_sent = -1; // the audio track the input is heard through (Command::Monitor's index)
    int taken_sent = -1;                                  // InputTaken as last sent; -1 not yet
    int loop_monitor_sent = -1;
    int recall_mix_sent = -1; // RecallMix as last sent
    int gain_sent = 0;
    uint16_t record_key_pads = 0;                         // pads playing through record_key()
    // Renders of the mix (parity phase 6, shell/render.cpp): Resample (Shift + Pad 11, then a pad) and the song's mixdown.
    void resample();                                      // Shift + Pad 11: wait for the pad (again: not)
    void resample_pad(unsigned kit);                      // the pad: the pattern rendered onto it
    void resample_song(unsigned kit);                     // roadmap P3: Resample on Song, the song rendered onto the pad
    void mixdown(const std::string& name);                // Song's export, Audio mixdown, after the Name sheet
    // Song's export, an MPC 3 project or an Ableton Live Set (`live`), after the Name sheet (shell/song_export.cpp).
    void export_project(const std::string& name, bool live);
    std::vector<uint8_t> export_bytes(unsigned& left);    // the project to export, slice hits laid on free pads (issue 24)
    // Both wait for their plug-in tracks' prints: `export_pending` a bit a track still to print (one job a track, as
    // the print engine takes them), `export_printing` the track whose job runs (-1 none), then export_tick() hands
    // the project, its prints in, to the export once the last result is in.
    std::string export_name;
    uint32_t export_pending = 0;
    int export_printing = -1;
    bool export_waiting = false, export_live = false;
    void export_tick();
    void render_tick(uint32_t at);                        // a render ended: transport back as it was
    bool render_started = false;
    uint32_t render_since = 0;
    // Pad stems (shell/render.cpp): STEMS writes each kit pad the song plays apart too, in a folder of its kit's. The
    // pads past what one pass of the song can write wait for later passes: `stem_pass` of `stem_passes` (0: no stems).
    struct PadStem { uint8_t track = 0, pad = 0; std::array<char, 72> path {}; };
    std::vector<PadStem> stem_pads;
    unsigned stem_pads_taken = 0, stem_pass = 0, stem_passes = 0;
    std::string stem_name;
    void song_pad_stems();
    unsigned stems_a_pass() const; // the stems one pass of the song writes, the mix counted
    bool next_stem_pass(uint32_t now);
    // Song -> new pattern (parity phase 6, shell/song_export.cpp): the song's clips as one long pattern on every track, one undo.
    void song_to_pattern();
    void song_export_soft(int key);                       // the export sheet's B1 Cancel, B2 Audio mixdown, B3 New pattern
    // Sample files (parity phase 5, shell/sample_files.cpp): files made from
    // a pad's audio on the service thread, and the browser's loads.
    void trim_sample();                                  // Shift + Pad 13: the last pad's region as a file of its own, one undo
    void extract_slice();                                // Chop, Shift + B1: the slice as a file, onto the next empty pad
    void stock_extract();                                // the stock app's (stock_sample_mode; shell/flatten_jobs.cpp)
    void save_sample_as(const std::string& name);        // Save Sample (the stock app's Name sheet, Done): the region as Samples/<name>.wav
    // The browser's Push, Shift + pad; `start`, `end` (frames, end 0 the file's end): the trim sheet's, onto the pad.
    void load_file(const std::string& path, const std::string& name, bool next_empty, uint32_t start = 0, uint32_t end = 0);
    void files_landed();                                 // the library changed: made files onto their pads
    // The notes of the parts pads play (PadSound::note, shell/part_notes.cpp), found one at a time: that of the pad in
    // hand, and those 16 Levels and the KEYGROUP tracks play by.
    void part_notes_tick(uint32_t now);
    struct PartWanted { uint16_t slot = no_sample; uint32_t start = 0, end = 0, since = 0; bool asked = false; } part_wanted;
    void pad_tails_tick(uint32_t now); // the tails Quantum pads hold (shell/pad_tails.cpp)
    PartWanted tail_wanted;
    uint32_t tails_looked = 0;
    int next_empty_pad(unsigned after) const;            // the kit's next pad without a sample after `after`, -1 none
    // The browser (Samples): the file under the cursor heard when B3 is on;
    // a new listing puts the cursor on the folder it came out of; a preview
    // that has arrived plays, and stops away from the page and when its file
    // goes onto a pad.
    void preview_cursor();
    void stop_preview();
    void browser_tick();
    std::string files_folder_seen;
    unsigned previews_seen = 0;
    int previewing = -1; // the track a preview plays on, -1 none
    // Samples' trim sheet (shell/browse_trim.h, UiState::browse): K2 (or Shift + K1 / K2) on an audio file read it into a slot and raise
    // the sheet (`focus` the handle turned); B1, a move to another file or leaving the page lower it, the slot freed
    // when nothing plays it; Erase alone puts both ends back. browse_tick: the kept part heard once a moved end is still,
    // and the sheet down once its file is no longer under the cursor.
    bool browse_open(unsigned focus);
    void browse_close();
    bool browse_pad(unsigned pad, uint8_t velocity); // the sheet up: a kit pad selects it and plays the kept part (issue 150)
    void browse_erase(int handle); // -1 both
    void browse_tick(uint32_t ms);
    std::string browse_path; // the file the sheet trims
    uint16_t browse_cursor = 0;         // the row it was looked up at
    unsigned browse_generation = 0;     // and the library's list then
    uint16_t audio_cursor = 0xffff;     // UiState::files_audio: the row it was worked out for
    unsigned audio_generation = ~0u;
    // Settings > SEQ > Note preview (shell/note_preview.h): `events` of the selected track's pattern heard once, the
    // earliest of them (a chord), each as long as the sequencer holds it; `settle`: once the wheel has rested. What
    // still sounds of the last preview ends first. Nothing while the setting is off.
    void preview_notes(const std::vector<Event>& events, bool settle = false);
    void note_preview_tick(); // each UI tick: a preview waiting for the wheel plays, a sounding one ends on time
    void note_preview_end();  // what a preview still sounds ends now
    NotePreview note_preview;
    // land: 0 Extract (the next empty pad after `pad`), or Trim (`trim`); 1 onto `pad` itself (Recall,
    // Resample; one undo); 2 the take of Sample Record onto `pad`, with the pads cut from it (ui.rec_chop_*); 3 to 6
    // stems; 7 a flatten's file onto `pad` (flatten_landed()).
    struct PendingFile { int16_t slot = -1; uint8_t track = 0; int16_t pad = -1; bool trim = false; PadSound sound {}; uint8_t land = 0; };
    std::array<PendingFile, 8> pending_files {};
    // A sample slot held for a file the service thread makes, landing as `land` says; -1 when slots or the list are full.
    int hold_file(const std::string& name, unsigned track, int pad, uint8_t land);
    void drop_file(int slot);                            // a held slot nothing came for: free again
    void take_landed(unsigned track, unsigned kit, unsigned slot, const LoadedSample& loaded); // Sample Record's take onto its pads
    // Stems (shell/stems_jobs.cpp, shell/stems.h): the STEMS sheet for the kit pad in hand, B3 SEPARATE, B2 BEST
    // (a setting), B1 (which calls a running job off), the job's result each pass, and its four files, once read,
    // onto the next empty pads after the pad they came from (pending_files' land 3 to 6: DRUMS, BASS, MUSIC, VOCALS;
    // one undo).
    void open_stems_sheet();
    void stems_sheet_go();
    void stems_sheet_best();
    void stems_sheet_cancel();
    void stems_tick();
    void stems_landed();
    struct StemsFrom { uint8_t track = 0, pad = 0; PadSound sound {}; } stems_from; // the pad as it was at SEPARATE
    // Knob FX and the master compressor (parity phase 7, shell/knob_fx.cpp).
    void knob_fx_button();                                // Knob FX: the mode on (its page) or off
    void knob_fx_load(unsigned entry);                    // Push on the list: the entry's effect at its initial values
    void knob_fx_param(unsigned param, int value);        // K1-K3 (Shift: the second row) while the mode is on; knob_morph: the fader
    void knob_fx_edit(unsigned setting);                  // B1 A, B2 B (Knob FX C): the pots change that one, heard at it
    void knob_fx_pad(unsigned pad);                       // a pad on the page: a kit pad of the bank in view, or a track, on / off
    void knob_fx_all();                                   // Shift + B2: all on, or all off when all were on
    void knob_fx_bypass();                                // B3
    bool knob_fx_kit();                                   // its pads are kit pads (the selected track is a kit)
    void send_knob_state();                               // heard or not, and Rec Input FX
    void send_stock_knob();                               // the stock app's Knob FX insert (stock_knob_fx())
    void send_stock_knob_value(unsigned n);
    void send_knob_targets();
    void set_compressor(unsigned what, int value);        // as Command::Compressor's index: on, Color, attack, release, amount, boost, Sidechain, key, key pad (-1 whole)
    void set_stock_comp(unsigned k, float value);        // the stock app's Compressor (AppProfile::stock_comp): Attack, Release, Amount, In Boost, Color, Bypass 0..1
    // Effects: chain numbers as in model/project.h (tracks, buses, master).
    void set_effect(unsigned chain, unsigned slot, EffectKind kind); // kind None removes it
    void set_effect_param(unsigned chain, unsigned slot, unsigned param, int value);
    void set_effect_key(unsigned chain, unsigned slot, unsigned key); // roadmap P4: what keys a Compressor or Gate (fx_key_*)
    void toggle_bypass(unsigned chain, unsigned slot);
    void move_effect(unsigned chain, unsigned slot, int way);
    void copy_effect(unsigned chain, unsigned slot); // again in the slot after it (Shift + Erase)
    // MIDI FX of the track in hand (shell/note_fx_edits.cpp), each one undo step; the cursor is ui.note_fx_cursor.
    bool add_note_fx(NoteFxKind kind);                          // at the cursor; false and "MIDI FX full" at four
    bool replace_note_fx(unsigned slot, NoteFxKind kind);       // another effect in that slot (CHANGE), with its own first values
    void remove_note_fx(unsigned slot);                         // the rest close up
    void copy_note_fx(unsigned slot);                           // after itself
    void move_note_fx(unsigned slot, int way);
    void toggle_note_fx(unsigned slot);                         // bypassed or not
    void set_note_fx(unsigned slot, unsigned param, int value); // one undo step a gesture, as pots
    void change_note_fx(const NoteFxChain& next, const std::string& what);
    bool frozen_key_edit(bool key, int value); // a new key or scale that a frozen track's print does not have: asked first
    void note_key_tick();                  // the project's key and the Drums layouts to the audio thread, when they changed
    std::optional<Command> note_key_sent;  // as it was last told; none: what a load brought it, told again
    void sync_chain(unsigned chain); // after moving or removing: the whole chain again
    void send_fx(Command::Type type, unsigned chain, unsigned slot, unsigned param, int16_t value);
    void clear_fx_motion(unsigned chain);
    void set_return(unsigned bus, int level);
    // Song: after any change to project.song, send it to the audio thread.
    void sync_song();
    // Roadmap P5, always-on capture (shell/capture_jobs.cpp, shell/capture_ring.h): every note played on any track
    // (pads, keys, MIDI in), Record on or not, the last minutes of it; the transport's runs counted by capture_tick().
    std::unique_ptr<CaptureRing> capture_ring = std::make_unique<CaptureRing>();
    uint16_t capture_run = 0;    // the run the transport is in (0 stopped): a new one at Play, Locate, a loop's jump
    uint32_t capture_ticks = 0;  // where it was when capture_tick() last looked
    uint32_t capture_run_next = 0;
    void keep_played(unsigned track, int key, int velocity, bool down);
    void capture_tick();
    void set_arp(bool on) { set_arp(ui.track, on); }
    void set_arp(unsigned track, bool on); // that track's arp (Stage ARP, Shift + K2)
    void set_repeat(bool on) { set_repeat(ui.track, on); }
    void set_repeat(unsigned track, bool on); // that track's Note Repeat (let go after the track changed)
    // The Looper (shell/looper_jobs.cpp): refusals already said, and whether a loop records (the metronome's Rec).
    std::array<unsigned, loop_tracks> loop_errors {};
    bool loop_click = false;
    void set_click(unsigned mode); // the metronome: 0 off, 1 on, 2 only while Seq Record
    void send_click(bool hear = false); // `hear`: its sound once now, unless it is playing
    void send_repeat_velocity();
    void send_mute_kind(); // Settings > SEQ > Mute (issue 27): Audio or Notes, to the audio thread
    void send_slice_fade(); // issue 82: Settings' Slice fade to the samplers
    // Capture (Shift + Seq Record; round 2, capture C; roadmap P5): the last bars every track played (the phrase, or as
    // many bars as Settings keeps), each track's into its next empty pattern, which then plays; one undo. Nothing
    // played, or no pattern empty: a notice, and nothing changes.
    void capture();
    void capture_clear(); // nothing played kept: the next Recall finds none (Ableton Move's Shift + Capture)
    // Transport
    void play(bool external = false);          // external: MIDI clock in's Start (no count-in; the clock leads)
    void play_continue(bool external = false); // Shift + Play: on from where it stopped; external: MIDI Continue, from Song Position
    void fill(bool on);                        // Play held while playing (roadmap P1): FILL trig conditions play while it is down
    void stop();
    void all_off();
    void tap_tempo();
    void set_tempo(int tenths);

    // The most pads a device plays at once: the MPC's 16, Ableton Move's 32 (melodee/move/). A pad past 15 is
    // the next of the kit's banks, or the notes on up the track's layout.
    static constexpr unsigned surface_pads = 32;
    // The keys each pad started (a chord has up to four), so a release ends them, and the track they
    // went to: the selected track may change while the pad is down (Pad Bank + pad, Tracks).
    std::array<std::array<int32_t, notes_per_step>, surface_pads> pad_keys = [] {
        std::array<std::array<int32_t, notes_per_step>, surface_pads> keys {};
        for (auto& pad : keys) pad.fill(-1);
        return keys;
    }();
    std::array<uint8_t, surface_pads> pad_track {};
    void key(int key, int velocity, bool down, int cutoff = -1); // cutoff: a 16 Levels Filter pad's, to the arp
    // Ends whatever `pad` still sounds, on the track it played. Every pad release comes here, whichever
    // page or layer took it (the shell), so a page change while a pad is down never leaves a note on.
    void release_pad(unsigned pad);

    // MIDI in (parity phase 9, shell/midi_io.cpp): a note on track `t` as its pads would play it, but straight (no chord,
    // layout or response curve) and never sent out again; on the selected track it records as a pad does under Seq Record.
    void midi_key(unsigned t, int note, int velocity, bool down);
    void midi_release_all();                                // the input went away: every note it holds ends
    std::array<std::bitset<128>, track_count> midi_held {};  // keys MIDI in holds, by track
    // Whether a note is held on track `t`: a key MIDI in holds there, or a pad (they play the selected track).
    bool holds_notes(unsigned t) const { return midi_held[t % track_count].any() || (t % track_count == ui.track % track_count && held_pads()); }
    uint16_t fader_bent = 0; // tracks whose pitch bend the fader moved: shell/fader.cpp brings each back to the middle
    std::array<std::array<int32_t, 128>, track_count> midi_played {}; // what each of them plays
    bool midi_every_key(const Track& tr) const;              // 16 Levels on a kit pad: the whole keyboard is that pad
    // An instrument loaded onto a pad: its envelope and velocity go onto the pad once read.
    struct LandingPad { uint8_t track = 0; uint8_t pad = 0; uint16_t slot = 0; };
    std::vector<LandingPad> landing_pads;
    void land_instruments();
    bool refuse_instrument();                                // true, and says so, when the last pad holds one
    // Stage's ZONES (round 3 "instrument C"): a press of kit pad `kit` of the selected track, `semitones` from its
    // note, at `velocity`: when the pad holds an instrument, the zone it reaches is the zone in hand.
    void follow_zone(unsigned kit, int semitones, int velocity);
    bool from_midi = false;                                 // note() is playing what came in: not echoed out
    uint16_t midi_echo = 0;                                 // roadmap P4 (M3): but echoed on these MIDI tracks' own ports
    void change_midi(unsigned row, int way);                // one step along a MIDI Config row (shell/midi_config_rows.h)
    void set_midi(unsigned row, unsigned value);            // K1 on a MIDI Config row: its value as a list
    void reset_settings();                                  // MIDI Config's Reset Factory Settings, after B3
    // MIDI Panic (MIDI Config's row, `melodee-midi panic`): every note here ends, and MIDI out sends All Sound Off,
    // All Notes Off and pitch bend centre on every channel of every port (shell/midi_io.cpp, counting these).
    void midi_panic();
    unsigned midi_panics = 0;

    // Settings' SYSTEM page, USB HOST row (shell/usb_host.h): "OK on|off|otg" or "ERR ..." for `melodee-usb-host status`.
    std::string usb_host_status();
    // The port's own switch: any thread asks with want(), the service thread carries it out with service().
    UsbHost& usb_port() { return usb_host; }
    // MIDI thread, under the shell's lock: how the last switch went; the row shows the role the port has now.
    void usb_host_answer(UsbHost::Answer answer);
    // The USB DEVICE page: the USB audio devices' names (MelodeeApp hands them over on the MIDI thread), the one in
    // hand by index (its cards: Settings::use_usb_device), and which one the service thread opens (any thread).
    void usb_cards(const std::vector<std::string>& names);
    void set_usb_card(unsigned at);
    const std::vector<std::string>& usb_card_list() const { return usb_card_names; }
    unsigned usb_card_in_use() const { return usb_card_wanted.load(std::memory_order_relaxed); }
    // The NETWORK page's NEW PIN: another PIN for the web page, made on the service thread (net/page_access.h takes a lock).
    void new_network_pin() { network_pin_asked.store(true, std::memory_order_relaxed); }
    bool take_new_network_pin() { return network_pin_asked.exchange(false, std::memory_order_relaxed); } // service thread
    // Returns the product names for connected non-host, non-hub devices
    std::vector<std::string> usb_connected_devices() { return usb_host.connected_devices(); }
private:
    UsbHost usb_host;
    std::atomic<bool> network_pin_asked {false};
    std::vector<std::string> usb_card_names;
    std::atomic<uint8_t> usb_card_wanted {0};
    void double_notes();
    void scale_notes(bool slower, bool resize = false);
    unsigned held_pads() const { unsigned n = 0; for (auto& pad : pad_keys) n += pad[0] >= 0; return n; }
    std::array<uint32_t, 4> taps {};
    unsigned tap_count = 0;
    void record(int key, int velocity, int cutoff = -1, uint8_t flags = 0); // cutoff: 16 Levels Filter's, kept with the note (roadmap P3); flags: the note's (step_tuned)
    void record_release(int key);
    std::array<std::bitset<128>, track_count> pressure_taken {}; // keys whose PRESSURE lane took a press above none
};

} // namespace melodee
