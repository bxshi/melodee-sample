// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/schwung/mpc_device.h"
#include "melodee/schwung/module_host.h"
#include "melodee/schwung/module_plugin.h"
#include "melodee/plugin/plugin_support.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <elf.h>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <vector>

// Schwung's screen code (shared/, shadow/, host/ and its licence), linked in by the build (schwung_pack.S); absent (a
// product that leaves it out, as melodee-move does), these are null.
extern "C" {
extern const unsigned char melodee_schwung_code[] __attribute__((weak));
extern const unsigned char melodee_schwung_code_end[] __attribute__((weak));
}

namespace schwung {
namespace fs = std::filesystem;

namespace {

std::string run() {
    const char* given = std::getenv("MELODEE_SCHWUNG_RUN");
    return given && *given ? given : run_folder;
}

std::mutex card_lock;
std::string card_top; // as set_card() last had it
std::string view_place = schwung_folder; // where the view must be shown (set_view_place(): the tests')

std::string modules_root() {
    const std::string folder = card_folder();
    return folder.empty() ? folder : folder + "/modules";
}

// ---------------------------------------------------------------- Schwung's code

// Unpacked the first time it is wanted (a module's pages, a module loaded): run/root, whole or not at all. Empty with
// no pack, or one that would not unpack (said in the log).
std::string code_root() {
    static std::once_flag once;
    static std::string root;
    std::call_once(once, [] {
        if (!melodee_schwung_code || !melodee_schwung_code_end) return;
        const fs::path into = fs::path(run()) / "root", part = fs::path(run()) / "root.part";
        std::error_code e;
        fs::remove_all(part, e);
        fs::remove_all(into, e);
        bool ok = melodee::unpack_files(melodee_schwung_code, melodee_schwung_code_end, part.string());
        if (ok) fs::rename(part, into, e);
        if (ok && !e) { root = into.string(); return; }
        fs::remove_all(part, e);
        std::fprintf(stderr, "schwung: its screen code would not unpack into %s\n", into.c_str());
    });
    return root;
}

// ---------------------------------------------------------------- a module's copy in RAM

enum class Made { Data, Library, Program };

// What a file is, by its first bytes: a script ("#!"), an ELF program (ET_EXEC, or ET_DYN with an interpreter: a
// PIE), another ELF file (a library), or data.
Made made_of(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    unsigned char head[sizeof(Elf64_Ehdr)] {};
    in.read(reinterpret_cast<char*>(head), sizeof(head));
    const auto got = size_t(in.gcount());
    in.clear();
    if (got >= 2 && head[0] == '#' && head[1] == '!') return Made::Program;
    if (got < sizeof(Elf32_Ehdr) || std::memcmp(head, ELFMAG, SELFMAG) != 0) return Made::Data;
    uint64_t table = 0;
    unsigned size = 0, count = 0, type = 0;
    if (head[EI_CLASS] == ELFCLASS64 && got >= sizeof(Elf64_Ehdr)) {
        Elf64_Ehdr h;
        std::memcpy(&h, head, sizeof(h));
        type = h.e_type; table = h.e_phoff; size = h.e_phentsize; count = h.e_phnum;
    } else {
        Elf32_Ehdr h;
        std::memcpy(&h, head, sizeof(h));
        type = h.e_type; table = h.e_phoff; size = h.e_phentsize; count = h.e_phnum;
    }
    if (type == ET_EXEC) return Made::Program;
    if (type != ET_DYN) return Made::Library;
    for (unsigned n = 0; n < count && n < 256; ++n) { // p_type is each program header's first word in both classes
        uint32_t kind = 0;
        in.seekg(std::streamoff(table + uint64_t(n) * size));
        if (!in.read(reinterpret_cast<char*>(&kind), sizeof(kind))) break;
        if (kind == PT_INTERP) return Made::Program;
    }
    return Made::Library;
}

// One build of a module laid out in RAM. A build is its folder with each copied file's place, size and time: a new
// one copied onto the card is a new build, in a folder of its own, so dlopen() is given a path it has not opened and
// loads it, never the build still open. The same build again (a second track, or the module opened again) is given
// the same path, which dlopen() finds open: its code is never mapped twice. The folder goes once nothing is loaded from
// it; the code mapped from it stays in RAM while Melodee runs, as the library is never closed.
struct Staged {
    std::string key;
    unsigned number = 0; // its folder: run/stage/<number>
    unsigned users = 0;  // modules loaded from it now
    std::string library; // what dlopen() is given
};
std::mutex stage_lock;
std::vector<Staged> builds; // every build staged since Melodee started: a few
unsigned build_count = 0;

fs::path stage_folder(unsigned number) { return fs::path(run()) / "stage" / std::to_string(number); }

// The module's folder `from` laid out at `to`: each file of `copied` copied, the folders holding them made, and
// everything else a link to the card (a folder holding nothing copied linked whole).
bool lay_out(const fs::path& from, const fs::path& to, const std::set<fs::path>& copied, const std::set<fs::path>& holding,
             std::string& why) {
    std::error_code e;
    fs::create_directories(to, e);
    for (auto it = fs::recursive_directory_iterator(from, e); !e && it != fs::recursive_directory_iterator(); it.increment(e)) {
        const fs::path inside = it->path().lexically_relative(from), here = to / inside;
        if (!it->is_symlink(e) && it->is_directory(e) && holding.count(inside)) fs::create_directory(here, e);
        else if (copied.count(inside)) {
            fs::copy_file(it->path(), here, fs::copy_options::overwrite_existing, e);
            if (!e) fs::permissions(here, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec, e);
        } else {
            if (it->is_directory(e)) it.disable_recursion_pending();
            fs::create_symlink(it->path(), here, e);
        }
        if (e) { why = "Could not copy it into RAM: " + e.message(); return false; }
    }
    if (e) why = "Could not read its folder: " + e.message();
    return !e;
}

// Whether what is at the view's place now is the view (show_at() showed it there, and nothing has covered it since),
// looked at each time rather than taken from show_at()'s answer.
bool view_shown() {
    std::string place;
    {
        std::lock_guard<std::mutex> held(card_lock);
        place = view_place;
    }
    std::error_code e;
    return fs::equivalent(place, view_folder(), e);
}

// Device::held_back: no module's library is opened unless the view is shown where modules name Schwung's folder. Not
// shown, what a module's own code writes there would reach internal storage (on some MPCs another app's folder).
std::string held_back() { return view_shown() ? std::string() : "Schwung's folder is not set up"; }

// What a module running no program of its own is told is its folder: its folder on the card as Schwung names it
// (schwung_folder/modules/<kind>/<id>, through the view), so the paths it makes are a Schwung module's; else where it
// is.
std::string told_folder(const ModuleInfo& info) {
    const std::string root = modules_root();
    const fs::path inside = fs::path(info.dir).lexically_relative(root);
    if (root.empty() || inside.empty() || *inside.begin() == ".." || !view_shown()) return info.dir;
    std::lock_guard<std::mutex> held(card_lock);
    return (fs::path(view_place) / "modules" / inside).string();
}

bool stage(const ModuleInfo& info, std::string& library, std::string& folder, std::string& why) {
    code_root(); // there before the module may read it through the view
    const fs::path from = info.dir, dsp = fs::path(info.dsp).lexically_relative(from);
    if (from.empty() || dsp.empty() || *dsp.begin() == "..") { why = "Its library is not in its folder"; return false; }
    // Every ELF file and script copied (the card is noexec), by its place in the folder.
    std::set<fs::path> copied, holding;
    std::string key = info.dir;
    bool program = false;
    uintmax_t bytes = 0;
    std::error_code e;
    for (auto it = fs::recursive_directory_iterator(from, e); !e && it != fs::recursive_directory_iterator(); it.increment(e)) {
        if (it->is_symlink(e) || !it->is_regular_file(e)) continue;
        const Made made = made_of(it->path());
        if (made == Made::Data) continue;
        const fs::path inside = it->path().lexically_relative(from);
        const uintmax_t size = it->file_size(e);
        const auto time = it->last_write_time(e).time_since_epoch().count();
        copied.insert(inside);
        for (fs::path up = inside.parent_path(); !up.empty(); up = up.parent_path()) holding.insert(up);
        program = program || made == Made::Program;
        bytes += size;
        key += "\n" + inside.string() + " " + std::to_string(size) + " " + std::to_string(time);
    }
    if (e) { why = "Could not read its folder: " + e.message(); return false; }

    std::lock_guard<std::mutex> held(stage_lock);
    Staged* build = nullptr;
    for (auto& b : builds) if (b.key == key) build = &b;
    if (!build) {
        builds.push_back({key, ++build_count, 0, {}});
        build = &builds.back();
    }
    const fs::path to = stage_folder(build->number);
    if (build->users == 0) { // laid out (again: the same build at the same place)
        const auto room = fs::space(run(), e);
        if (!e && room.available < bytes + (16u << 20)) { why = "Not enough memory for it"; return false; }
        fs::remove_all(to, e);
        if (!lay_out(from, to, copied, holding, why)) { fs::remove_all(to, e); return false; }
    }
    ++build->users;
    build->library = (to / dsp).string();
    library = build->library;
    folder = program ? to.string() : told_folder(info);
    return true;
}

void unstage(const std::string& library) {
    std::lock_guard<std::mutex> held(stage_lock);
    for (auto& b : builds)
        if (b.library == library && b.users > 0) {
            std::error_code e;
            if (--b.users == 0) fs::remove_all(stage_folder(b.number), e); // its code stays mapped
            return;
        }
}

// ---------------------------------------------------------------- the view

bool code_link(const std::string& name) { return name == "shared" || name == "shadow" || name == "host"; }

// `at` made a link to `to` in one step (a module reading through it meanwhile finds the old link or the new one).
void link(const fs::path& at, const fs::path& to) {
    std::error_code e;
    if (fs::read_symlink(at, e) == to) return;
    const fs::path part = at.string() + ".new";
    fs::remove(part, e);
    fs::create_symlink(to, part, e);
    if (!e) fs::rename(part, at, e);
    if (e) {
        std::fprintf(stderr, "schwung: no link %s: %s\n", at.c_str(), e.message().c_str());
        fs::remove(part, e);
    }
}

} // namespace

std::string view_folder() { return run() + "/view"; }

std::string card_folder() {
    std::lock_guard<std::mutex> held(card_lock);
    return card_top.empty() ? std::string() : card_top + "/Melodee/Schwung";
}

void set_card(const std::string& top) {
    if (device().stage != stage) return; // another device's modules
    {
        std::lock_guard<std::mutex> held(card_lock);
        if (top == card_top) return;
        card_top = top;
    }
    const fs::path view = view_folder(), folder = top.empty() ? fs::path() : fs::path(top) / "Melodee" / "Schwung";
    std::error_code e;
    std::set<std::string> linked;
    if (!top.empty()) {
        // Where the manager puts modules and modules their presets, there to link to.
        fs::create_directories(folder / "modules", e);
        fs::create_directories(folder / "presets", e);
        // (Error codes throughout: the card may go while it is read, and the service thread must not throw.)
        for (auto it = fs::directory_iterator(folder, e); !e && it != fs::directory_iterator(); it.increment(e)) {
            const std::string name = it->path().filename().string();
            if (name.empty() || name[0] == '.' || code_link(name)) continue;
            link(view / name, it->path());
            linked.insert(name);
        }
    }
    std::vector<fs::path> gone; // links to a card no longer there
    for (auto it = fs::directory_iterator(view, e); !e && it != fs::directory_iterator(); it.increment(e)) {
        const std::string name = it->path().filename().string();
        std::error_code kind;
        if (it->is_symlink(kind) && !code_link(name) && !linked.count(name)) gone.push_back(it->path());
    }
    for (const auto& path : gone) fs::remove(path, e);
}

void set_view_place(const std::string& place) {
    std::lock_guard<std::mutex> held(card_lock);
    view_place = place;
}

Device mpc_device() {
    Device d;
    d.tag = "SCHWUNG";
    d.data_root = view_folder;
    d.modules_root = modules_root;
    d.code_root = code_root;
    d.held_back = held_back;
    d.stage = stage;
    d.unstage = unstage;
    d.midi_fx = true; // a track's MIDI FX slots take its MIDI effects
    return d;
}

bool use_mpc() {
    // The MPC's own build alone: the one that carries Schwung's code for it (Melodee's Makefile links the pack in;
    // melodee-move's and the Brick's builds do not). Another product's device, given first, stays.
    if (device_given() || !melodee_schwung_code || !melodee_schwung_code_end) return false;
    use_device(mpc_device());
    register_modules();
    // The view, empty of the card until set_card(). Copies left by an earlier run go: nothing maps them now.
    std::error_code e;
    fs::remove_all(fs::path(run()) / "stage", e);
    const fs::path view = view_folder();
    fs::create_directories(view, e);
    if (e) std::fprintf(stderr, "schwung: no folder %s: %s\n", view.c_str(), e.message().c_str());
    for (const char* name : {"shared", "shadow", "host"}) link(view / name, fs::path(run()) / "root" / name);
    return true;
}

} // namespace schwung
