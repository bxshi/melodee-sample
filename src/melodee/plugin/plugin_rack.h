// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/model/project.h"
#include "melodee/plugin/note_fx_files.h"
#include "melodee/plugin/plugin_files.h"
#include "melodee/plugin/plugin_panel.h"
#include "melodee/plugin/plugin_screen.h"
#include "melodee/plugin/plugin_sleep.h"
#include "melodee/plugin/plugin_watch.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

// Melodee's plug-ins (docs/MELODEE.md, Plug-ins): VST3 bundles, CLAP and VST2
// libraries and Open MPC plug-ins from the card's Melodee/Plugins folder, as PLUGIN
// tracks and as effects in the track, bus and master chains.
//
// The rack follows the project. sync() compares Project::plugins and what uses
// each entry with what is loaded; its own thread then copies a plug-in into
// RAM (the card is mounted noexec), opens it at the device's rate and hands it
// to the engine host, which plays it from its next block. A plug-in nothing
// uses any more is let go the same way, and freed here once the audio thread
// hands it back. VST3 plug-ins are made on a JUCE message thread of the
// rack's; CLAP ones on the rack's own thread (plugin/clap_instance.h);
// 32-bit ARM ones run in a bridge process; the no-op GUI libraries some link
// (libGL, libX11...) and the bridge's runtime come out of the binary into
// /run the first time a plug-in loads. Plug-ins keep their presets
// and settings under $HOME, which is read only on the MPC: before one opens,
// $HOME points at Melodee/Plugin Data on the card.
namespace sample_host {
class CompanionHost;
} // namespace sample_host

namespace melodee {

class EngineHost;
class PluginHandle;
using sample_host::CompanionHost;
struct PluginSkin;

using PluginStates = std::array<std::vector<uint8_t>, max_plugins>;

// What a companion screen (plugin/companion_screen.h) asked of its plug-in, for the MIDI thread to make: a parameter
// (its index, `value` 0..1) or a program (its number in the plug-in). `generation`: the entry's when it was asked, so
// one asked of a plug-in since replaced is dropped.
struct ScreenRequest {
    uint8_t entry = no_plugin;
    uint32_t generation = 0;
    bool program = false;
    int index = 0;
    float value = 0;
};

// Heap freed back to the system (after a plug-in is freed; freeze plan F2d). Not on the audio thread.
void give_back_memory();
// JUCE's message thread for VST3 plug-ins started now (it lasts while any rack does), so a print host's rack does not
// start it among its own threads (shell/print_engine.cpp).
void start_plugin_messages();

class PluginRack {
public:
    // `stage`: put before its plug-ins' folder names under the stage root, so two racks (the live one and a print
    // host's, shell/print_engine.h) never copy into the same folder.
    explicit PluginRack(EngineHost& host, std::string stage = "");
    ~PluginRack(); // after the audio has stopped: frees every plug-in
    PluginRack(const PluginRack&) = delete;
    PluginRack& operator=(const PluginRack&) = delete;

    // MIDI thread: load what the project uses and is not loaded, let go of what
    // it no longer uses; at a new device rate, everything again (keeping its
    // state). Cheap when nothing changed. Freeze plan F2d: `asleep`, a bit a
    // deep-frozen track: an entry used by those tracks alone is not loaded, or
    // is let go with its state kept as it was (saved with the project
    // untouched), and loads with that state once its track wakes. `senders`:
    // the tracks whose clip goes out as MIDI (midi_senders()), whose MIDI FX
    // plug-ins stay awake.
    void sync(const Project& project, uint32_t asleep = 0, uint32_t senders = 0);
    bool asleep(unsigned entry) const;
    // Whether the plug-in of `entry` slept through its last render (plugin/idle_gate.h): not run at all. Any thread.
    bool idle(unsigned entry) const;
    // A project's file was read: the states it carried, each used the next
    // time its entry loads (sync() right after).
    void set_states(PluginStates states);
    // Saving: each entry's state as it is now (a plug-in still loading: what
    // it will load with). Any thread but audio; 200 ms at most, each plug-in
    // its share of what is left, so that one that does not answer does not
    // use up the others' time. `late`, where given: a bit for each entry whose
    // state could not be read whole in time, given as its last with its values
    // as they are now (plugin/timed_state.h): to be read again.
    PluginStates states(uint32_t* late = nullptr) const;
    // A copy of `entry` onto `copy` (a track copy): the same plug-in and state.
    void clone(unsigned entry, unsigned copy);
    // The same plug-in opened again at the next sync() (picked again after it failed or stopped working), with the
    // state it last had. The live rack also does it by itself for a plug-in whose file on the card changed
    // (plugin/plugin_watch.h), and for a CLAP plug-in that asked with request_restart(); reload_notice() then gives
    // its name, once ("" none).
    void reload(unsigned entry);
    std::string reload_notice();
    // One entry's state as it is now, as states() gives it.
    std::vector<uint8_t> state(unsigned entry) const;
    // Whether sync() named a plug-in for `entry` (loaded, loading, failed or asleep): what an edit that no longer uses it
    // lets go of at the next sync() (Context::keep_let_go).
    bool holds(unsigned entry) const;
    // Undo or redo of a plug-in replaced (shell/plugin_jobs.cpp): the entry opened again at the next sync() with
    // `state`, whichever plug-in the project names for it then.
    void restore(unsigned entry, std::vector<uint8_t> state);

    // MIDI thread: the panel for `entry` with row `row` of its parameters on
    // K1-K3; a parameter by its place among the shown ones, 0..plugin_param_max.
    void panel(unsigned entry, unsigned row, PluginPanel& out) const;
    void set_param(unsigned entry, unsigned shown, int value);
    // A plug-in's own screen (plugin/plugin_screen.h). MIDI thread: screen_view() each tick, the page in view (entry
    // no_plugin: none); screen_input() an input on that page (told first with screen_view()), handed to the plug-in by
    // the screen thread once that page's first whole frame is drawn, in order, and dropped if another page comes into
    // view first; false when not taken (not the page in view, or a flood), so the shell may use it.
    // set_screen_param() a value for the parameter its screen puts on K`k`. screen_picture(): the newest picture of
    // the screen in view, null none (any thread). panel() gives `screen` once the plug-in has drawn and named K1-K3.
    // screen_settled(): every input and name handed on (or dropped) and a frame drawn after them; screen_frames():
    // the frames drawn so far, changed or not (any thread; for tests, to know a page has gone on).
    void screen_view(const ScreenView& view);
    bool screen_input(unsigned entry, const ScreenInput& input);
    bool screen_settled() const;
    uint64_t screen_frames() const { return screen_frames_drawn.load(std::memory_order_acquire); }
    // The answer to the name `entry`'s page asked for (ScreenAction::Kind::Name): handed to it by the screen thread
    // while its page is the one in view, else dropped.
    void screen_text(unsigned entry, const std::string& text, bool cancelled);
    // The printed buttons the page of `entry`'s screen takes now (screen_key_mute, screen_key_erase), and whether it
    // takes Back and the knobs (screen_key_back, screen_key_knobs) and is below its top (screen_key_up); 0 none. Any
    // thread.
    uint8_t screen_keys(unsigned entry) const;
    // An instrument bypassed (the Move's Mute + push on its module, as Schwung's bypass): it still takes its notes and
    // plays, so a tail rings on and nothing jumps when it comes back, but none of it is heard. Not kept with the
    // project. Any thread but audio.
    void set_unheard(unsigned entry, bool on);
    // Stop with the transport stopped, and MIDI Panic: every effect fades out in its next block, is cleared of what it
    // held (a loop, echoes, a reverb's tail) and sleeps until something comes in, whatever tail it reports. Any thread
    // but audio.
    void stop_tails();
    bool unheard(unsigned entry) const;
    // The entries (a bit each) whose page Back reached at its top since the last call (ScreenKey::Back unused): the
    // shell leaves that page if it is still in view.
    uint32_t take_screens_left();
    // What the pages asked of the host since the last call (ScreenAction: a Schwung module's Swap, Remove, Auto
    // Sample), each with its entry, oldest first; for the shell to do (MIDI thread).
    void take_screen_actions(std::vector<std::pair<unsigned, ScreenAction>>& out);
    // Issue 99: the pad colours `entry` set (pad 1 first, 0xRRGGBB, 0 dark); false while it leaves the pads to
    // Melodee, or it is not open. Any thread.
    bool screen_pads(unsigned entry, std::array<uint32_t, 16>& out) const;
    void set_screen_param(unsigned entry, unsigned k, int value);
    ScreenPicturePtr screen_picture() const;
    // Companion screens (plugin/companion_screen.h, sdk/sample-plugin-sdk/include/sample_companion.h). MIDI thread:
    // take_screen_requests() what the screens asked for since, to make as a pot turn does; set_param_index() one
    // parameter by its index in the plug-in (a companion's edit, 0..plugin_param_max) while the entry is still on
    // `generation`; screen_notice() the name of a companion whose screen stopped, once ("" none; why: in the log).
    // screens() for `status`: entry:folder:state each, comma separated.
    void take_screen_requests(std::vector<ScreenRequest>& out);
    void set_param_index(unsigned entry, uint32_t generation, int index, int value);
    uint32_t live_generation(unsigned entry) const; // the generation the entry's plug-in was loaded on, 0 none
    // Every parameter's value 0..1 now (false: not open), and one's value as the plug-in shows it ("" none). Any
    // thread but audio.
    bool param_values(unsigned entry, std::vector<float>& out) const;
    std::string param_text(unsigned entry, int index) const;
    std::string screen_notice();
    std::string screens() const;
    // Its skin (plugin/plugin_skin.h), null none; loaded with it and never changed after. Any thread.
    std::shared_ptr<const PluginSkin> skin(unsigned entry) const;
    // PRESETS: the plug-in's named programs, and one of them picked (by its
    // number in the plug-in), switched to on the rack's thread. Picking the
    // one it is on loads it again (edits since are dropped). A CLAP plug-in's
    // presets are files: listed once the rack has looked for them (`finding`).
    PluginPrograms programs(unsigned entry) const;
    void select_program(unsigned entry, int program);
    PluginStatus status(unsigned entry) const;
    int instrument(unsigned entry) const; // 1, 0, or -1 while not known
    // A drum plug-in's voices (plugin/drum_map.h) on `entry`; none for any other.
    void drum_voices(unsigned entry, DrumVoices& out) const;

    // The picker. set_card(): the card's top folder ("" none), from the sample
    // library; the picker starts in its Plugins folder and goes up as far as
    // the card's top, so a plug-in anywhere on the card can be picked.
    void set_card(const std::string& top);
    // Another list than the one in view: its rows go at once, and view() is `looking` until the new ones are there.
    // "" the Plugins folder itself. With `row` (a listed plug-in's path, and its id in a bundle of several), the
    // listing's came_from is where that row is now. A folder no longer there lists the Plugins folder. What it returns is
    // this listing's number: the same folder's rows stay in view until View::listing is that one, or a later one.
    uint32_t browse(const std::string& folder, const std::string& row = {}, int32_t row_id = 0);
    void browse_up();
    // The MIDI FX picker's list (plugin/note_fx_files.h): the plug-ins in the Plugins folder and the folders in it that
    // are MIDI FX or marked as one, filled in as each is opened once, and ALL PLUG-INS. `from_all`: came_from is its row.
    void browse_note_fx(bool from_all = false);
    // The list in view again, whichever it is, its came_from the row asked for as in browse().
    void relist(const std::string& row = {}, int32_t row_id = 0);
    // Marked by hand as a MIDI FX, or no longer; kept on the card. take_mark_failed(): once, after one was not.
    void mark_note_fx(const PluginFile& file, bool on);
    bool take_mark_failed() { return mark_failed.exchange(false, std::memory_order_acq_rel); }
    // PLUG-INS is the page in view (each tick): only then are the plug-ins listed opened to see what they are, one at a
    // time; that ends once the page is left and goes on from there when it is back.
    void picker_shown(bool on);
    // The app's own rack, once, before set_card(): what its looks find is kept on the card (plugin/plugin_index.h).
    // Any other (a print's beside it) neither reads nor writes those files.
    void keep_index() { keeps_index.store(true, std::memory_order_release); }
    // Before browse(): whether the Plugins folder ends with Get more for Ellic Studio's list (PluginFile::store), the
    // slot the picker opens for taking what it has. Off until told.
    void offer_store(bool on) { offers_store.store(on, std::memory_order_release); }
    struct View {
        std::string root;   // the card's Melodee/Plugins folder; empty: no card
        std::string folder; // the folder listed
        bool top = true;    // the card's top: nothing above it to go back to
        bool home = true;   // the Plugins folder itself
        bool note_fx = false; // the MIDI FX list: `folder` is where the other lists were left
        bool looking = false; // asked for, not listed yet: no rows, the folder and where it is as asked
        int came_from = -1; // after going up: the row of the folder it came out of; after browse() with a row: that row
        std::string name;   // a device's own folder (plugin/plugin_kinds.h): as it is listed ("Schwung"); else empty
        std::string up;     // where BACK goes: the folder above, or from a device's folder at the top, Plugins
        std::vector<PluginFile> files;
        uint32_t listing = 0; // the listing (browse()) its rows are of; 0: none yet
    };
    View view() const;
    unsigned changes() const { return change_count.load(std::memory_order_acquire); } // the view or a status moved
    // The web page installed, replaced or deleted something on the card (any thread). What opening a plug-in found is
    // forgotten for one gone or changed since, and card_changes() counts up: an open picker lists again.
    void card_changed();
    unsigned card_changes() const { return card_count.load(std::memory_order_acquire); }
    // For `status`: each entry in use as entry:state:name:format:load (tenths of a percent), comma separated.
    std::string summary() const;
    // About (round 2): how many plug-ins are loaded and running, and their share of the audio time together.
    struct Usage { unsigned loaded = 0; float load = 0; };
    Usage usage() const;

private:
    struct Entry : PluginPlan {           // its bookkeeping (plugin/plugin_sleep.h), and:
        PluginHandle* live = nullptr;     // offered to the host (owned in `handles`)
        bool transport = true;            // the project's TRANSPORT for it (PluginRef::transport), for the next one too
        bool unheard = false;             // an instrument bypassed (set_unheard()), for the next one too
        std::string preset;               // the preset picked last (PluginRef::preset), named again when it reopens
        std::string error;
        PluginFile file;
        FileWatch watch;                  // its file on the card, as it was opened (plugin/plugin_watch.h)
        uint32_t ready_at = 0;            // when it last opened (rack_ms()), for restart_allowed()
        // Freeze plan F2d: put to sleep from working, the plug-in still in place until its state is read whole
        // (sleep()): its state is read from it meanwhile, and wanted awake again it plays on as it is (sync()).
        bool sleeping = false;
        // Its sleep, or its opening again (keep_state()), put off: its state could not be read whole. Tried again at
        // `retry_at` (retry_put_off()), while the entry is still at `put_off_generation`.
        bool sleep_put_off = false, reopen_put_off = false;
        uint32_t put_off_generation = 0;
        std::chrono::steady_clock::time_point retry_at {};
        uint8_t put_off_tries = 0;        // tries that failed in a row
        // Put off, or tried again and put off again: the next try 1 s after the first, then twice as long after each
        // that fails, 30 s at most; counted afresh once a read is whole (the put-off flags cleared).
        void put_off(bool sleep, std::chrono::steady_clock::time_point now) {
            if (!sleep_put_off && !reopen_put_off) put_off_tries = 0;
            sleep_put_off = sleep;
            reopen_put_off = !sleep;
            put_off_generation = generation;
            retry_at = now + std::chrono::milliseconds(std::min(30000, 1000 << put_off_tries));
            if (put_off_tries < 5) ++put_off_tries;
        }
        bool readable() const { return live && (status == PluginStatus::Ready || sleeping); } // its state from the plug-in
    };
    struct Job {
        enum class Kind : uint8_t { Load, Unload, Browse, Probe, Program, Sleep, Presets, NoteFxList, NoteFxMark } kind = Kind::Browse;
        unsigned entry = 0;
        uint32_t generation = 0; // Browse, NoteFxList: the listing it is (`listing`)
        std::string path;
        double rate = 0;
        int32_t id = 0;
        std::string row {}; // Browse: the row to find again (browse())
        bool note_fx = false; // Load: for a MIDI FX slot (plugin_plays_notes()); NoteFxMark: marked, or no longer
        std::chrono::steady_clock::time_point until {}; // Sleep: its state read by then, one time for those a sync() asks
    };
    void run();                                     // the rack's thread
    void load(const Job& job);
    void unload(unsigned entry, uint32_t generation);
    // Freeze plan F2d: its state taken, then let go as unload() does. `wait` false: another thread holding it is not
    // waited for (a retry: retry_put_off()).
    void sleep(unsigned entry, uint32_t generation, std::chrono::steady_clock::time_point until, bool wait);
    void switch_program(unsigned entry, uint32_t generation, int program);
    void find_presets(unsigned entry, uint32_t generation); // a CLAP plug-in's, once it plays
    std::string use_plugin_home();                  // before a plug-in opens: $HOME on the card; it ("" no card)
    void list(const std::string& folder, const std::string& row, int32_t row_id); // `row` as in browse()
    void list_note_fx(const std::string& row, int32_t row_id); // browse_note_fx()
    void show_note_fx(const std::string& row = {}, int32_t row_id = 0); // its rows, by what is known of the files found
    bool read_note_fx_marks(const std::string& top); // false: the file is there and could not be read
    void write_note_fx_mark(const PluginFile& file, bool on);
    void probe_listed();                            // instrument or effect, for listed plug-ins not known yet
    void free_retired();                            // plug-ins the audio thread has handed back
    void watch_files();                             // plug-ins whose file changed: opened again (live rack only)
    void restart(PluginHandle* handle);             // a CLAP plug-in's request_restart(): opened again
    // A working plug-in's state now into `state` (under `lock`), read by `until`; `wait` false: another thread
    // holding it is not waited for (a retry).
    bool keep_state(Entry& entry, std::chrono::steady_clock::time_point until, bool wait = true);
    void retry_put_off();                           // sleeps and openings again put off, when their time comes
    void clear_stopped();                           // effects stop_tails() stopped
    void idle_plugins();                            // CLAP plug-ins' main-thread requests
    void write_page_problems(const std::string& top); // the page files' problems on the card (plugin/page_file.h)
    void write_screen_problems(const std::string& top); // the companion screens' (plugin/companion_package.h)
    void find_companion(PluginHandle& handle, const PluginFile& file, const std::string& top, const std::string& stage);
    void destroy(PluginHandle* handle);
    void screen_run();                              // the screen thread: draws the screen in view
    bool offer(unsigned entry, PluginHandle* handle);
    void push(Job job);
    uint32_t ask_list(Job job, std::string at);         // a listing (Browse, NoteFxList): the only one whose rows are shown
    void changed() { change_count.fetch_add(1, std::memory_order_acq_rel); }
    bool referenced(const Project& project, unsigned entry) const;

    EngineHost& host;
    mutable std::mutex lock;                        // everything below but the thread
    std::array<Entry, max_plugins> entries {};
    std::vector<std::unique_ptr<PluginHandle>> handles; // live ones and those the audio thread still holds
    std::vector<PluginHandle*> retiring;            // offered away: freed once the host gives them back
    std::vector<std::pair<unsigned, PluginHandle*>> unoffered; // offers the host's queue had no room for yet
    std::deque<Job> jobs;
    std::condition_variable wake;
    bool stopping = false;
    std::string card_top, root, folder;
    View shown;
    uint32_t listing = 0;                           // the last one asked for (under `lock`)
    uint32_t listing_job = 0;                       // the rack's thread: the one it lists
    std::string listed_root, listed_top;            // `root` and `card_top` as the rows have them (no links)
    // What opening a plug-in once found: its own name, instrument or effect, and every plug-in a bundle holds.
    // `time`: the file's or the folder's own when it was opened (card_changed() forgets it once that moves). `checked`
    // false: read from the card's index, its stamp not compared yet (check_known()). `opened` false: it would not
    // open; not kept in the index, so it is tried again at the next start.
    struct Known : PluginKnown { std::filesystem::file_time_type time {}; bool checked = true, opened = true; };
    std::vector<Known> known;
    bool index_due = false;                         // another card: its index is to be read (under `lock`)
    std::atomic<bool> picker_open {false}, mark_failed {false}, keeps_index {false}, offers_store {false};
    // The rack's thread: the plug-in that stopped the app while the index could not be written: its name stays in
    // plug-in-opening.txt until it is. And whether that file went since its folder was last flushed.
    std::string opening_held;
    bool opening_gone = false;
    void end_opening(const std::string& top);       // no plug-in is being opened
    void flush_opening();                           // and that is on the card itself
    void load_index();                              // another card's index, and the plug-in that stopped the app
    bool write_index(const std::string& top, bool through);
    void check_known(const std::vector<PluginFile>& files); // what the index says of these: for a changed file, nothing
    Known look(const PluginFile& file);             // probe(), named on the card while it runs, and what it found kept
    void opened_well(const std::string& path);      // one that stopped the app once did not now
    std::string canonical_card() const;             // the card's top as list() gives its rows' paths
    // The MIDI FX list (rack's thread only): the files it is made from, and the card's marks as last read.
    std::vector<PluginFile> note_fx_found;
    std::vector<melodee::NoteFxMark> note_fx_marks;
    Known probe(const PluginFile& file);            // opens it just long enough to ask
    // Page files that could not be used, by file, and what was last written of them (rack's thread only).
    std::map<std::string, std::vector<std::string>> page_problems;
    std::string page_problems_written;
    std::string stage_tag;
    uint32_t stage_count = 0;
    std::atomic<unsigned> change_count {0}, card_count {0};
    std::thread thread;
    // The screen thread's: what the MIDI thread told it and the newest picture (under `screen_lock`, never held while
    // `lock` is taken); `screen_calls` held while it calls into a plug-in, so destroy() frees none meanwhile.
    mutable std::mutex screen_lock;
    std::condition_variable screen_wake;
    bool screen_stop = false, screen_poked = false;
    ScreenView screen_now;
    uint32_t screen_page = 0; // a new number each time another page comes into view (entry, area or rows)
    struct QueuedInput { uint32_t page; unsigned entry; ScreenInput input; };
    std::deque<QueuedInput> screen_inputs;
    uint64_t screen_sent = 0;               // inputs and names taken, ever
    std::atomic<uint64_t> screen_done {0};  // of them, handed on and drawn after, or dropped (the screen thread's)
    std::atomic<uint64_t> screen_frames_drawn {0};
    struct ScreenText { unsigned entry; std::string text; bool cancelled; };
    std::deque<ScreenText> screen_texts; // names typed for the pages (screen_text())
    uint32_t screen_left = 0; // a bit an entry: Back unused at its page's top (take_screens_left())
    std::vector<std::pair<unsigned, ScreenAction>> screen_actions; // asked by the pages (take_screen_actions())
    ScreenPicturePtr screen_latest;
    std::mutex screen_calls;
    // The companion screens' process (plugin/companion_host.h), used under `screen_calls` only; a session number for
    // each screen made (rack's thread); folders whose screen stopped this run, not tried again, and why screens
    // stopped, for the shell's notice (under `lock`); problems by folder, as written (rack's thread).
    std::unique_ptr<CompanionHost> companions;
    uint32_t companion_sessions = 0;
    std::set<std::string> companion_stopped;
    std::vector<std::string> screen_notices;
    std::vector<std::string> reload_notices;        // plug-ins opened again as their file changed (under `lock`)
    uint32_t watch_last = 0;                        // when watch_files() last looked (rack's thread)
    std::map<std::string, std::vector<std::string>> screen_problems;
    std::string screen_problems_written;
    std::thread screen_thread;
};

} // namespace melodee
