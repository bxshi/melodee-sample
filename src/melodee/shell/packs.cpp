// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/shell/packs.h"
#include "melodee/shell/card_warm.h"
#include "melodee/shell/mpc_program.h"
#include <juce_core/juce_core.h>
#include <atomic>
#include <condition_variable>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <thread>
#include <unistd.h>

namespace melodee::packs {
namespace fs = std::filesystem;
namespace {

constexpr size_t head_bytes = 16384; // enough of a program to tell its kind (packs.h)
constexpr size_t start_bytes = 4096; // a file's first page: enough for most (drum_program)
constexpr size_t json_head_bytes = 256u << 10; // enough of an MPC 3 program to tell it is a kit (xty_drum)
constexpr unsigned most_programs = 400; // counted in one expansion; past that its counts stand as they are

struct Kept {
    Pack pack;
    fs::file_time_type when {};
};
struct Drum { uintmax_t bytes = 0; fs::file_time_type when {}; bool drum = false; };
// Left at exit, as ui/covers.cpp's: packs' own thread and the covers' may still be reading.
std::mutex& lock = *new std::mutex;
std::map<std::string, Kept>& folders = *new std::map<std::string, Kept>;
std::map<std::string, Kept>& zips = *new std::map<std::string, Kept>;
std::map<std::string, Art>& arts = *new std::map<std::string, Art>;     // art_for's answers
std::map<std::string, Kind>& kinds = *new std::map<std::string, Kind>;  // program_kind's
std::map<std::string, Drum>& drums = *new std::map<std::string, Drum>;  // drum_program's
struct Held { fs::file_time_type when {}; unsigned packs = 0; };
std::map<std::string, Held>& held = *new std::map<std::string, Held>;  // pack_folders' answers
std::set<std::string>& reading = *new std::set<std::string>;           // folders and .xpns a thread is reading now
std::condition_variable& read_done = *new std::condition_variable;     // one of them is in
std::deque<Soon>& soon = *new std::deque<Soon>;                        // read_soon's, for packs' own thread
std::condition_variable& soon_wake = *new std::condition_variable;
bool reader_started = false;
std::string& card = *new std::string;
std::string& samples = *new std::string;
std::atomic<bool> keygroups_wanted {false};
std::atomic<uint8_t> shelf_sorted {0};

// A folder's or .xpn's pack as kept while its time is still `when`: true and `out` it. Else false, and the caller
// reads it and hands it to done(); while it does, another thread asking for the same waits here for that answer.
bool kept_or_mine(std::map<std::string, Kept>& kept, const std::string& path, fs::file_time_type when, Pack& out) {
    std::unique_lock<std::mutex> guard(lock);
    read_done.wait(guard, [&] { return !reading.count(path); });
    if (auto it = kept.find(path); it != kept.end() && it->second.when == when) { out = it->second.pack; return true; }
    reading.insert(path);
    return false;
}
void done(std::map<std::string, Kept>& kept, const std::string& path, const Pack& pack, fs::file_time_type when) {
    {
        std::lock_guard<std::mutex> guard(lock);
        auto it = kept.find(path);
        if (it != kept.end() && it->second.when != when) arts.clear(); // it changed: a picture may have come or gone
        kept[path] = {pack, when};
        reading.erase(path);
    }
    read_done.notify_all();
}

fs::file_time_type changed(const std::string& path) {
    std::error_code error;
    auto t = fs::last_write_time(path, error);
    return error ? fs::file_time_type {} : t;
}
// A folder's own folders read ahead in large requests before they are looked into: the MPC's exFAT driver takes about
// 90 ms for each one the system no longer has in memory (shell/card_warm.h), 9 s for a hundred, and everything else
// that reads the card waits behind it. Nothing on a card that is not exFAT.
void warm_below(const std::string& path) {
    std::string top;
    { std::lock_guard<std::mutex> guard(lock); top = card; }
    if (top.empty() || path.rfind(top, 0) != 0 || (path.size() > top.size() && path[top.size()] != '/')) return;
    const auto device = exfat_device(top);
    if (!device.empty()) warm_exfat_below(device, path.substr(top.size()));
}
std::string read_head(const std::string& path, size_t bytes) {
    std::ifstream in(path, std::ios::binary);
    std::string out(bytes, '\0');
    in.read(out.data(), std::streamsize(bytes));
    out.resize(size_t(std::max<std::streamsize>(0, in.gcount())));
    return out;
}
// A file's first `bytes` and no more: the kernel reads 128 KB ahead of a file read from its start, which a folder of
// hundreds of programs would wait for.
std::string read_start(const std::string& path, size_t bytes) {
    const int file = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (file < 0) return {};
#if defined(__linux__)
    posix_fadvise(file, 0, 0, POSIX_FADV_RANDOM);
#endif
    std::string out(bytes, '\0');
    const auto got = read(file, out.data(), bytes);
    close(file);
    out.resize(size_t(std::max<ssize_t>(0, got)));
    return out;
}
// Up to `bytes` of a gzip stream (an .xty), unpacked.
std::string gunzip_head(juce::InputStream* raw, size_t bytes) {
    if (!raw) return {};
    juce::GZIPDecompressorInputStream in(raw, true, juce::GZIPDecompressorInputStream::gzipFormat);
    juce::MemoryBlock block;
    in.readIntoMemoryBlock(block, ssize_t(bytes));
    return std::string(static_cast<const char*>(block.getData()), block.getSize());
}
Kind kind_of(const std::string& name, const std::function<std::string()>& head, const std::function<std::string()>& unzipped) {
    if (ends_with(name, ".xtd")) return Kind::Kit;
    if (ends_with(name, ".xpm")) return xpm_kind(head());
    if (ends_with(name, ".xty")) return xty_kind(unzipped());
    return Kind::None;
}
// Where looking for a folder above stops: the card's top and its Samples folder are no expansion's.
bool stop_at(const fs::path& dir) {
    const std::string d = dir.string();
    return d.empty() || d == "/" || d == "/media" || (!card.empty() && (d == card || d.size() < card.size())) || (!samples.empty() && d == samples);
}
// The first preset's picture of a folder of DecentSampler presets, by name.
Art preset_art(const std::string& dir, std::vector<std::string> presets) {
    std::sort(presets.begin(), presets.end(), [](const std::string& a, const std::string& b) { return lowered(a) < lowered(b); });
    for (const auto& p : presets) {
        const auto pic = dspreset_picture(read_head((fs::path(dir) / p).string(), 1 << 20));
        std::error_code error;
        if (!pic.empty() && fs::is_regular_file(fs::path(dir) / pic, error)) return {(fs::path(dir) / pic).lexically_normal().string(), {}};
    }
    return {};
}

Pack read_folder(const std::string& path) {
    Pack out;
    std::vector<std::string> names, presets;
    std::string xml;
    std::error_code error;
    for (auto it = fs::directory_iterator(path, fs::directory_options::skip_permission_denied, error); !error && it != fs::directory_iterator(); it.increment(error)) {
        const auto name = it->path().filename().string();
        if (name.empty() || name[0] == '.') continue;
        if (!it->is_regular_file(error)) continue;
        names.push_back(name);
        if (lowered(name) == "expansion.xml") xml = it->path().string();
        if (ends_with(name, ".dspreset")) presets.push_back(name);
    }
    ExpansionXml card_xml;
    if (!xml.empty()) {
        out.pack = true;
        card_xml = expansion_xml(read_head(xml, 1 << 20));
        out.title = card_xml.title;
        out.maker = card_xml.maker;
        // Its programs by their own type, at its top and a folder down, a program's own data folders left out.
        unsigned seen = 0;
        warm_below(path);
        for (auto it = fs::recursive_directory_iterator(path, fs::directory_options::skip_permission_denied, error);
             !error && it != fs::recursive_directory_iterator() && seen < most_programs; it.increment(error)) {
            const auto name = it->path().filename().string();
            if (it->is_directory(error)) {
                if (it.depth() >= 1 || name == "[Previews]" || name.find("_[") != std::string::npos) it.disable_recursion_pending();
                continue;
            }
            if (!program_name(name)) continue;
            ++seen;
            const auto kind = program_kind(it->path().string());
            out.kits += kind == Kind::Kit;
            out.keygroups += kind == Kind::Keygroup;
        }
    }
    const auto picture = pick_picture(names, card_xml.img, out.pack);
    if (!picture.empty()) out.art = {(fs::path(path) / picture).string(), {}};
    else if (!presets.empty()) out.art = preset_art(path, presets);
    return out;
}

Pack read_zip(const std::string& path) {
    Pack out;
    juce::ZipFile zip {juce::File(path)};
    const int count = zip.getNumEntries();
    std::vector<std::string> top;
    ExpansionXml card_xml;
    unsigned seen = 0;
    for (int n = 0; n < count; ++n) {
        const auto* entry = zip.getEntry(n);
        if (!entry || entry->filename.endsWithChar('/')) continue;
        const std::string name = entry->filename.toStdString();
        const bool at_top = name.find('/') == std::string::npos && name.find('\\') == std::string::npos;
        if (at_top) top.push_back(name);
        if (at_top && lowered(name) == "expansion.xml" && entry->uncompressedSize < (1 << 20)) {
            std::unique_ptr<juce::InputStream> in(zip.createStreamForEntry(n));
            if (in) { out.pack = true; card_xml = expansion_xml(in->readEntireStreamAsString().toStdString()); }
        }
        if (!program_name(name) || seen >= most_programs) continue;
        ++seen;
        const auto kind = kind_of(name,
            [&] {
                std::unique_ptr<juce::InputStream> in(zip.createStreamForEntry(n));
                juce::MemoryBlock block;
                if (in) in->readIntoMemoryBlock(block, ssize_t(head_bytes));
                return std::string(static_cast<const char*>(block.getData()), block.getSize());
            },
            [&] { return gunzip_head(zip.createStreamForEntry(n), head_bytes); });
        out.kits += kind == Kind::Kit;
        out.keygroups += kind == Kind::Keygroup;
    }
    out.title = card_xml.title;
    out.maker = card_xml.maker;
    const auto picture = pick_picture(top, card_xml.img, true);
    if (!picture.empty()) out.art = {path, picture};
    return out;
}

} // namespace

void set_card(const std::string& card_top, const std::string& samples_root) {
    std::lock_guard<std::mutex> guard(lock);
    if (card == card_top && samples == samples_root) return;
    card = card_top;
    samples = samples_root;
    arts.clear(); // where looking up stops has moved
}

Kind program_kind(const std::string& path) {
    {
        std::lock_guard<std::mutex> guard(lock);
        if (auto it = kinds.find(path); it != kinds.end()) return it->second;
    }
    const auto kind = kind_of(path, [&] { return read_head(path, head_bytes); },
                              [&] { return gunzip_head(new juce::FileInputStream(juce::File(path)), head_bytes); });
    std::lock_guard<std::mutex> guard(lock);
    kinds[path] = kind;
    return kind;
}

bool drum_program(const std::string& path) {
    if (!program_name(path)) return false; // an .sfz, an .exs...: is_drum_program's answer without opening it
    std::error_code error;
    const uintmax_t bytes = fs::file_size(path, error);
    if (error) return false;
    const auto when = changed(path);
    {
        std::lock_guard<std::mutex> guard(lock);
        if (auto it = drums.find(path); it != drums.end() && it->second.bytes == bytes && it->second.when == when) return it->second.drum;
    }
    // By its first 4 KB where they say: an .xpm's <Program type>, an MPC 3 keygroup's (gzipped JSON) type. An MPC 3 kit
    // by its first 256 KB unpacked. One whose start does not say, as it always was read.
    const std::string start = read_start(path, start_bytes);
    const bool gzipped = start.size() >= 2 && uint8_t(start[0]) == 0x1f && uint8_t(start[1]) == 0x8b;
    int said = -1;
    if (!gzipped) {
        const auto kind = xpm_kind(start);
        if (kind != Kind::None) said = kind == Kind::Kit;
    } else if (!ends_with(path, ".xpm")) {
        if (xty_type(gunzip_head(new juce::MemoryInputStream(start.data(), start.size(), false), head_bytes)) == 1) said = 0;
        else said = xty_drum(gunzip_head(new juce::FileInputStream(juce::File(path)), json_head_bytes));
    }
    const bool drum = said >= 0 ? said == 1 : is_drum_program(path);
    std::lock_guard<std::mutex> guard(lock);
    if (drums.size() > 4000) drums.clear(); // a long session's worth: start the list again
    drums[path] = {bytes, when, drum};
    return drum;
}

Pack folder(const std::string& path) {
    const auto when = changed(path);
    Pack pack;
    if (kept_or_mine(folders, path, when, pack)) return pack;
    pack = read_folder(path);
    // No picture of its own: the folder above's (an expansion's subfolders, a kit's samples). Only ever up, so two
    // threads each waiting on the other's folder cannot happen.
    const fs::path above = fs::path(path).parent_path();
    if (pack.art.empty() && above != fs::path(path) && !stop_at(above) && !stop_at(fs::path(path))) pack.art = folder(above.string()).art;
    done(folders, path, pack, when);
    return pack;
}

Pack xpn(const std::string& path) {
    const auto when = changed(path);
    Pack pack;
    if (kept_or_mine(zips, path, when, pack)) return pack;
    pack = read_zip(path);
    done(zips, path, pack, when);
    return pack;
}

namespace {
// Packs' own thread: what read_soon asked for, the first first, for good.
void read_waiting() {
    for (;;) {
        Soon next;
        {
            std::unique_lock<std::mutex> guard(lock);
            soon_wake.wait(guard, [] { return !soon.empty(); });
            next = std::move(soon.front());
            soon.pop_front();
        }
        if (next.read == Read::Shelf) pack_folders(next.path);
        else if (next.read == Read::Folder) folder(next.path);
        else if (next.read == Read::Xpn) xpn(next.path);
        else art_for(next.path);
    }
}
} // namespace

void read_soon(const std::vector<Soon>& paths) {
    if (paths.empty()) return;
    {
        std::lock_guard<std::mutex> guard(lock);
        soon = soon_after(soon, paths);
        if (!reader_started) { reader_started = true; std::thread(read_waiting).detach(); }
    }
    soon_wake.notify_one();
}

Art art_for(const std::string& asked) {
    {
        std::lock_guard<std::mutex> guard(lock);
        if (auto it = arts.find(asked); it != arts.end()) return it->second;
        if (auto it = folders.find(asked); it != folders.end() && it->second.when == fs::file_time_type::min()) return it->second.pack.art; // put()
        if (auto it = zips.find(asked); it != zips.end() && it->second.when == fs::file_time_type::min()) return it->second.pack.art;
    }
    std::string path = asked;
    std::error_code error;
    // An instrument inside a file ("Kit.xpm#3", "Song.xpj#k2", "Piano.sf2#5"): the file. A '#' in a name stays.
    if (!fs::exists(path, error))
        if (auto hash = path.rfind('#'); hash != std::string::npos) path.resize(hash);
    Art art;
    if (fs::is_directory(path, error)) art = folder(path).art;
    else if (ends_with(path, ".xpn")) art = xpn(path).art;
    else {
        if (ends_with(path, ".dspreset")) {
            const auto pic = dspreset_picture(read_head(path, 1 << 20));
            const auto file = (fs::path(path).parent_path() / pic).lexically_normal();
            if (!pic.empty() && fs::is_regular_file(file, error)) art = {file.string(), {}};
        }
        const auto dir = fs::path(path).parent_path();
        if (art.empty() && !dir.empty() && fs::is_directory(dir, error) && !stop_at(dir)) art = folder(dir.string()).art;
    }
    std::lock_guard<std::mutex> guard(lock);
    arts[asked] = art;
    return art;
}

std::optional<Pack> known(const std::string& path) {
    std::lock_guard<std::mutex> guard(lock);
    if (auto it = folders.find(path); it != folders.end()) return it->second.pack;
    if (auto it = zips.find(path); it != zips.end()) return it->second.pack;
    return std::nullopt;
}

std::optional<Art> known_art(const std::string& path) {
    std::lock_guard<std::mutex> guard(lock);
    if (auto it = arts.find(path); it != arts.end()) return it->second;
    if (auto it = folders.find(path); it != folders.end() && it->second.when == fs::file_time_type::min()) return it->second.pack.art;
    if (auto it = zips.find(path); it != zips.end() && it->second.when == fs::file_time_type::min()) return it->second.pack.art;
    return std::nullopt;
}

void put(const std::string& path, const Pack& pack) {
    std::lock_guard<std::mutex> guard(lock);
    (ends_with(path, ".xpn") ? zips : folders)[path] = {pack, fs::file_time_type::min()};
    arts[path] = pack.art;
}

unsigned pack_folders(const std::string& path) {
    const auto when = changed(path);
    {
        std::lock_guard<std::mutex> guard(lock);
        if (auto it = held.find(path); it != held.end() && it->second.when == when) return it->second.packs;
    }
    warm_below(path);
    const unsigned packs = count_pack_folders(path);
    std::lock_guard<std::mutex> guard(lock);
    if (held.size() > 2000) held.clear();
    held[path] = {when, packs};
    return packs;
}

bool shelf_folder(const std::string& folder, unsigned xpns, unsigned rows, bool* asked) {
    if (asked) *asked = true;
    if (expansions_folder(folder)) return true;
    unsigned packs = xpns;
    {
        std::lock_guard<std::mutex> guard(lock);
        if (auto it = held.find(folder); it != held.end()) packs += it->second.packs;
        else if (asked) *asked = false;
    }
    return shelf_by_count(packs, rows);
}

void prefer_keygroups(bool keygroups) { keygroups_wanted.store(keygroups, std::memory_order_relaxed); }
bool keygroups_first() { return keygroups_wanted.load(std::memory_order_relaxed); }
void set_shelf_sort(uint8_t order) { shelf_sorted.store(uint8_t(order % 3), std::memory_order_relaxed); }
uint8_t shelf_sort() { return shelf_sorted.load(std::memory_order_relaxed); }

} // namespace melodee::packs
