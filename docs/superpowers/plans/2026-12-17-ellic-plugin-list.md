# Ellic Studio's Plug-in List Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Plug-ins from ellicstudio.com found, installed, loaded, updated and removed on the MPC itself, and on melodee.local.

**Architecture:** The site serves a signed list naming each release zip and its SHA-256. In Melodee a `store::Store` with its own thread fetches it, installs zips on the card and gives its state as `schwung::ManagerState`, so GET MORE's page and words serve both catalogs.

**Tech Stack:** C++17, JUCE (JSON, zip), libcurl through `melodee::net::fetch()`, the MPC's `openssl` (as `base/install/sd-update.sh` uses it), Node 24, Python unittest, Docker (linux/arm64) for device builds.

**Spec:** `docs/superpowers/specs/2026-12-17-ellic-plugin-list-design.md`

## Global Constraints

- Everything on the card, nothing on internal storage. `/run` may hold the public key and the list while its signature is checked.
- The audio thread is not touched. Nothing loads by itself.
- A list whose signature does not verify, or whose `serial` is lower than the one held, is not used.
- The signing key never leaves Kerem's Mac and is never in a repository.
- How Schwung's modules install does not change; `test_get_more.py` and `test_schwung_manager.py` pass unchanged.
- New files start with the SPDX line and `// Copyright (C) 2026 Kerem Kilic (Ellic Studio)`; warning-free under `-Wall -Wextra -Werror`.
- Commits: on `main`, Conventional Commits, subject line only, no trailers, files staged by name. Another session works in this checkout: never stage its files. Nothing is pushed or deployed without Kerem's yes.
- No Docker run without Kerem's yes; host tests with the Mac's `c++` first.
- User text: short, plain, no "AI" phrasing.

## Review Focus

1. The card pulled or lent between the two renames of an update: at the next card the old version is back, or the new one is whole. (Task 3)
2. A plug-in copied by hand, directly in `Melodee/Plugins` where the list says `GreasyCratez/...`: shown as installed, updated where it is, no second copy. (Task 3)
3. A plug-in updated or removed while a track plays it: the song plays on, no crash, the project keeps the slot. (Task 6)
4. GitHub answers with another file than the list names (a release replaced): refused, saying so, the old version untouched. (Task 4)
5. A card nearly full: refused before the old version is touched. (Task 3)

## Files

| File | What it holds |
|---|---|
| site `scripts/plugin-list.mjs` | Makes and signs the list |
| site `src/data/plugin-list/plugins.json`, `.sig` | The signed list, committed; copied to the volume by the release job |
| `src/melodee/store/list.{h,cpp}` | Reading the list, its signature, versions |
| `src/melodee/store/plugin_installer.{h,cpp}` | Install, swap, finish after a cut, remove, what is on the card |
| `src/melodee/store/store.{h,cpp}` | The thread, its queue and state |
| `src/melodee/store_check.cpp` | `--melodee-store`: the shell driven through the list |
| `tests/store/{list,installer}_tests.cpp`, `tests/test_store.py` | Tests |

---

### Task 1: The signed list (site)

**Files:** create `scripts/plugin-list.mjs`, `src/data/plugin-list/`, `tests/plugin-list.test.ts`; modify `scripts/sync-releases.mjs`, `docs/DEPLOY.md`, `package.json` (`"plugins:list"`).

**Interfaces — produces** `/releases/list/plugins.json` and `.sig`:

```json
{ "format": 1, "serial": 1, "panels": { "url": "", "sha256": "", "size": 0 },
  "entries": [ { "id": "melodee-poly", "name": "Melodee Poly", "about": "Polysynth", "author": "Ellic Studio",
    "type": "instrument", "group": "", "version": "1.0.0", "licence": "AGPL-3.0-only", "url": "https://github.com/…",
    "sha256": "", "size": 0, "card": 0, "folder": "Ellic Studio - VST - Melodee Poly", "pack": false, "keep": [],
    "needs": "", "library": { "path": "", "size": 0, "sha256": "" }, "panel": "" } ] }
```

`folder` and `library.path` are below `Melodee/Plugins`; `panel` is a folder of the panels' zip, empty for none.

- [ ] **Step 1:** Failing tests of `buildList(plugins, effects, panels, zips)`: `folder` equals `pluginLayout()`'s (below `GreasyCratez/` for effects); `library` is the largest `.so` or `.clap` in the layout; `type` comes from the entry's `kind` (`Instrument…` → `instrument`, else `effect`); `melodee-sample-engines` has `pack: true`; an entry without a zip is left out; a zip with another SHA-256 throws.
- [ ] **Step 2:** `pnpm test`: fails, no such module. Implement `buildList()`, reusing `pluginLayout`, `inFolder` and `panelOf`.
- [ ] **Step 3:** The command: zips from `--from DIR`, else downloaded to ignored `.cache/plugin-zips/`; `serial` is the committed list's plus one when its content changed; signs with `--key PATH` through OpenSSL 3 and verifies with the public key `sync-releases.mjs` holds before writing.
- [ ] **Step 4:** `sync-releases.mjs --plugins` copies both files to `DIR/list/` after verifying them; test that a list with one byte changed is not copied.
- [ ] **Step 5:** `pnpm test` passes; make the real list: 7 + 77 entries. Commit `feat: a signed plug-in list for Melodee on the MPC`. Not pushed.

### Task 2: Reading the list (Melodee)

**Files:** create `src/melodee/store/list.{h,cpp}`, `tests/store/list_tests.cpp`, `tests/test_store.py`.

**Interfaces — produces**, namespace `store`:

```cpp
struct Library { std::string path, sha256; uint64_t size = 0; };
struct Entry {
    std::string id, name, about, author, type, group, version, licence, url, sha256, folder, needs, panel;
    uint64_t size = 0, card = 0;
    bool pack = false;
    std::vector<std::string> keep;
    Library library;
};
struct List { int64_t serial = 0; std::vector<Entry> entries; struct { std::string url, sha256; uint64_t size = 0; } panels; };
bool read_list(const std::string& json, List& out, std::string& why);
bool signature_ok(const std::string& json, const std::string& signature, const char* key_pem, const std::string& run_folder);
```

- [ ] **Step 1:** Failing tests: the real list reads to 84 entries; `format` 2 is refused with `why` "Update Melodee to see this list"; an entry is left out when its `folder`, `library.path`, `keep` or `panel` is absolute, has `..`, or a name exFAT cannot hold, when its `url` is not `https://github.com/`, or its `sha256` is not 64 hex digits; a list over 4096 entries is cut there; broken JSON is refused.
- [ ] **Step 2:** Failing signature tests with a key made by the test: good, one byte changed, another key, an empty signature, no `openssl` on the path (false, never true).
- [ ] **Step 3:** Implement. `signature_ok()` runs `openssl pkeyutl -verify -pubin -rawin` by `posix_spawnp`, as `sd-update.sh` does; only exit status 0 is true.
- [ ] **Step 4:** `python3 -m unittest tests.test_store -v` passes on the Mac. Commit `feat(store): read the signed plug-in list`.

### Task 3: Installing a plug-in folder

**Files:** create `src/melodee/store/plugin_installer.{h,cpp}`, `tests/store/installer_tests.cpp`.

**Interfaces — consumes** Task 2's `Entry`. **Produces:**

```cpp
enum class OnCard : uint8_t { Absent, Same, Other }; // Other: there, not this version's library
struct Placed { OnCard state = OnCard::Absent; std::string folder; }; // absolute
Placed placed(const std::string& card, const Entry& entry);
// The zip's layout as plugin_files.cpp unzip_plugins() has it. `panels`: the panels' zip, empty for none.
bool install_plugin(const std::string& card, const Entry& entry, const std::string& zip, const std::string& panels,
                    const std::atomic<bool>& stop, std::string& why);
bool remove_plugin(const std::string& card, const Entry& entry, std::string& why);
void finish_interrupted(const std::string& card);
```

Work goes on in `Melodee/Plugins/.melodee-store/` (hidden: the picker passes it by): `new/<id>`, `old/<id>`, and `<id>.json` naming the destination, written before the first rename.

- [ ] **Step 1:** Failing tests: install; update keeps `keep` folders' files and drops the old version's others; a copy at `Melodee/Plugins/<last part of folder>` is found by `placed()` and updated there (Review Focus 2); panel placed in `Melodee/Plugin Screens/<panel>`; remove takes the panel too; `keep` folders with files in them stay after a removal.
- [ ] **Step 2:** Failing tests of refusal, the old version untouched after each: a zip entry with `..`, an absolute path or a link; a name exFAT cannot hold; a zip without `library.path`; less room than `entry.card` + 64 MiB (Review Focus 5); `stop` set while unpacking.
- [ ] **Step 3:** Failing test of a cut: `MELODEE_STORE_CUT=<step>` for `unpacked`, `kept`, `noted`, `aside`, `placed`, `panel`, `dropped`. After each, `finish_interrupted()` leaves one whole version in place, the user's `keep` files there, and no `.melodee-store` (Review Focus 1).
- [ ] **Step 4:** Implement, running `syncfs()` before each rename relies on what was written. Tests pass on the Mac. Commit `feat(store): install, update and remove a plug-in folder`.

### Task 4: The store

**Files:** create `src/melodee/store/store.{h,cpp}`; modify `tests/test_store.py`, `src/melodee/melodee_app.{h,cpp}`.

**Interfaces — produces** `store::Store` with `schwung::Manager`'s names and meaning: `start`, `stop`, `running`, `set_card`, `release_card`, `set_network`, `refresh`, `install(id)`, `remove(id)`, `update_all`, `state()` → `schwung::ManagerState`, `take_changed`. In its `ModuleState`s: `type` is `sound_generator` or `audio_fx`, `subcategory` the group, `folder` the copy on the card, `latest` the list's version, `installed_version` the list's where `placed()` is `Same`, else empty, `update` true where it is `Other`.

- [ ] **Step 1:** Failing tests against a stand-in https server (`tests/schwung/catalog_server.py`'s certificates): list fetched and cached in `Melodee/Cache/plugin-list/`; offline, the cached list; a bad signature keeps the cached one and says "The list could not be checked"; a lower `serial` is refused; install with progress; a zip with another SHA-256 refused with "Not the file the list names" and nothing changed (Review Focus 4); `needs` installed first; `release_card()` lets go within 10 s in a download.
- [ ] **Step 2:** Implement: one thread, one job at a time, 16 queued at most, list kept 5 minutes. The panels' zip is kept in the cache folder while its SHA-256 is the list's.
- [ ] **Step 3:** In `MelodeeApp`, start it beside `modules` in `modules_service()`, with the same lease; `modules_let_go()` waits for both; `take_changed()` of either calls `plugins.card_changed()`.
- [ ] **Step 4:** Tests pass. Commit `feat(store): fetch and install plug-ins from Ellic Studio's list`.

### Task 5: Get more in the Plugins list

**Files:** modify `src/melodee/plugin/{plugin_files.h,plugin_rack.h,plugin_rack.cpp}`, `src/melodee/shell/{context.h,shell.h,module_jobs.cpp,module_list.h,module_list.cpp,plugin_jobs.cpp,job_pill.cpp,ui_state.h}`, `src/melodee/pages/modules_page.cpp`, `src/melodee/melodee_app.cpp`; create `src/melodee/store_check.cpp`.

**Interfaces:** `PluginFile::store` (the main list's row, beside `more`); `UiState::modules_source` (`uint8_t`: 0 Schwung, 1 Ellic Studio) and `modules_group` (`uint8_t`: 0 the top, 1 GreasyCratez); `Context::store` (`store::Store*`) and `store_view`; `module_rows(state, kind, group)`, the groups' rows told apart by `ModuleState::subcategory`.

- [ ] **Step 1:** Failing check `--melodee-store`, on `get_more_check.cpp`'s pattern: the row is last in the main list for an instrument and an effect, absent for a MIDI FX slot and where there is no store; instruments list 6 and effects list Neural Amp Modeler and the GreasyCratez folder, with the test's own list; Push on the folder lists its effects, B1 goes back to the folder's row; B3 installs, then LOAD puts it in the slot; on a pack LOAD opens its folder in the picker; UPDATE; B2 asks, then removes; Schwung's Get more still lists only Schwung's.
- [ ] **Step 2:** Implement. One Get more row where there is no card, not two. Words that say "module" say "plug-in" for this source.
- [ ] **Step 3:** The check, `test_get_more.py` and `test_layout.py` pass. Draw the page to PNG and look at it: nothing under 11 px, no text cut. Commit `feat(store): Get more plug-ins in the plug-in picker`.

### Task 6: melodee.local, documents and the MPC

**Files:** modify `src/melodee/web/{schwung_routes.h,schwung_routes.cpp,web_app.h}`, `web/static/{modules.html,modules.js}`, `tests/test_web_server.py`, `docs/MELODEE.md`, `docs/guide/plug-ins.md`, `CHANGELOG.md`.

**Interfaces:** `GET /store/state`, `POST /store/{refresh,install,remove,update-all}`, answering as `/schwung/…` does.

- [ ] **Step 1:** Failing route tests: the state; 202 queued; 400 for an unknown id; 409 without a card; a post without `X-Melodee` refused.
- [ ] **Step 2:** The tab gets a switch, **Ellic Studio** and **Schwung**, first one first; file upload and settings stay with Schwung.
- [ ] **Step 3:** Guide: "Get more plug-ins", for the MPC and the browser, under the plug-ins page's install section. Changelog line. Commit `feat(store): Ellic Studio's plug-ins on melodee.local`.
- [ ] **Step 4:** With Kerem's yes for the Docker build and for putting the list online: full `./build.sh`, then on the MPC install, load, update and remove one instrument, one GreasyCratez effect with its panel, and the pack; update and remove one while a track plays it (Review Focus 3). Delete what the check left on the card.
