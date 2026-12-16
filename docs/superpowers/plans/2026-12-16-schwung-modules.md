# Schwung Modules on the MPC Sample Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Schwung's catalog on melodee.local with install, update and remove, and Schwung's synths, audio effects and MIDI effects playing in Melodee on the MPC Sample.

**Architecture:** melodee-move's module host moves into `src/melodee/schwung/`, with what differs by device behind one struct of functions each product fills in. On the MPC a manager thread fetches the catalog and modules through the computer's shared internet and keeps them on the card; libraries run from RAM, and `/data/UserData/schwung` is shown to Melodee alone in its own mount namespace. The web server only queues work and reports the manager's state.

**Tech Stack:** C++17, JUCE (JSON, gzip, plug-in host), QuickJS 2025-04-26, Schwung v1.10.0's screen code, libcurl opened at run time, BusyBox udhcpc, plain HTML/CSS/JS, Python unittest, Docker (linux/arm64).

**Spec:** `docs/superpowers/specs/2026-12-16-schwung-modules-design.md`

## Global Constraints

- Nothing on the MPC's internal storage is changed. `/data/UserData/schwung` is never written, moved or removed.
- Kerem, 2026-12-16: "no module should be written to internal storage. They need to be on the SD like any other plugin we have". Modules, their data, presets, downloads and caches go to the card; without a card nothing is installed. RAM (`/run`) holds only working copies.
- Kerem, 2026-12-16: "Just ignore that data/userdata fully, we will never store modules there or read from there". The MPC's real `/data/UserData` is never read or written. A module that names that path gets Melodee's view (RAM and links to the card) in its place.
- The audio thread never allocates, locks, waits or touches files for a module.
- A module's fault in loading never stops Melodee or loses a project.
- melodee.local, SSH and file sharing keep answering at 192.168.155.1 where the computer still uses that address.
- melodee-move loses nothing it does with modules today.
- No `#ifdef` per device. `src/` holds only `main.cpp` and `melodee/`; includes name a folder in `surface dsp drivers runtime melodee` (tests/test_layout.py). `base/` and `core/` are not edited here.
- Never read or adapt code from bobbydigitales/move-anything. Schwung (MIT) may be adapted with its notice kept in the file header.
- New files start with `// SPDX-License-Identifier: AGPL-3.0-only` and `// Copyright (C) 2026 Kerem Kilic (Ellic Studio)`; four-space indent; warning-free under `-Wall -Wextra -Werror`.
- Commits: on `main`, Conventional Commits, subject line only, no body, no trailers. Never push.
- Builds and tests (Kerem, 2026-12-16): tasks and fix rounds use the incremental `make -j8` and only the tests that cover the change, once when done. `./build.sh` and melodee-move's `./build.sh` are run by the controller alone: once after Task 7 and once after the last fix. Where a step below says `./build.sh`, read `make -j8` and the covering tests.
- Downloads and binaries stay in ignored `build/`, `.local/` or `dist/`.
- Schwung's code is pinned to v1.10.0, `753ee1ab6c8b67743eabfe0a6583a5cd707d00aa` (a tag object or a commit: record the commit it resolves to). `min_host_version` is compared with 1.10.0.
- Stable releases only. Kinds offered: `sound_generator`, `audio_fx`, `midi_fx`. `tool` and `overtake` are listed as **Move only**.
- User text says clip and scene, and uses plain names in demos.

## Review Focus

1. A module archive made for ext4 unpacked on exFAT (links, names that differ only in case, `:` or `?` in a name): links become copies, and a name the card cannot hold fails the install with the name in the reason, the old version untouched. (Task 4)
2. The cable pulled, or the card lent or taken out, in the middle of an install: the old version still works, the half-written folder is cleared at the next start, Melodee keeps playing. (Task 4, Task 5)
3. Internet Sharing turned on while the MPC is already plugged in, the computer now on 192.168.2.1 alone: melodee.local opens within about a minute without a page open first. (Task 6)
4. A module updated or removed while a track plays it: no crash, the track reloads the new version or says it is not on the card, the project keeps the track. (Task 2, Task 8)
5. A MIDI effect bypassed, removed or stopped while it holds notes: no note hangs. (Task 3)

## Files

| File | What it holds |
|---|---|
| `src/melodee/schwung/device.{h,cpp}` | What differs by device: `schwung::Device`, `use_device()`, `device()` |
| `src/melodee/schwung/{schwung_api.h, module_host, schwung_display, canvas_page, schwung_pages, module_calls}` and `host.js` | Moved from melodee-move |
| `src/melodee/schwung/module_plugin.cpp`, `.h` | The plug-in kind, from melodee-move's `hooks/schwung_modules.cpp` |
| `src/melodee/schwung/queues.h` | `SpscRing`, from melodee-move's `move/queues.h` |
| `src/melodee/schwung/midi_fx.{h,cpp}` | MIDI effects |
| `src/melodee/schwung/mpc_device.{h,cpp}` | The MPC's `Device`: card folders, RAM copies |
| `src/melodee/schwung/private_view.{h,cpp}` | The mount namespace |
| `src/melodee/schwung/catalog.{h,cpp}` | Catalog, metadata, releases, versions, update rules |
| `src/melodee/schwung/archive.{h,cpp}`, `installer.{h,cpp}` | Reading `.tar.gz`; install, swap, remove |
| `src/melodee/schwung/manager.{h,cpp}` | The thread, its queue, caches and state |
| `src/melodee/net/https.{h,cpp}` | libcurl opened at run time |
| `src/melodee/net/usb_lease.{h,cpp}` | The DHCP lease, route and DNS on `usb0` |
| `src/melodee/web/schwung_routes.{h,cpp}`, `web/static/modules.{html,js}` | The tab |
| `tools/schwung_pack.py` | Schwung's screen code and font as one file in the binary |
| `tests/schwung/…`, `tests/test_schwung_*.py` | Stand-in modules, catalog server, tests |

---

### Task 1: The module host in melodee-sample

**Files:**
- Create: the first five rows of the table, `tests/schwung/fake_module/`, `fake_fx/`, `fake_source/` (from melodee-move's `tests/`), `tests/schwung/host_tests.cpp`, `tests/test_schwung_host.py`
- Modify: `Makefile`, `src/melodee/dependencies.py`, `THIRD_PARTY.md`, `tests/test_layout.py` only if a new folder needs naming
- melodee-move: delete `src/schwung/`, `src/hooks/module_calls.*`; reduce `src/hooks/schwung_modules.cpp` to filling in `schwung::Device`; modify `Makefile`, `tools/dependencies.py`, `tests/move_tests.cpp`, docs that name the old paths

**Interfaces:**
- Produces, in `melodee/schwung/device.h`, namespace `schwung`:

```cpp
struct ModuleInfo; // module_host.h
struct Device {
    const char* tag = "SCHWUNG";             // as the picker shows it (the Move: "MOVE")
    std::string (*data_root)() = nullptr;    // Schwung's folder, as modules name it
    std::string (*modules_root)() = nullptr; // sound_generators/, audio_fx/, midi_fx/ are in it
    std::string (*code_root)() = nullptr;    // shared/, shadow/ and host/ (Schwung's screen code and font)
    // Opened elsewhere than where it is: `library` is what dlopen() gets, `folder` what the module is told is its own.
    // Null: where it is.
    bool (*stage)(const ModuleInfo& module, std::string& library, std::string& folder, std::string& why) = nullptr;
    void (*unstage)(const std::string& library) = nullptr; // after dlclose()
    int (*send_midi)(const uint8_t* bytes, int size, int cable) = nullptr; // a module's MIDI out (any thread)
    uint64_t (*midi_sent)() = nullptr;       // for report()
    uint32_t (*light)(int palette) = nullptr; // a Move LED colour as 0xRRGGBB
    bool (*reader_on)() = nullptr;
    void (*lock_code)() = nullptr;           // after a dlopen()
    void (*prefault_stack)() = nullptr;      // first on a thread that renders
};
void use_device(const Device& device);       // before the app starts; a null function keeps the default, which does nothing
const Device& device();
void register_modules();                     // the plug-in kind (melodee/schwung/module_plugin.h); called once, after use_device()
```

- [ ] **Step 1:** Run melodee-move's `./build.sh quick` on its current `main` and keep its log: the baseline.
- [ ] **Step 2:** Move the files with `#include "melodee/schwung/…"` names. `move::AudioBlock`, `audio_frames` and `audio_channels` become constants in `module_host.h`; `main_knob_cc`, `knob_first_cc`, and the two `button_cc()` numbers become named constants beside the code that uses them, with the Move's values. Every other `move::`, `move_link::` and `move_reader_on()` use goes through `schwung::device()`. Whatever nothing but melodee-move's tests uses moves with its tests.
- [ ] **Step 3:** `prepare_quickjs()` and `prepare_schwung()` (with `write_schwung_font()`) move to melodee-sample's `src/melodee/dependencies.py`, pinned as in Global Constraints with the archive's SHA-256 recorded. melodee-move copies `build/deps/quickjs` and `build/deps/schwung` from its melodee-sample checkout as it does the fonts.
- [ ] **Step 4:** Build QuickJS and the host in melodee-sample's `Makefile` with melodee-move's `QUICKJS_CFLAGS` less its `ARCH`, and `LDFLAGS`-style `-Wl,--export-dynamic-symbol=schwung_move_info` on the link. The path `host.js` is embedded from must resolve in both builds.
- [ ] **Step 5:** `tests/schwung/host_tests.cpp` takes the module host, page and plug-in checks from `move_tests.cpp` that need nothing of the Move, run by `tests/test_schwung_host.py` on Linux. Add: `use_device()` with every function null loads, plays and draws the stand-in synth without a crash.
- [ ] **Step 6:** melodee-sample: `make -j4` and `python3 -m unittest tests.test_schwung_host tests.test_layout -v` in `melodee-builder`. Expected: both pass. No kind is registered on the MPC yet, so the plug-in picker is unchanged.
- [ ] **Step 7:** melodee-move: `./build.sh` (full). Expected: passes with the same checks as the baseline, none removed except those moved in Step 5.
- [ ] **Step 8:** Commit both: `refactor(schwung): module host from melodee-move` and `refactor(schwung): module host comes from melodee-sample`.

### Task 2: Modules on the MPC

**Files:**
- Create: `mpc_device.{h,cpp}`, `private_view.{h,cpp}`, `tools/schwung_pack.py`, `tests/test_schwung_view.py`, `tests/schwung/view_tests.cpp`
- Modify: `src/main.cpp`, `Makefile`, `module_plugin.cpp`, `src/melodee/plugin/plugin_rack.cpp`, `src/melodee/plugin/plugin_files.cpp`, `src/melodee/melodee_app.cpp`

**Interfaces:**
- Consumes: `schwung::Device`, `use_device()`, `register_modules()`.
- Produces:

```cpp
namespace schwung {
constexpr const char* run_folder = "/run/melodee-schwung"; // MELODEE_SCHWUNG_RUN in tests
void use_mpc();                              // mpc_device.h: main.cpp, before the app
void set_card(const std::string& top);       // service thread, each time it changes; empty: no card or lent
std::string card_folder();                   // "<card>/Melodee/Schwung", empty without a card; any thread
// private_view.h. Before the first thread. `view` is what the process sees at `place`. False, with nothing changed, when it cannot.
bool show_at(const std::string& view, const std::string& place, std::string& why);
}
```

Decisions:
- The view is a folder in RAM whose `modules`, `presets` and so on are links to the card's folder, so it holds no reference to the card and lending works. `shared`, `shadow`, `host` link to the unpacked pack. `set_card()` points the links anew.
- `show_at()`: `unshare(CLONE_NEWNS)`, only when the mounts holding `/` and `/media` are shared (`/proc/self/mountinfo`), so cards still come and go. Then `/data` alone is made private and the view is bound over `/data/UserData/schwung` if that folder exists. If it does not, a tmpfs takes `/data`'s place in this namespace with each of its entries bound back in and `UserData/schwung` added; no folder is made on the real `/data`. Any failure leaves Melodee running without the view and says so in the log.
- RAM copies: every ELF file and script of the module is copied to `run_folder/stage/<n>/`, keeping its place, the rest linked to the card. `folder` is the card's own folder through `/data/UserData/schwung/modules/…`, or the RAM copy when the module holds a program of its own (an ELF that is not a library, or a file starting `#!`), as the card is `noexec`.
- `PluginFile::fixed_rate` is 44100 for a synth or effect. `plugin_rack.cpp::load()` passes a device kind `fixed_rate` in place of the device's rate, so `PluginRateBridge` converts.
- The picker shows **Schwung** at the top of the Plugins folder with Synths, Audio FX and MIDI FX in it, only while the card has a module of that kind. Project paths are kept relative to the card, as other plug-ins' are, so a card in another reader still opens.

- [ ] **Step 1:** `tests/test_schwung_view.py`, run as root in a container with `--cap-add SYS_ADMIN` (skipped with a reason where `unshare` is refused; say in the test how to run it). Cases: `test_existing_folder_is_untouched` (a file's bytes and mtime under the real place are the same after, and unseen inside), `test_missing_folder_is_not_made`, `test_new_files_in_data_reach_the_disk` (a file written to `/data/TempProjects` inside is there outside), `test_card_can_be_unmounted` (mount a loop or tmpfs card in `/media`, show the view, unmount from outside, gone inside too), `test_private_mounts_refused` (not shared: returns false, nothing changed).
- [ ] **Step 2:** Run it: fails to build. Implement `show_at()`. Run: passes.
- [ ] **Step 3:** In `host_tests.cpp`: `stage copies libraries and links data`, `a module with a program of its own is told the RAM copy`, `the copy goes when the module is closed`, `plays at 48 kHz at the right pitch` (the stand-in synth's 440 Hz measured through the rack within 1 %).
- [ ] **Step 4:** `tools/schwung_pack.py` packs `shared/`, `shadow/`, `host/` and the licence; the Makefile links it into the MPC binary as `support_pack.S` is, with a null symbol where a product leaves it out (melodee-move does). Unpacked to `run_folder/root` when the first page needs it.
- [ ] **Step 5:** Call `use_mpc()` and `show_at()` in `main.cpp` in `Mode::Run` before `MelodeeApp`, and `set_card()` from the service pass that finds the card. The rack test `a module replaced on the card while a track plays it loads again; one removed says Not on the card, and the track stays` goes into `tests/plugin_rack.cpp` or the tool that tests reloading now.
- [ ] **Step 6:** `./build.sh`, then melodee-move `./build.sh quick`. Expected: pass.
- [ ] **Step 7:** Commit: `feat(schwung): modules from the card play on the MPC`.

### Task 3: MIDI effects

**Files:**
- Create: `midi_fx.{h,cpp}`, `tests/schwung/fake_midi_fx/{midi_fx.c,module.json}` (an arpeggiator that holds a note over blocks and reads the clock)
- Modify: `schwung_api.h` (from Schwung's `midi_fx_api_v1.h`, notice kept), `module_host.{h,cpp}`, `module_plugin.cpp`, `src/melodee/plugin/plugin_rack.cpp`, `src/melodee/plugin/note_fx_files.*`

**Interfaces:**
- Consumes: the rack's MIDI FX slots (`docs/superpowers/specs/2026-12-13-midi-fx-design.md`), `NoteOutput`, `schwung::Device::modules_root`.
- Produces: `std::unique_ptr<juce::AudioPluginInstance> open_midi_fx(const ModuleInfo&, double rate, std::string& why);` and `PluginFile::note_fx = 1`, `instrument = 0` from the kind's `describe`.

Decisions: each block, notes in frame order through `process_midi()` (at most 16 out a call), then `tick(frames, rate, …)`; the sample rate is the device's, not 44.1 kHz. Clock, start, continue and stop bytes from the play head are sent as Schwung's chain host sends them, and the host's `get_bpm` and `get_clock_status` answer from the play head (read `src/modules/chain/dsp/chain_host.c` in the pinned checkout and follow it). Output goes through `NoteOutput`. `sends_notes` in `plugin_rack.cpp` becomes a question to the instance, not a list of types.

- [ ] **Step 1:** Tests in `host_tests.cpp` and the note-fx rack tests: a chord in gives the stand-in's notes out at their frames; every on has its off after bypass, removal, stop and an unload while a note is held; nothing is allocated in the block (the suite's allocation check); clips are byte-identical after playing; the MIDI FX picker lists the module and the plug-in picker does not offer it as an insert.
- [ ] **Step 2:** Run: fail. Implement. Run: pass.
- [ ] **Step 3:** `./build.sh`; melodee-move `./build.sh quick`. Commit: `feat(schwung): MIDI effects`.

### Task 10: Nothing of a module's reaches internal storage (done before Task 4)

**Files:**
- Modify: `src/melodee/schwung/{mpc_device,private_view}.*`, `src/main.cpp`, `tests/test_schwung_view.py`, `tests/schwung/{host_tests,view_tests}.cpp`

Why: Schwung's code and modules also name folders beside Schwung's own, such as `/data/UserData/UserLibrary` and `/data/UserData/breakbeat-samples`. Where `/data/UserData` exists, the view of `/data/UserData/schwung` alone lets a module write those on internal storage.

Decisions:
- The view is shown at `/data/UserData` as a whole, with `schwung` in it as it is now. What is really there is unseen in Melodee and stays as it is. `held_back()` checks this place.
- `<card>/Melodee/Schwung/UserData/` on the card holds what modules keep beside Schwung's folder: each entry there is linked into the view. `UserLibrary` and `breakbeat-samples` always lead there; the rest by what the card has.
- Melodee's own code uses nothing under `/data/UserData` on the MPC: check it, and say what was found.
- A name a module makes anew at the view's top lands in RAM and is gone at the next start. That is the safe side; it never reaches internal storage.

- [ ] **Step 1:** Tests, shown failing first: a program in the view that writes `/data/UserData/new/x`, `/data/UserData/UserLibrary/Samples/y` and `/data/UserData/schwung/z` leaves the real `/data/UserData` byte for byte and time for time as it was, with the folder there, missing, and with `schwung` missing in it; `y` is on the card; with the card away none of it is on internal storage.
- [ ] **Step 2:** Implement. View tests (SYS_ADMIN), host tests, `test_layout`, `./build.sh`, melodee-move `./build.sh quick`: pass.
- [ ] **Step 3:** Commit: `fix(schwung): nothing a module writes reaches internal storage`.

### Task 4: Catalog, versions and installing

**Files:**
- Create: `catalog.{h,cpp}`, `archive.{h,cpp}`, `installer.{h,cpp}`, `tests/schwung/manager_tests.cpp`, `tests/test_schwung_manager.py`, `tests/schwung/catalog/*.json` (cut from the real files to about ten modules)

**Interfaces:**
- Produces, namespace `schwung`:

```cpp
struct CatalogModule {
    std::string id, name, description, author, type, subcategory, repo, branch, asset, min_host, requires_text;
    std::vector<std::string> tags, needs; // needs: requires_modules
    std::string latest, published;        // release-metadata.json's, when it has them
};
struct Catalog { int version = 0; std::vector<CatalogModule> modules; std::string taxonomy_json; };
bool read_catalog(const std::string& json, const std::string& metadata_json, Catalog& out, std::string& why); // metadata may be empty or broken
struct Release { std::string version, url; };
bool read_release(const std::string& release_json, const CatalogModule& module, Release& out); // stable channel; the multi-module shape too
Release latest_asset(const CatalogModule& module); // releases/latest/download/<asset>
int compare_versions(const std::string& a, const std::string& b);
bool update_available(const std::string& installed, const std::string& installed_at, const CatalogModule& module); // module_channel.go updateAvailable()
enum class Support { Yes, MoveOnly, NotWorking };
Support support_of(const CatalogModule& module, std::string& why); // the short list of modules found not to work is in catalog.cpp, empty for now
const char* folder_of(const std::string& type); // "sound_generators", "audio_fx", "midi_fx"; null for others

struct Installed { std::string id, name, version, type, folder, installed_at; std::vector<std::string> needs; };
std::vector<Installed> installed_in(const std::string& modules_root);
// Needed modules first, each once. False with `why` naming what is missing or not for the MPC.
bool install_order(const Catalog&, const std::string& id, const std::vector<Installed>&, std::vector<std::string>& order, std::string& why);
std::vector<std::string> needing(const std::string& id, const std::vector<Installed>&); // installed modules that need it

struct UnpackLimits { uint64_t free_bytes = 0; const std::atomic<bool>* stop = nullptr; };
bool unpack(const std::string& archive, const std::string& into, const UnpackLimits&, std::string& why); // .tar.gz; ustar, pax and GNU long names
// Unpacks beside, checks module.json (id, type), keeps config.json and secrets/, sets the version, swaps. `id` empty: the archive's own.
bool install_archive(const std::string& archive, const std::string& modules_root, const std::string& id, const std::string& version, std::string& installed_id, std::string& why);
bool remove_module(const std::string& modules_root, const std::string& id, std::string& why);
void finish_interrupted(const std::string& modules_root); // at a card's arrival: half-made folders gone, an old version put back when the new one is not in place
}
```

Follow `module_channel.go`, `atomic_install.go` and `payload_paths.go` of the pinned Schwung for the rules; where they and this plan differ, this plan holds. Links inside the archive that stay in its folder become copies. Refused, with the entry's name in the reason: an absolute path, `..`, a link leading outside, a device or fifo, two names that are one on exFAT, a name exFAT cannot hold, more than the free space less 64 MB.

- [ ] **Step 1:** Catalog tests: both fixture files read; broken metadata still gives the catalog; unknown `catalog_version` 3 with the same shape reads; unknown subcategory kept as its slug; `tool` is `MoveOnly`; the multi-module `release.json`; `compare_versions("1.9.4","1.10.0") < 0`; `min_host_version` 1.11.0 refused with both versions in the reason; a loop in `requires_modules` ends; `update_available` against each case in Schwung's own Go tests for it.
- [ ] **Step 2:** Archive and installer tests, on a folder and, in the privileged container, a loop-mounted exFAT image where the kernel has it: each refusal above; a truncated archive; `config.json` and `secrets/` kept over an update; `module.json` gets the release's version and stays otherwise the same; a stop at each step of the swap (an environment hook for tests) followed by `finish_interrupted()` leaves one whole version; remove refuses an id with `/` or `..`.
- [ ] **Step 3:** Run: fail. Implement. Run `python3 -m unittest tests.test_schwung_manager -v` in `melodee-builder`: pass.
- [ ] **Step 4:** Commit: `feat(schwung): catalog, versions and safe installs`.

### Task 5: Fetching, and the manager's thread

**Files:**
- Create: `src/melodee/net/https.{h,cpp}`, `manager.{h,cpp}`, `tests/schwung/catalog_server.py`
- Modify: `manager_tests.cpp`, `test_schwung_manager.py`, `src/melodee/melodee_app.{h,cpp}`

**Interfaces:**
- Consumes: Task 4's functions, `card_folder()`.
- Produces:

```cpp
namespace melodee::net {
enum class FetchError { None, NoLibrary, NoNetwork, Certificate, Http, TooLarge, Stopped, Write, Other };
struct FetchResult { FetchError error = FetchError::None; int status = 0; std::string why; };
// The caller's thread. GET, redirects followed to https only, certificates always checked.
FetchResult fetch(const std::string& url, unsigned timeout_s, uint64_t most, const std::function<bool(const char*, size_t)>& take, const std::atomic<bool>& stop);
}
namespace schwung {
struct ManagerSources { std::string catalog, metadata, raw, github; }; // the four addresses; MELODEE_SCHWUNG_CATALOG and the like in tests
class Manager {
public:
    void start(); void stop();
    void set_card(const std::string& card_folder);             // service thread; empty: no card or lent, a running job ends
    void set_network(std::function<bool()> need);              // asks for the lease and says whether there is one (Task 6)
    bool refresh(); bool install(const std::string& id); bool remove(const std::string& id); bool update_all(); // queue, any thread; false: full
    bool install_file(const std::string& path);                // an uploaded archive, deleted afterwards
    std::string state_json();                                  // any thread, never waits for the network
    bool take_changed();                                       // modules changed: plug-ins look again
    bool busy_with_card() const;
};
}
```

Decisions: catalog and metadata kept 5 minutes; 15 s timeout for them, 120 s for a module, at most 8 MB and 1 GB; last good copies and the download in progress under `<card folder>/manager-cache/`. A failed fetch first tries the network hook, then once more. `state_json()` holds `catalog {live, at, error}`, `network {state, why}`, `card`, `job {id, step, done, total}`, `queue`, `last {id, ok, why}`, `host_version`, and for each module the catalog's fields with `installed`, `installed_version`, `update`, `support`, `why_not`, `needed_by`. Plain http is accepted only for an address set through the environment for tests.

- [ ] **Step 1:** `catalog_server.py` serves the fixtures, small real archives, redirects, a 404, a stall and a cut connection. Tests: live fetch; five minutes not fetched again, `refresh()` does; server gone: the saved copy with its age; no copy and no server: `network` says so; install with a dependency in order; `release.json` missing falls to the latest asset; a cut download leaves the old version and the reason; `set_card("")` during a download ends it within a second and nothing is written after; without a card an install is refused with the reason and nothing is fetched or written anywhere; a wrong certificate is refused (a self-signed local https server); `stop()` during a stall returns within two seconds.
- [ ] **Step 2:** Run: fail. Implement. Run: pass.
- [ ] **Step 3:** Start it in `melodee_app.cpp`, `set_card()` beside `schwung::set_card()`, `plugins.card_changed()` on `take_changed()`. Lending the card waits for `busy_with_card()` to clear, as it does for what else uses the card; if lending has no such wait, `set_card("")` comes first and returns only once the card is let go.
- [ ] **Step 4:** `./build.sh`. Commit: `feat(schwung): the catalog and modules are fetched by the MPC`.

### Task 6: The computer's internet

**Files:**
- Create: `src/melodee/net/usb_lease.{h,cpp}`, `tests/test_usb_lease.py`
- Modify: `src/melodee/web/mdns.{h,cpp}`, `tests/web_server.cpp`, `src/melodee/melodee_app.{h,cpp}`

**Interfaces:**
- Produces:

```cpp
namespace melodee::net {
enum class LeaseState { Off, NoCable, Asking, Held, None };
class UsbLease {
public:
    explicit UsbLease(std::string interface = "usb0");
    void start(); void stop();       // stop() takes away the address and route it added, nothing else
    bool need(unsigned wait_ms, const std::atomic<bool>& stop); // asks now; true once a lease with a router is held
    LeaseState state() const;
    std::string address() const;
    std::string dns() const;         // "a,b", of the lease held; empty none
};
}
namespace melodee::web {
struct OwnAddress { uint32_t address, mask; }; // network order
uint32_t address_for(uint32_t asker, const std::vector<OwnAddress>& own); // the one in the asker's range, else the first
}
```

Decisions: BusyBox `udhcpc` as a child in the foreground with a script of ours written to `/run/melodee-net/`; it adds the address beside the others, a default route with metric 2048, and writes down the DNS servers offered. Nothing system-wide is set for names: the MPC's `/etc/resolv.conf` names only connman's own proxy on localhost, which knows nothing of `usb0`, and `nsswitch.conf` has no `resolve`. Its libcurl is built with c-ares, so `fetch()` gives it the lease's servers (`CURLOPT_DNS_SERVERS`); a libcurl that answers "not built in" is left to its own lookup. An offer inside the MPC's own 192.168.155.0/28 is refused (its own server). On this kernel `rp_filter` is 2 and there is no default route, so nothing from a sharing computer reaches Melodee before there is a lease: it therefore also asks when the link comes up, and every 30 seconds while no computer answers in the MPC's own range (a UDP packet to each `usb0` entry of `/proc/net/arp`, then the entry read again). One quiet packet; nothing is asked while a computer answers there or a lease is held. mDNS announces the name again when the lease comes.

- [ ] **Step 1:** Pure tests in `tests/web_server.cpp`: `address_for` picks 192.168.2.5 for an asker at 192.168.2.1 and 192.168.155.1 for one at 192.168.155.3 and for an unknown range.
- [ ] **Step 2:** `tests/test_usb_lease.py`, two network namespaces joined by a veth pair, `udhcpd` or `dnsmasq` as the computer (installed in the test container, not the build image, if absent; skipped with a reason without the rights): lease held and the first address kept; offer in the own range refused; server started late is found within 40 s with nobody asking; no packet in 90 s while the other side answers at 192.168.155.3; `stop()` leaves addresses, routes and DNS as they were; link down and up asks again; the other side changing to 192.168.2.1 alone can open a TCP connection to the leased address.
- [ ] **Step 3:** Run: fail. Implement. Run: pass.
- [ ] **Step 4:** Wire `need()` into `Manager::set_network()`. `./build.sh`. Commit: `feat(net): the MPC uses the internet a computer shares over USB`.

### Task 7: The Modules tab

**Files:**
- Create: `src/melodee/web/schwung_routes.{h,cpp}`, `web/static/modules.html`, `modules.js`
- Modify: `web_app.{h,cpp}`, `web/static/{shell.html,app.css}`, `tools/web_bundle.py`, `tests/web_server.cpp` or the test that serves the whole page

**Interfaces:**
- Consumes: `schwung::Manager`.
- Produces: `GET /modules`; `GET /schwung/state`; `POST /schwung/refresh`, `/schwung/install?id=`, `/schwung/remove?id=`, `/schwung/update-all`, `/schwung/upload?name=` (body the archive). Posts answer 202, 400 for an id not in the catalog, 409 when the card is away or the queue is full. `void WebApp::use_manager(schwung::Manager* manager);` null: no tab and 404s (melodee-move, where Schwung has its own).

Decisions: as the spec's tab. The page asks for the state every second while a job runs, else every 10. Everything from the catalog is put in as text, never as HTML; links only to `https://github.com/<repo>`. Install, Remove and Update all need no confirmation except Remove. Without internet: how to share it on macOS, Windows and Linux, and **Try again**. Use the frontend-design skill; the look is app.css's.

- [ ] **Step 1:** Server tests: each route and refusal above; a module named `<img src=x onerror=…>` in the fixture comes back as JSON text; without a manager all are 404; a post without `X-Melodee` is 403.
- [ ] **Step 2:** Run: fail. Implement the routes. Run: pass.
- [ ] **Step 3:** Build the page. Check it in a browser against the stand-in server at 1280 and 390 wide, light and dark: live, stale with its age, no copy and no internet, installing with progress, Move only, needs `requires` files, refused removal, the `<img>` name shown as text, keyboard only.
- [ ] **Step 4:** `./build.sh`; melodee-move `./build.sh quick` (its page has no Modules tab). Commit: `feat(web): Modules tab with Schwung's catalog`.

### Task 8: Real modules

**Files:**
- Create: `tools/schwung_check.py`
- Modify: `catalog.cpp` (modules found not to work), whatever the checks show

- [ ] **Step 1:** `tools/schwung_check.py [--ids a,b] [--all]` installs modules from the real catalog through `Manager` into an ignored build folder in `melodee-builder`, opens each in a process of its own, plays a chord through it, draws its pages, and writes a table: loaded, sound or notes out, pages, late blocks, crash. Downloads are deleted after each module (the Mac has about 42 GB free).
- [ ] **Step 2:** Run it for at least six synths, six effects and all 14 MIDI effects, then `--all` if the first pass holds. A fault of the host is fixed with a test. A module that cannot work on the MPC goes into the short list with its reason.
- [ ] **Step 3:** On the MPC with a test build (`device.py start`): install through the tab with a proxy on the Mac; one module of each kind on a track in a new project; the page's picture read back (`device.py screenshot`); update and remove while it plays; card lent and taken back; `/data/UserData/schwung` listed before and after, byte for byte the same; 192.168.155.1, SSH and file sharing still answering; CPU and late blocks with Melodee's own counters. Kerem's projects are not opened or saved.
- [ ] **Step 4:** Commit what changed: `fix(schwung): …` each, and `test(schwung): check real modules from the catalog`.

### Task 9: Docs, licences, release

**Files:**
- Modify: `tools/make_release.py`, `tests/test_release.py`, `tests/test_notices.py`, `THIRD_PARTY.md`, `NOTICE` if it lists parts, `CHANGELOG.md`, `README.md`, `docs/MELODEE.md`, `docs/guide/plug-ins.md`, `docs/guide/projects-and-files.md`; melodee-move's `THIRD_PARTY.md` and docs; the spec where the build differs from it

- [ ] **Step 1:** Release test: the zip holds Schwung's and QuickJS's licences. Run: fails. Add them. Run: passes.
- [ ] **Step 2:** Guide: opening the tab, sharing internet on macOS, Windows and Linux, installing from a file, where modules and their files are, what is Move only, what to do when a module will not load. `docs/MELODEE.md`: routes, view, lease, files on the card.
- [ ] **Step 3:** `./build.sh`, melodee-move `./build.sh`. Commit: `docs: Schwung modules`.
