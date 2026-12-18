// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/schwung/mpc_device.h"
#include "melodee/schwung/module_host.h"
#include "melodee/schwung/module_plugin.h"
#include "melodee/schwung/private_view.h"
#include "melodee/schwung/data_guard.h"
#include "melodee/plugin/plugin_support.h"
#include <algorithm>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <elf.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <set>
#include <string>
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

// user_data_alias(): MELODEE_SCHWUNG_ALIAS in the tests, if it is as long as user_data_at.
std::string alias_given() {
    const char* given = std::getenv("MELODEE_SCHWUNG_ALIAS");
    const std::string alias = given && *given ? given : user_data_alias_at;
    return alias.size() == std::char_traits<char>::length(user_data_at) ? alias : user_data_alias_at;
}

std::mutex card_lock;
std::string card_top; // as set_card() last had it
bool card_whole = false; // its folders read whole by show_card(): the same card again is not laid out again

std::string folder_on(const std::string& top) { return top.empty() ? top : top + "/Melodee/Schwung"; }

// Where Schwung's code is unpacked (code_root()), there or not yet: the view's links to it.
std::string code_place() { return (fs::path(run()) / "root").string(); }

std::string modules_root() {
    const std::string folder = card_folder();
    return folder.empty() ? folder : folder + "/modules";
}

// Schwung's folder in the view, what modules name schwung_folder (Device::data_root).
std::string data_root() { return (fs::path(view_folder()) / fs::path(schwung_folder).filename()).string(); }

// ---------------------------------------------------------------- Schwung's code

// Unpacked the first time it is wanted (a module's pages, a module loaded): run/root, whole or not at all. Empty with
// no pack, or one that would not unpack (said in the log).
std::string code_root() {
    static std::once_flag once;
    static std::string root;
    std::call_once(once, [] {
        if (!melodee_schwung_code || !melodee_schwung_code_end) return;
        const fs::path into = code_place(), part = code_place() + ".part";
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

// The libraries an ELF file names for its loader (DT_NEEDED), as they are written there (a file name: libfoo.so.1).
template <class Ehdr, class Shdr, class Dyn>
void needed_of(std::ifstream& in, std::set<std::string>& out) {
    Ehdr h {};
    in.seekg(0);
    if (!in.read(reinterpret_cast<char*>(&h), sizeof h) || h.e_shentsize != sizeof(Shdr) || h.e_shnum == 0 || h.e_shnum > 4096) return;
    std::vector<Shdr> sections(h.e_shnum);
    in.seekg(std::streamoff(h.e_shoff));
    if (!in.read(reinterpret_cast<char*>(sections.data()), std::streamsize(sections.size() * sizeof(Shdr)))) return;
    for (const auto& dynamic : sections) {
        if (dynamic.sh_type != SHT_DYNAMIC || dynamic.sh_link >= sections.size() || dynamic.sh_size > (1u << 20)) continue;
        const auto& strings = sections[dynamic.sh_link];
        if (strings.sh_size > (16u << 20)) continue;
        std::vector<Dyn> entries(dynamic.sh_size / sizeof(Dyn));
        std::string text(strings.sh_size, '\0');
        in.clear();
        in.seekg(std::streamoff(dynamic.sh_offset));
        if (!in.read(reinterpret_cast<char*>(entries.data()), std::streamsize(entries.size() * sizeof(Dyn)))) continue;
        in.seekg(std::streamoff(strings.sh_offset));
        if (!in.read(text.data(), std::streamsize(text.size()))) continue;
        for (const auto& entry : entries)
            if (entry.d_tag == DT_NEEDED && entry.d_un.d_val < text.size()) out.insert(text.c_str() + entry.d_un.d_val);
    }
}
void needed_of(const fs::path& file, std::set<std::string>& out) {
    std::ifstream in(file, std::ios::binary);
    unsigned char ident[EI_NIDENT] {};
    if (!in.read(reinterpret_cast<char*>(ident), sizeof ident) || std::memcmp(ident, ELFMAG, SELFMAG) != 0) return;
    if (ident[EI_CLASS] == ELFCLASS64) needed_of<Elf64_Ehdr, Elf64_Shdr, Elf64_Dyn>(in, out);
    else needed_of<Elf32_Ehdr, Elf32_Shdr, Elf32_Dyn>(in, out);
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

// What a module running no program of its own is told is its folder: its folder on the card as Schwung names it
// (schwung_folder/modules/<kind>/<id> as user_data_alias() has it, through the view), so the paths it makes are a Schwung module's; else where it
// is.
std::string told_folder(const ModuleInfo& info) {
    const std::string root = modules_root();
    const fs::path inside = fs::path(info.dir).lexically_relative(root);
    if (root.empty() || inside.empty() || *inside.begin() == "..") return info.dir;
    return (fs::path(user_data_alias()) / fs::path(schwung_folder).filename() / "modules" / inside).string();
}

// A module's code read as text by what runs it (Python, JavaScript, Lua, shell; its data files, which a module may write
// back, are left on the card): copied and rewritten (alias_in()) where it names /data/UserData. 8 MB at the most.
bool names_user_data(const fs::path& file) {
    static const std::set<std::string> code {".py", ".js", ".mjs", ".lua", ".sh"};
    std::error_code e;
    if (!code.count(file.extension().string()) || fs::file_size(file, e) > (uintmax_t(8) << 20) || e) return false;
    std::ifstream in(file, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return text.find(user_data_at) != std::string::npos;
}

// The copy at `file` with each /data/UserData in it made user_data_alias() (alias_user_data()), written in place;
// false: it could not be read or written.
bool alias_in(const fs::path& file) {
    std::string bytes;
    {
        std::ifstream in(file, std::ios::binary);
        if (!in) return false;
        bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    if (!alias_user_data(bytes)) return true;
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), std::streamsize(bytes.size()));
    return bool(out);
}

bool stage(const ModuleInfo& info, std::string& library, std::string& folder, std::string& why) {
    code_root(); // there before the module may read it through the view
    // Modules start programs and talk to them through pipes (Webstream's yt-dlp daemon, Radio Garden's ffmpeg): one
    // that ended leaves its pipe with no reader, and a module's write to it would end Melodee by SIGPIPE. From the
    // first module opened, such a write fails (EPIPE) instead, as it does for Melodee's own sockets.
    std::signal(SIGPIPE, SIG_IGN);
    const fs::path from = info.dir, dsp = fs::path(info.dsp).lexically_relative(from);
    if (from.empty() || dsp.empty() || *dsp.begin() == "..") { why = "Its library is not in its folder"; return false; }
    // The card's folders a module wants (presets, its data's folders, UserLibrary and the others beside Schwung's
    // folder: private_view.h), made now that one is loaded from it, so a module's own mkdir -p through the view reaches the card. A card with no
    // module gets none.
    const std::string card = card_folder();
    const fs::path in_modules = from.lexically_relative(fs::path(card) / "modules");
    std::error_code made;
    if (!card.empty() && !in_modules.empty() && *in_modules.begin() != ".." && !make_card_folders(card, made))
        std::fprintf(stderr, "schwung: no folders for modules in %s: %s\n", card.c_str(), made.message().c_str());
    // Every ELF file and script copied (the card is noexec), by its place in the folder.
    std::set<fs::path> copied, holding;
    std::set<std::string> needed, libraries; // the libraries named for the loader; the module's own, but its dsp
    std::string key = info.dir;
    bool program = false;
    uintmax_t bytes = 0;
    std::error_code e;
    for (auto it = fs::recursive_directory_iterator(from, e); !e && it != fs::recursive_directory_iterator(); it.increment(e)) {
        if (it->is_symlink(e) || !it->is_regular_file(e)) continue;
        const Made made = made_of(it->path());
        if (made == Made::Data && !names_user_data(it->path())) continue;
        const fs::path inside = it->path().lexically_relative(from);
        const uintmax_t size = it->file_size(e);
        const auto time = it->last_write_time(e).time_since_epoch().count();
        copied.insert(inside);
        for (fs::path up = inside.parent_path(); !up.empty(); up = up.parent_path()) holding.insert(up);
        program = program || made == Made::Program;
        needed_of(it->path(), needed);
        if (made == Made::Library && inside != dsp) libraries.insert(inside.filename().string());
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
        if (!fits_in_memory(run(), bytes)) {
            why = "Not enough memory for it";
            return false;
        }
        fs::remove_all(to, e);
        if (!lay_out(from, to, copied, holding, why)) { fs::remove_all(to, e); return false; }
        // /data/UserData in what was copied (libraries, programs, scripts) made user_data_alias(), the same length:
        // what a module opens by those paths is the view's, in RAM and on the card, never internal storage.
        for (const auto& inside : copied)
            if (!alias_in(to / inside)) {
                why = "Could not copy it into RAM: " + (to / inside).string();
                fs::remove_all(to, e);
                return false;
            }
        // Its secrets/ (keys typed on the page, installer.h Setting) linked even where there is none yet: one saved
        // once it is laid out is read through the copy too.
        if (!fs::exists(fs::symlink_status(to / "secrets", e))) {
            e.clear();
            fs::create_symlink(from / "secrets", to / "secrets", e);
            e.clear();
        }
    }
    ++build->users;
    build->library = (to / dsp).string();
    library = build->library;
    // A program of its own, or a library its code does not name for the loader (one it opens itself from its folder,
    // as Clap's plug-ins, Omega's and Frodhes' engines): told the RAM copy, where those can run. Else its folder as
    // Schwung names it.
    const bool opens_itself = std::any_of(libraries.begin(), libraries.end(), [&](const std::string& l) { return !needed.count(l); });
    folder = program || opens_itself ? to.string() : told_folder(info);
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

} // namespace

std::string view_folder() { return run() + "/view"; }

std::string card_folder() {
    std::lock_guard<std::mutex> held(card_lock);
    return folder_on(card_top);
}

void set_card(const std::string& top) {
    if (device().stage != stage) return; // another device's modules
    {
        std::lock_guard<std::mutex> held(card_lock);
        if (top == card_top && card_whole) return;
        card_top = top;
    }
    // The card not read whole (going while it is read, or a fault), the same card next time tries again.
    const bool whole = show_card(view_folder(), folder_on(top), code_place());
    std::lock_guard<std::mutex> held(card_lock);
    card_whole = whole;
}

void give_name_servers(const std::string& servers) {
    if (device().stage != stage) return; // another device's modules
    static std::string said;
    std::string why;
    if (show_name_servers(servers, why, "/etc/resolv.conf", run() + "/resolv.conf")) why.clear();
    if (!why.empty() && why != said) std::fprintf(stderr, "schwung: no name servers for modules: %s\n", why.c_str());
    said = why;
}

const char* user_data_alias() {
    static const std::string alias = alias_given();
    return alias.c_str();
}

Device mpc_device() {
    Device d;
    d.tag = "SCHWUNG";
    d.data_root = data_root;
    d.modules_root = modules_root;
    d.code_root = code_root;
    d.user_data_alias = user_data_alias();
    d.stage = stage;
    d.unstage = unstage;
    d.midi_fx = true; // a track's MIDI FX slots take its MIDI effects
    d.sounds_clocked = true; // Breakbeat plays from Melodee's clock
    d.on_card = true; // its modules on the card, fetched by Melodee's manager
    d.shared_internet = "usb0"; // through the computer it is plugged in to, where that shares its internet
    // Its pages by the MPC's own controls: the encoder turned and pushed, B1 up a level, K1-K3 three knobs at a time,
    // a name typed on Melodee's naming screen.
    static const PageKeys keys {"TURN", "PUSH", "B1", nullptr, nullptr, "POT", "REST"}; // REST: a pot still a second
    d.page_keys = &keys;
    d.knob_sets = true;
    d.own_naming = true;
    d.app_input = true; // the input Melodee hears, from MelodeeApp::render()
    return d;
}

bool use_mpc() {
    // The MPC's own build alone: the one that carries Schwung's code for it (Melodee's Makefile links the pack in;
    // melodee-move's and the Brick's builds do not). Another product's device, given first, stays.
    if (device_given() || !melodee_schwung_code || !melodee_schwung_code_end) return false;
    use_device(mpc_device());
    register_modules();
    // The view, empty of the card until set_card(), and of what modules made in it last time. Copies left by an earlier
    // run go: nothing maps them now.
    std::error_code e;
    fs::remove_all(fs::path(run()) / "stage", e);
    std::vector<fs::path> preparing; // a Python being prepared as Melodee ended (python.h)
    for (fs::directory_iterator it(run(), e), end; !e && it != end; it.increment(e))
        if (it->path().filename().string().rfind("python-", 0) == 0) preparing.push_back(it->path());
    for (const auto& path : preparing) fs::remove_all(path, e);
    e.clear();
    std::string why;
    if (!make_view(view_folder(), code_place(), why)) std::fprintf(stderr, "schwung: %s\n", why.c_str());
    // user_data_alias() a link to the view, in RAM; what is there already (a link from an earlier run) replaced only if
    // it is a link.
    const fs::path alias = user_data_alias();
    if (fs::is_symlink(fs::symlink_status(alias, e))) fs::remove(alias, e);
    e.clear();
    fs::create_symlink(view_folder(), alias, e);
    if (e) std::fprintf(stderr, "schwung: no link %s: %s\n", alias.c_str(), e.message().c_str());
    // From here no path under /data/UserData is opened, made or removed by Melodee or a module in it (data_guard.h).
    guard_user_data(true);
    return true;
}

} // namespace schwung
