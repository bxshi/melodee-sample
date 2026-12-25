// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/shell/project_find.h"
#include "melodee/model/sound_file.h"
#include "melodee/shell/mpc_project_save.h"
#include "melodee/shell/project_samples.h"
#include "melodee/shell/save_end.h"
#include "melodee/shell/xpj_document.h"
#include "melodee/shell/xpj_upgrade.h"
#include "melodee/ui/icon.h"
#include "surface/midi.h"
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

struct Hardware;
class Platform;
struct StorageSpace;

// Projects as files on the card, run on the service thread: Melodee/Projects
// on the first card ($MELODEE_PROJECTS on a host), in folders. The MIDI
// thread asks (list a folder, save these bytes, load, duplicate, delete, new
// folder, open at start) through a queue; loaded files come back through
// another, and the listing is read under a short lock. On the first pass it
// loads the project set to open at start or, with none set, the one last
// opened or saved, so a power-on picks up where the last session left off.
namespace melodee {

struct ProjectEntry {
    enum class Kind : uint8_t { Folder, Project } kind = Kind::Project;
    std::string name, path;
    unsigned tracks = 0, tempo = 0, projects = 0; // a project's tracks and tempo (tenths); a folder's projects
    int64_t modified = 0;
    // Its pad in the Set Overview (shell/set_overview.h): page * 32 + pad, kept in the folder's `.move-pads` as a
    // Set keeps its slot (Ableton Move's); a file new to the folder takes the first free one. -1 none yet.
    int pad = -1;
    uint8_t list = 0;     // issue 182: the row that opens STARRED (1) or RECENT (2), `path` that list's folder name, `projects` how many it holds
    bool starred = false; // on STARRED
    bool mpc() const { return kind == Kind::Project && path.size() > 4 && !path.compare(path.size() - 4, 4, ".xpj"); } // the MPC's own (shell/mpc_project.h)
};

// The MPC's internal drive in the Project list (B2): the stock app's own projects, its autosave and the factory ones,
// read only. Its folders start with ':', which no folder on the card can hold.
constexpr const char* internal_folder = ":internal";
inline bool on_internal(const std::string& folder) { return folder.compare(0, 9, internal_folder) == 0; }
// The card's own folders above Melodee/Projects (BACK at the top of the list), read only as the stock folder is:
// ":card" is the card's top, ":card/<folder>..." below it. Melodee/Projects and MPC-Sample/Projects, reached
// from there, are the list's top and its MPC Sample folder.
constexpr const char* card_folder = ":card";
inline bool on_card_top(const std::string& folder) { return folder.compare(0, 5, card_folder) == 0 && (folder.size() == 5 || folder[5] == '/'); }
// Issue 182: the project list's two lists, as the sample browser's (shell/sample_lists.h): STARRED (Shift + B3) and
// RECENT, the projects last opened or saved, newest first. Rows at the top of Melodee/Projects and of the card; opened
// as folders. Kept on the card as text, Melodee/StarredProjects.txt and Melodee/RecentProjects.txt.
constexpr const char* starred_projects = ":starred";
constexpr const char* recent_projects = ":recent";
inline bool project_list_folder(const std::string& folder) { return folder == starred_projects || folder == recent_projects; }
inline bool has_project_lists(const std::string& folder) { return folder.empty() || folder == card_folder; }
// A folder on the card ("" the list's top) as the list names it: under Melodee/Projects relative, the stock
// projects as "MPC Sample...", anything else ":card/...". `card` is the card's path, `root` Melodee/Projects.
std::string card_folder_of(const std::string& card, const std::string& root, const std::string& dir);

// The values an MPC project's pads with no sample hold (core mpc_project.h MpcProjectMap::Pad::empty, read with
// stock_steps), their amp and filter envelopes' Attack and Decay at the stock settings' Project Defaults: what the stock
// app gives a pad a sample is loaded onto (1.4.0.8; sample-purist reference/session-1/FINDINGS.md).
struct StockEmptyPads {
    std::array<std::array<PadSound, sampler_pads>, track_count> pad {};
    std::array<std::array<bool, sampler_pads>, track_count> known {};
};

struct LoadedProject {
    std::string path, error;
    std::vector<uint8_t> bytes;
    bool imported = false; // from an MPC project: the bytes are a Melodee project, with no file of its own yet
    std::string note;      // what the import did, or that it could not: a notice's words, its glyph note_glyph
    // Freeze plan F3: an import's audio takes, copied beside the projects as "<audio_from without .mldp> Audio" (a
    // hidden folder) until the project is first saved: Save copies them in as a Save As would ("" none).
    std::string audio_from;
    std::string card;      // the card's top when it was read: files saved on another card are looked for there (shell/card_paths.h)
    // The MPC's own project opened as itself (shell/app_profile.h stock_projects): `path` is its .xpj, which SAVE
    // writes back into; the store keeps the file's text and where each part came from.
    bool stock = false;
    // Which opening of an MPC project this is (stock): the background saves made from it name it (save_temp).
    uint32_t serial = 0;
    // stock_projects, Load: the sample files the project's layers name that its data folder does not have. The
    // project is not opened yet: the store waits for settle_missing(), as the stock app asks "Sample not found".
    std::vector<std::string> missing = {};
    // stock: what a sample put on one of its empty pads starts from (Context::empty_pad).
    std::shared_ptr<const StockEmptyPads> empty_pads = {};
    ui::Icon note_glyph = ui::Icon::None; // the note's glyph (a notice, shell/notice.h)
    // Which load() this is the end of (its number), held ones answered included; 0 none (the start's, a new one).
    uint32_t load = 0;
};

// A notice the store has for the shell (an export's outcome): its glyph and one to three words (shell/notice.h).
struct StoreNote {
    ui::Icon glyph = ui::Icon::None;
    std::string words;
};

class ProjectStore {
public:
    ProjectStore();
    ~ProjectStore();

    // MIDI thread.
    void list(const std::string& folder);   // relative to the root; "" is the root
    // `from`: the file it was saved as before (Save As, freeze plan F2d): its Prints folder copied beside the new one.
    // save(), save_collected() and save_temp() give the save a number (from 1, in the order asked); take_save_ends()
    // says how each ended, written or refused (task 8F). One the queue has no room for ends at once, refused.
    uint32_t save(const std::string& path, std::vector<uint8_t> bytes, const std::string& from = "");
    // A file of project bytes that is not the open project (Save Kit): written as save() writes, not the one to resume.
    void save_copy(const std::string& path, std::vector<uint8_t> bytes);
    // Issue 90: a save that copies the samples in `collect` into the project's own folder (shell/project_samples.h)
    // first, `bytes` naming the copies. A copy that cannot be made: `linked` (the project naming the files where they
    // are) is written instead. `chops`: slices to write into a copy once made (Chop's, written this save). `replace`:
    // another project is there (SAVE AS's REPLACE, issue 183): no sample of its own is taken for a copy.
    uint32_t save_collected(const std::string& path, std::vector<uint8_t> bytes, std::vector<uint8_t> linked, std::vector<CollectedSample> collect,
                            std::vector<std::pair<std::string, SampleChop>> chops, const std::string& from = "", bool replace = false);
    // Its number (loads_asked() just after it): the LoadedProject it ends in carries it (LoadedProject::load). Loads
    // are served in turn, so one ended ends every one before it too.
    uint32_t load(const std::string& path);
    void new_stock(); // stock_projects: the MPC's blank project, unsaved (shell/app_profile.h)
    // stock_projects: the open project as it is now (save_project's bytes) into the stock app's temp project
    // (/data/TempProjects), as the stock app's background save keeps it. Its own file is not touched. `serial`: the
    // opening the project came from (LoadedProject::serial); a save made from another (the project in hand before
    // the one now open, such as the empty one while the start's is still loading) is left out.
    uint32_t save_temp(std::vector<uint8_t> bytes, uint32_t serial);
    // The numbered saves that have ended since last asked, in the order they ended.
    std::vector<SaveEnd> take_save_ends();
    // Any thread: how many loads have been asked for. The app reads the card's folders ahead before it serves each
    // (shell/card_warm.h), so a project's plug-ins and samples never meet folders that have gone from memory.
    unsigned loads_asked() const { return load_count.load(std::memory_order_acquire); }
    void duplicate(const std::string& path, int pad = -1); // `pad`: the copy's in the Set Overview (-1 the first free)
    void star(const std::string& path);                             // issue 182: on STARRED, or off it
    void unlist(const std::string& list, const std::string& path);  // off STARRED or RECENT (`list`); the file stays
    void claim_pad(const std::string& path, int pad);      // a project's pad in its folder's Set Overview, if free
    // The Set Overview in use (opened, a pad claimed, a copy put on a pad): only then are its pads kept in a folder's
    // `.move-pads` (written, renamed, let go); before it nothing is written there and an existing file is left alone,
    // so a device that never opens it (the MPC) leaves its folders as they are.
    void use_overview() { overview_used.store(true, std::memory_order_release); }
    bool overview_in_use() const { return overview_used.load(std::memory_order_acquire); }
    void remove(const std::string& path);
    void new_folder();
    void open_at_start(const std::string& path);
    void opened(const std::string& path);   // the project now open, from its file: the one to resume at the next start
    void save_settings(const std::string& text, uint64_t target_mount_id = 0); // Melodee's settings (shell/settings.h), kept with the start project
    void clear_usb_host_boot(uint64_t target_mount_id = 0); // removes only usb_host_boot= lines from Melodee/settings on the matching mount
    void rename(const std::string& path, const std::string& name); // a project, in its folder
    void save_sound(const std::string& name, std::vector<uint8_t> bytes); // Melodee/Sounds/<name>.mlds
    void append_usage(const std::string& file, const std::string& text); // Melodee/Usage/<file> (shell/usage_log.h)
    void move(const std::string& path, const std::string& folder); // a project into a folder ("" the top), its name kept (" 2" on a clash)
    // The project (`bytes` as save_project() makes them, its file `path` for its prints and takes, "" unsaved) as an
    // MPC 3 project, Melodee/MPC 3/<name>.xpj on the card (shell/mpc3_export.h), or as an Ableton Live Set,
    // Melodee/Ableton/<name> Project/<name>.als (shell/live_export.h); " 2" on a clash. On a thread of its own:
    // copying its samples can take a while. One export at a time. What came of it comes back through take_note().
    void export_mpc3(const std::string& path, std::vector<uint8_t> bytes, const std::string& name);
    void export_live(const std::string& path, std::vector<uint8_t> bytes, const std::string& name);
    std::unique_ptr<StoreNote> take_note(); // MIDI thread: an export's outcome, if one is waiting
    // Issue 90: the sample files `missing` of the project `project` opened looked for on the card by name, on a thread
    // of its own (shell/project_samples.h find_moved_samples); a newer ask ends one still looking. What it found
    // comes back through take_relinked().
    struct Relinked {
        std::string project;
        std::vector<RelinkedSample> found;
        unsigned missing = 0; // asked for in all
    };
    void relink(const std::string& project, std::vector<std::string> missing);
    std::unique_ptr<Relinked> take_relinked(); // MIDI thread
    bool exporting() const { return export_busy.load(std::memory_order_acquire); }
    // Files renamed or moved since the last call, in order: the open project takes its file's new path here, once the
    // file has it, and not when it asks (the card may refuse). Until then its saves name the old path; the store
    // writes them to the new one (follow_moves).
    struct Moved { std::string from, to; };
    std::vector<Moved> take_moves(); // MIDI thread
    // MIDI thread: what the service thread asks for the file of the project now at `path`, wherever it went since.
    std::function<std::string()> where(const std::string& path) const;
    // A project path in the folder in view for a typed name: the name itself,
    // or with " 2", " 3"... when a project has it already, or a request still waiting is about to make it.
    std::string named_path(const std::string& name) const;
    // The same in `folder` of the projects' ("" their own), there or not (SAVE AS, issue 168).
    std::string path_in(const std::string& folder, const std::string& name) const;
    // FIND (issue 94): every project on the card (Melodee's and the stock app's), or with `internal` on the internal
    // drive, in folders too; it comes back through take_found().
    void find(bool internal);
    bool take_found(std::vector<ProjectFound>& out); // MIDI thread
    // The same in the projects' Kits folder (Save Kit; Load Kit finds them there).
    std::string kit_path(const std::string& name) const;
    // stock_projects: where the stock app's Save puts a typed name: the internal drive's projects
    // (/data/UserContent/Projects/User) or the card's MPC-Sample/Projects, "<name>.xpj" there ("" with no card).
    std::string stock_path(const std::string& name, bool internal) const;
    static bool internal_path(const std::string& path); // on the internal drive's projects (stock_path's Internal)
    // stock_projects: the answer to a Load's samples not found (LoadedProject::missing): RESOLVE opens the project
    // with them taken out of it, as the stock app does (core drop_mpc_samples); ABORT leaves the project open as it is.
    void settle_missing(bool resolve);
    std::unique_ptr<LoadedProject> take_loaded(); // a loaded project, if one is waiting
    // Any thread: the project opened at start not handed over by take_loaded() yet (false too once the store found
    // none to open). An app without the boot animation draws no page meanwhile (shell/ui_state.h starting).
    bool start_waits() const { return start_waiting.load(std::memory_order_acquire); }
    // A free name in the folder in view: "Project 3", or "<base> copy".
    std::string free_path(const std::string& base) const;

    // Any thread, before the threads start too: where projects live, $MELODEE_PROJECTS or Melodee/Projects on
    // the first card among `storage`'s mounts (empty with none), and the settings file beside them,
    // Melodee/settings: its start= and last= lines, and the rest, which Settings::read() takes.
    struct SettingsFile { std::string start, last, settings; bool usb_host_boot = false; };
    static std::string projects_root(const std::vector<StorageSpace>& storage);
    // Any thread: the app's own folder (shell/app_profile.h card_folder) on the first card, where its crash reports
    // and usage logs go: Melodee/ (empty with no card); with $MELODEE_PROJECTS, the folder that holds it.
    static std::string own_root(const std::vector<StorageSpace>& storage);
    static SettingsFile read_settings_file(const std::string& root);

    // Service thread.
    void service(Hardware& hardware);
    void service(const Platform& platform); // the same; the self-checks have no other hardware
    // Service thread: the card came back from a computer (SD card access): look for it and list it again.
    void rescan() { root.clear(); ticks = 0; }

    // Any thread but audio.
    struct View {
        std::string root, folder, start; // folder relative to root; start: the project opened at start
        std::vector<ProjectEntry> entries;
        uint64_t free_bytes = 0;
        unsigned saves = 0;              // finished saves, so a leave can wait for one
        std::string message;             // the last thing that went wrong, if anything
        std::string settings;            // the settings file's lines but the start one
        bool settings_read = false;      // the card's settings file has been read (or found missing)
        bool mount_checked = false;      // true after service() has checked storage mounts at least once
        uint64_t mount_id = 0;           // monotonic mount token (0 when no card is mounted)
        uint64_t settings_gen = 0;       // bumps only when settings are read/updated (not unrelated project scans)
        bool usb_host_boot = false;      // card-local usb_host_boot=1 state on disk
        uint64_t settings_write_errors = 0; // monotonic count of failed/dropped settings writes
        uint64_t settings_saves_ok = 0;     // monotonic count of confirmed settings writes
        std::vector<UserSound> sounds;   // Melodee/Sounds, by name
        std::vector<std::string> folders; // every folder under the root, relative ("Live/Set 1"), by name
    };
    void view(View& out) const;
    unsigned generation() const { return changes.load(std::memory_order_acquire); }
    uint64_t settings_generation() const { return settings_gen_.load(std::memory_order_acquire); }
    uint64_t settings_write_errors() const { return settings_errs_.load(std::memory_order_acquire); }
    uint64_t settings_saves_ok() const { return settings_ok_.load(std::memory_order_acquire); }
    unsigned saves() const { return saved.load(std::memory_order_acquire); }

private:
    struct Request {
        enum class Kind : uint8_t { List, Find, Save, SaveCopy, Pad, Load, Duplicate, Remove, NewFolder, OpenAtStart, Opened, Settings, ClearUsbHostBoot, Rename, SaveSound, Move, ExportMpc3, Usage, ExportLive, NewStock, SaveTemp, Settle, Relink, Star, Unlist } kind;
        std::string path;
        std::vector<uint8_t> bytes;
        std::string from = {}; // Save: the project's file before (Save As), whose prints come along; ExportMpc3, ExportLive: its file
        int pad = -1;          // Duplicate, Pad: the Set Overview's pad (shell/set_overview.h)
        uint32_t serial = 0;   // SaveTemp: the opening the bytes were made from; Settle: 1 RESOLVE, 0 ABORT; Load: its number
        uint32_t number = 0;   // Save, SaveTemp: the save's number (save()), its end reported by it
        // Save (issue 90): the samples copied in first, the project naming the files where they are if they cannot
        // be, and slices for the copies (ProjectStore::save_collected).
        std::vector<CollectedSample> collect = {};
        std::vector<uint8_t> linked = {};
        std::vector<std::pair<std::string, SampleChop>> chops = {};
        std::vector<std::string> missing = {}; // Relink: the files looked for
        bool replace = false;    // Save: over another project (issue 183), whose samples are not this one's
        std::string makes = {};  // Save, Rename, Move: the project file it is about to make (taken())
        unsigned moves_seen = 0; // the moves take_moves() had handed over when it was asked
        uint64_t mount_id = 0;   // Settings, ClearUsbHostBoot: mount token captured when enqueued (0 = any)
    };
    // Issue 90: the copies a save's project names made in its folder; false when a copy could not be made. The files no
    // slot names are taken out by prune_samples(), only once the project's file is written.
    bool collect_samples(const Request& r);
    void prune_samples(const Request& r);
    bool push(Request* request); // false: no room, the request gone (a numbered save ended, refused)
    uint32_t save_number = 0;    // MIDI thread: the last save's number
    std::vector<SaveEnd> save_ends; // under `lock`: for take_save_ends()
    void end_save(uint32_t number, SaveRefusal refused); // any thread
    SaveRefusal refusal_of(const std::string& path, size_t bytes) const; // service thread: a write to `path` failed
    SaveRefusal refuse_save(const Request& r, size_t bytes); // service thread: said on the Project page, and why
    SaveRefusal stock_refusal = SaveRefusal::Unknown;        // service thread: why save_stock() last returned false
    bool taken(const std::string& path) const;                   // there already, or about to be: not a free name
    void moved(const std::string& from, const std::string& to);  // service thread: a project's file has another path
    void follow_moves(Request& r);                               // service thread: asked before the shell knew of a move
    void run(Request& request);
    void scan();
    void find_all(bool internal); // FIND's list
    void publish_message(const std::string& message);
    // Service thread: the MPC project open as itself (stock_projects): its text, where each part came from, and the
    // project as last read or saved, which the next SAVE compares with.
    struct StockOpen;
    std::unique_ptr<StockOpen> stock_open;
    uint32_t stock_serial = 0; // openings so far (LoadedProject::serial)
    std::unique_ptr<xpj::UpgradeSchema> upgrade_schema; // app_profile.h upgrade_schema, read once
    bool upgrade_schema_read = false;
    const xpj::UpgradeSchema* stock_layout();
    // `blank`: the app's blank (app_profile.h blank_project), given the stock settings' Project Defaults as the stock
    // app's New Project gives them.
    void load_stock(LoadedProject& l, const std::string& read_from = {}, bool blank = false);
    bool save_stock(const Request& r);
    // The name a WAV file put on a pad takes in the open MPC project (core mpc_sample_name), the same at each save.
    std::string stock_sample_name(const std::string& path);
    // A Load whose samples were not all found (LoadedProject::missing), until settle_missing() answers.
    struct HeldLoad { std::string path; std::vector<uint8_t> bytes; std::vector<std::string> missing; uint32_t load = 0; };
    HeldLoad held;
    // Load of an .xpj: read, the temp project made from it, handed to the app; `ask`: held first while samples are missing.
    void open_stock(LoadedProject* l, bool ask = true);
    // `document` gets the stock app's MIDI settings first, as the stock app writes them into every project. `copy`:
    // sample files put on pads since, each into the temp project's data folder under its name there.
    // False when the temp project's file (or its link) could not be written.
    bool write_temp(xpj::Document& document, const std::string& copy_all_from, const std::vector<MpcSave::Copy>& copy, bool start_again = false);

    MidiQueue<32, Request*> requests;           // MIDI thread produces
    MidiQueue<4, LoadedProject*> loaded;        // service thread produces
    MidiQueue<4, StoreNote*> notes;             // the export thread produces
    std::thread exporter;                       // service thread starts and joins it
    std::atomic<bool> export_busy {false};
    std::thread relinker;                       // service thread starts and joins it (issue 90)
    std::atomic<bool> relink_stop {false};
    std::mutex relink_lock;
    std::unique_ptr<Relinked> relinked;         // the relinker's answer, under relink_lock
    void start_relink(Request& request);        // service thread
    void start_export(Request& request);        // service thread
    std::string root, folder, start, settings;  // service thread
    std::string pending_settings_;              // service thread: last requested settings not yet confirmed on disk
    bool has_pending_settings_ = false;
    bool card_usb_host_boot_ = false;           // service thread: card-local usb_host_boot=1 currently on disk
    uint64_t mount_id_ = 0, next_mount_id_ = 0; // service thread
    std::string own;                            // service thread: own_root()
    std::string last;                           // service thread: the project last opened or saved
    void remember(const std::string& path);     // service thread: `last`, written to the card when it changes
    bool write_settings_text(const std::string& candidate, std::error_code& error);
    void write_settings(std::error_code& error);
    // Issue 182, service thread: STARRED and RECENT, read as the card is found.
    std::vector<std::string> starred, recent;
    void lists_read();
    void list_write(const char* name, const std::vector<std::string>& paths);
    void lists_moved(const std::string& from, const std::string& to); // a project's file has another path; "" gone
    void scan_sounds();
    bool started = false;
    std::atomic<bool> start_waiting {true};
    unsigned ticks = 0;
    // Service thread: what scan() read out of each project file, by its path, kept while the file's time and size
    // stand, so a scan does not parse every project of the folder again.
    struct Scanned { int64_t modified = 0; uint64_t bytes = 0; unsigned tracks = 0, tempo = 0; bool ok = false; };
    std::unordered_map<std::string, Scanned> scanned;
    mutable std::mutex lock;
    View known;
    std::vector<std::string> making; // under `lock`: what the requests waiting are about to make (Request::makes)
    std::vector<Moved> moves;        // under `lock`: for take_moves()
    unsigned moves_seen = 0;         // MIDI thread: how many it has handed over
    std::vector<std::pair<unsigned, Moved>> moves_made; // service thread: every one, with its number (a rename is rare)
    unsigned move_count = 0;         // service thread
    std::vector<ProjectFound> found; // under `lock`: FIND's list until take_found()
    bool found_ready = false;
    std::atomic<unsigned> changes {0}, saved {0};
    std::atomic<uint64_t> settings_gen_ {0}, settings_errs_ {0}, settings_ok_ {0};
    std::atomic<unsigned> load_count {0};
    std::atomic<bool> overview_used {false}; // use_overview()
};

// The stock app's temp project's data folder (app_profile stock_projects): its samples while it is open, where the
// stock app writes a sample's slices and an edit's new files (Normalize, Resample Pad).
const char* stock_temp_data();
// A project file's data folder: "<folder>/<name>_[ProjectData]".
std::string mpc_data_folder(const std::string& project);

// The Project list's rows, the one count its list, K1's range and the shell agree on: SD card access at the
// top of every folder, then the folder's entries (New project and Save are tiles before the list).
inline unsigned project_rows(size_t entries) { return unsigned(entries) + 1; }
// The list's order: STARRED and RECENT, folders by name, then projects newest first or by name (Settings::project_sort).
// RECENT keeps its own.
void sort_projects(ProjectStore::View& v, bool by_name);

} // namespace melodee
