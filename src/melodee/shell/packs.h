// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <vector>

// Cover art and what an MPC expansion holds, for the sample browser (the Expansions folder a cover at a time, a
// folder's cover band, an .xpn's sheet, RECENT's and STARRED's rows), LOAD KIT, a keygroup's ZONES and the
// screensaver. ui/covers.h reads and scales the pictures; this finds them.
//
// Where a cover comes from, the first found:
//   1 an expansion's Expansion.xml <img>, in any case;
//   2 any picture at an expansion's top (Vintage Organs' MPC2 demo names a file it does not ship);
//   3 a plain folder's cover, folder or artwork picture;
//   4 a DecentSampler preset's <ui bgImage>: the preset's own, and the first preset's by name for its folder;
//   5 the folder above's, up to the card's Samples folder (a kit's samples in an expansion take the expansion's).
// An .xpn is read as the zip it is: its Expansion.xml and its picture inside. Kit or keygroup comes from each
// program's own type (an .xpm's <Program type>, an .xty's JSON "program" "type", an .xtd always a kit), never from
// Expansion.xml's <type>, which says "drum" on the keygroup packs too.
//
// The pure parts are here, for the tests; packs.cpp reads the card (juce_core's zip and gzip) on a thread of its own
// (the folder in view and what the browser lists) and ui/covers.cpp's, and keeps what it found for the screen thread,
// which never reads the card, and the service thread, whose listing does not wait for it.
namespace melodee::packs {

inline std::string lowered(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
inline bool ends_with(const std::string& s, const std::string& tail) {
    return s.size() >= tail.size() && lowered(s.substr(s.size() - tail.size())) == tail;
}
// A picture's file: JPEG, PNG or GIF (what JUCE reads); anything else gets the monogram.
inline bool picture_name(const std::string& name) {
    return ends_with(name, ".jpg") || ends_with(name, ".jpeg") || ends_with(name, ".png") || ends_with(name, ".gif");
}
inline std::string stem_of(const std::string& name) {
    const auto slash = name.find_last_of("/\\");
    std::string base = slash == std::string::npos ? name : name.substr(slash + 1);
    const auto dot = base.rfind('.');
    return dot == std::string::npos ? base : base.substr(0, dot);
}
// The MPC's own folder for expansions (Samples/Expansions, where Melodee installs them too).
inline bool expansions_folder(const std::string& path) {
    std::string p = path;
    while (!p.empty() && p.back() == '/') p.pop_back();
    const auto slash = p.rfind('/');
    return lowered(slash == std::string::npos ? p : p.substr(slash + 1)) == "expansions";
}
// Any other folder lists as the Expansions folder does when expansions (folders with an Expansion.xml, .xpn files)
// are at least half of its rows: a folder of packs kept elsewhere on the card, not a folder of samples with one
// pack among them.
inline bool shelf_by_count(unsigned packs, unsigned rows) { return packs > 0 && packs * 2 >= rows; }

// XML's five entities back to their characters.
inline std::string unescaped(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '&') {
            static const char* names[][2] {{"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}};
            bool done = false;
            for (auto& n : names)
                if (s.compare(i, std::char_traits<char>::length(n[0]), n[0]) == 0) { out += n[1]; i += std::char_traits<char>::length(n[0]) - 1; done = true; break; }
            if (done) continue;
        }
        out += s[i];
    }
    return out;
}
inline std::string trimmed(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    return s.substr(a);
}
// The text of the first <tag>...</tag>.
inline std::string tag_text(const std::string& xml, const std::string& tag) {
    const auto open = xml.find("<" + tag + ">");
    if (open == std::string::npos) return {};
    const auto from = open + tag.size() + 2, close = xml.find("</" + tag + ">", from);
    return close == std::string::npos ? std::string() : trimmed(unescaped(xml.substr(from, close - from)));
}

// What an Expansion.xml says of itself.
struct ExpansionXml { std::string title, maker, img; };
inline ExpansionXml expansion_xml(const std::string& text) {
    return {tag_text(text, "title"), tag_text(text, "manufacturer"), tag_text(text, "img")};
}

enum class Kind : uint8_t { None, Kit, Keygroup };
// An .xpm's kind from its start: <Program type="Drum"> or "Keygroup" (a clip or plug-in program is neither).
inline Kind xpm_kind(const std::string& head) {
    const auto at = head.find("<Program type=\"");
    if (at == std::string::npos) return Kind::None;
    const auto value = head.substr(at + 15, 8);
    return value.rfind("Drum\"", 0) == 0 ? Kind::Kit : value.rfind("Keygroup", 0) == 0 ? Kind::Keygroup : Kind::None;
}
// The start of an MPC 3 file's JSON, unpacked, read without parsing it all (a program is megabytes).
inline size_t json_blank(const std::string& json, size_t c) {
    while (c < json.size() && std::isspace(static_cast<unsigned char>(json[c]))) ++c;
    return c;
}
// Where the value of `key` starts among the own keys of the object opening at json[open]; npos when the object closes
// without it or the text ends first. Keys of the objects and lists inside it, and strings that only read like the key,
// are passed over.
inline size_t json_member(const std::string& json, size_t open, const std::string& key) {
    const size_t n = json.size();
    if (open >= n || json[open] != '{') return std::string::npos;
    int depth = 0;
    for (size_t i = open; i < n; ++i) {
        const char ch = json[i];
        if (ch == '"') {
            const size_t from = ++i;
            while (i < n && json[i] != '"') i += json[i] == '\\' ? 2 : 1;
            if (i >= n) return std::string::npos;
            if (depth != 1 || i - from != key.size() || json.compare(from, key.size(), key) != 0) continue;
            const size_t c = json_blank(json, i + 1);
            if (c >= n || json[c] != ':') continue; // a value that reads like the key, not the key
            const size_t value = json_blank(json, c + 1);
            return value < n ? value : std::string::npos;
        }
        if (ch == '{' || ch == '[') ++depth;
        else if ((ch == '}' || ch == ']') && --depth == 0) return std::string::npos; // closed without it
    }
    return std::string::npos;
}
// A whole number starting at json[at] (up to six digits); -1 when there is none.
inline int json_integer(const std::string& json, size_t at) {
    if (at == std::string::npos) return -1;
    int value = 0;
    size_t c = at;
    while (c < json.size() && std::isdigit(static_cast<unsigned char>(json[c])) && c - at < 6) value = value * 10 + (json[c++] - '0');
    return c > at ? value : -1;
}
// An .xty's program type from the start of its JSON (gunzipped): the "program" object's own "type" (0 a drum
// program, 1 a keygroup; mpc_project.cpp reads any but 1 as a drum program), -1 when the start given does not hold
// it. It sits a few hundred bytes in, after "version" and "name", so 16 KB of a file of megabytes tells. Keys of the
// objects inside the program ("mixable", "programPads") and strings that only look like keys are passed over.
inline int xty_type(const std::string& json) {
    const size_t n = json.size();
    size_t at = 0, open = std::string::npos;
    while (open == std::string::npos && (at = json.find("\"program\"", at)) != std::string::npos) {
        size_t c = json_blank(json, at + 9);
        if (c < n && json[c] == ':' && (c = json_blank(json, c + 1)) < n && json[c] == '{') open = c;
        at += 9;
    }
    return open == std::string::npos ? -1 : json_integer(json, json_member(json, open, "type"));
}
inline Kind xty_kind(const std::string& json) {
    const int type = xty_type(json);
    return type < 0 ? Kind::None : type == 1 ? Kind::Keygroup : Kind::Kit;
}
// Whether an MPC 3 program file (an .xty, an .xtd) is a drum program, as is_drum_program (shell/mpc_program.h)
// answers after reading and parsing all of it, told from the start of its text (gunzipped): 1 yes, 0 no (a keygroup),
// -1 the start does not say. Read as mpc_project.cpp reads it: the ACVS header, then data's "program", whose "type"
// is any but 1, and that program's "drum" object with its "instruments" list. The list sits some 40 KB in, after the
// pads' colours, so 256 KB of megabytes tells. A file cut short after its start still reads as a kit here; it fails
// as it loads.
inline int xty_drum(const std::string& text) {
    if (xty_type(text) == 1) return 0; // a keygroup, by its type alone
    std::string line[5];
    size_t at = 0;
    for (auto& l : line) {
        const size_t stop = text.find('\n', at);
        if (stop == std::string::npos) return -1;
        l = text.substr(at, stop - at);
        at = stop + 1;
    }
    if (line[0] != "ACVS" || line[2].rfind("Serialisable", 0) != 0 || line[3] != "json") return -1;
    const size_t data = json_member(text, json_blank(text, at), "data");
    const size_t program = data == std::string::npos ? data : json_member(text, data, "program");
    if (program == std::string::npos || text[program] != '{') return -1;
    const int type = json_integer(text, json_member(text, program, "type"));
    if (type < 0) return -1;
    if (type == 1) return 0;
    const size_t drum = json_member(text, program, "drum");
    const size_t list = drum == std::string::npos ? drum : json_member(text, drum, "instruments");
    return list != std::string::npos && text[list] == '[' ? 1 : -1;
}
// A program's kind by its name alone, where that is enough (an .xtd is an MPC 3 kit); None: read it.
inline bool program_name(const std::string& name) { return ends_with(name, ".xpm") || ends_with(name, ".xty") || ends_with(name, ".xtd"); }

// The picture among a folder's files (names only): the one Expansion.xml names when it is there, in any case;
// else in an expansion any picture, a cover, folder or artwork one first; in a plain folder only those. "" none.
inline std::string pick_picture(std::vector<std::string> names, const std::string& named, bool pack) {
    std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) { return lowered(a) < lowered(b); });
    if (!named.empty())
        for (const auto& n : names)
            if (lowered(n) == lowered(named) && picture_name(n)) return n;
    for (const auto& n : names) {
        const auto s = lowered(stem_of(n));
        if (picture_name(n) && (s == "cover" || s == "folder" || s == "artwork")) return n;
    }
    if (pack)
        for (const auto& n : names)
            if (picture_name(n)) return n;
    return {};
}

// A DecentSampler preset's background picture: <ui ... bgImage="Images/x.jpg">, relative to the preset.
inline std::string dspreset_picture(const std::string& text) {
    const auto ui = text.find("<ui");
    if (ui == std::string::npos) return {};
    const auto end = text.find('>', ui);
    const auto at = text.find("bgImage=\"", ui);
    if (at == std::string::npos || (end != std::string::npos && at > end)) return {};
    const auto close = text.find('"', at + 9);
    return close == std::string::npos ? std::string() : unescaped(text.substr(at + 9, close - at - 9));
}

// A monogram for what has no picture: the first letters of its first two words ("Test Drums" TD), else its first
// two letters ("Organs" OR), in capitals.
inline std::string monogram(const std::string& name) {
    std::string words[2];
    unsigned n = 0;
    bool in = false;
    for (char c : name) {
        const bool letter = std::isalnum(static_cast<unsigned char>(c));
        if (letter && !in && n < 2) words[n++] += c;
        else if (letter && in && n) words[n - 1] += c;
        in = letter;
    }
    std::string out;
    if (n >= 2) out = {words[0][0], words[1][0]};
    else if (n == 1) out = words[0].substr(0, 2);
    for (auto& c : out) c = char(std::toupper(static_cast<unsigned char>(c)));
    return out;
}

// Where a picture is: a file on the card, or `entry` inside the .xpn `file`.
struct Art {
    std::string file, entry;
    bool empty() const { return file.empty(); }
    std::string key() const { return entry.empty() ? file : file + "#" + entry; }
};

// What an expansion (a folder with an Expansion.xml, or an .xpn) says and holds; for a plain folder only its art.
struct Pack {
    bool pack = false;                // an Expansion.xml was found
    std::string title, maker;         // its <title> and <manufacturer>
    unsigned kits = 0, keygroups = 0; // its programs, at its top and a folder down, by their own type
    Art art;                          // its own picture, or the folder above's
};

// Where the Expansions folder lists a pack: 0 it holds the track's kind (kits, keygroups on a KEYGROUP track), 1 it
// holds only the other, 2 it is no pack.
inline int shelf_rank(const Pack& pack, bool keygroups) { return !pack.pack ? 2 : (keygroups ? pack.keygroups : pack.kits) ? 0 : 1; }

// What packs' own thread reads for the browser (read_soon): a folder's pack, an .xpn's, a file's cover, or how many
// of a folder's folders are expansions (Shelf).
enum class Read : uint8_t { Folder, Xpn, Art, Shelf };
struct Soon {
    std::string path;
    Read read = Read::Folder;
};
// What waits to be read after a listing asks for `asked`: those first, in their order, then what already waited and
// was not asked again (a folder left is still read, after the one in view).
inline std::deque<Soon> soon_after(const std::deque<Soon>& waiting, const std::vector<Soon>& asked) {
    std::deque<Soon> out;
    std::set<std::string> first;
    auto key = [](const Soon& s) { return char('0' + int(s.read)) + s.path; }; // a folder's Shelf and its Folder are two
    for (const auto& s : asked)
        if (first.insert(key(s)).second) out.push_back(s);
    for (const auto& s : waiting)
        if (first.insert(key(s)).second) out.push_back(s);
    return out;
}

// Service thread and ui/covers.cpp's thread (they read the card). Two threads asking for the same folder or .xpn at
// once read it once: the second waits for the first's answer.
void set_card(const std::string& card_top, const std::string& samples_root); // where looking up stops
Pack folder(const std::string& path);    // a folder: read once, again when it changes
Pack xpn(const std::string& path);       // an .xpn's zip
Art art_for(const std::string& path);    // any file or folder (an instrument's "file#pad" too)
// Service thread: read these on packs' own thread, in this order before anything asked earlier; the screen finds
// them with known() and known_art() as they come in. A folder of hundreds of expansions lists without waiting for them.
void read_soon(const std::vector<Soon>& paths);
Kind program_kind(const std::string& path);
// Whether `path` is an MPC drum program, as is_drum_program (shell/mpc_program.h) answers, for the browser's rows:
// an .xpm or an MPC 3 keygroup is told by its first 4 KB, an MPC 3 kit by its first 256 KB (xty_drum), without reading
// the megabytes of JSON after it; one whose start does not say is read as it was. An answer is kept while the file's size and time
// stay, so a folder listed again reads nothing.
bool drum_program(const std::string& path);
// How many of a folder's own folders hold an Expansion.xml: one lookup a folder (the card's driver reads a folder a
// sector at a time), as the MPC names it, else in small letters. The first 400 folders are enough to tell.
inline unsigned count_pack_folders(const std::string& path) {
    namespace fs = std::filesystem;
    unsigned packs = 0, looked = 0;
    std::error_code error;
    for (auto it = fs::directory_iterator(path, fs::directory_options::skip_permission_denied, error);
         !error && it != fs::directory_iterator() && looked < 400; it.increment(error)) {
        const auto name = it->path().filename().string();
        if (name.empty() || name[0] == '.' || !it->is_directory(error)) continue;
        ++looked;
        std::error_code missing;
        packs += fs::is_regular_file(it->path() / "Expansion.xml", missing) || fs::is_regular_file(it->path() / "expansion.xml", missing);
    }
    return packs;
}
// Packs' own thread (read_soon's Shelf): how many of a folder's own folders hold an Expansion.xml; looked at once,
// again when the folder changes.
unsigned pack_folders(const std::string& folder);
// Screen and service threads, without reading: whether `folder`, listing `rows` rows of which `xpns` are .xpn files,
// lists as the Expansions folder does (its name, or shelf_by_count once pack_folders has answered). Asked: false
// while pack_folders has not looked at it yet (the service thread asks for it then).
bool shelf_folder(const std::string& folder, unsigned xpns, unsigned rows, bool* asked = nullptr);
// Screen thread: what was read, without reading.
std::optional<Pack> known(const std::string& path);   // a folder's or an .xpn's
std::optional<Art> known_art(const std::string& path); // art_for's answer once asked (empty: none)
// The preview tool: a made-up folder, .xpn or file and what it would read as.
void put(const std::string& path, const Pack& pack);
// The browser on a KEYGROUP track lists keygroups first, on any other kits first (the library's sort reads it).
void prefer_keygroups(bool keygroups);
bool keygroups_first();
// Settings' Expansions row (Settings::shelf_order): 0 track type, 1 name, 2 maker.
void set_shelf_sort(uint8_t order);
uint8_t shelf_sort();
// A pack's place by maker: its <manufacturer> in small letters, one with none after all that have one.
inline std::string maker_key(const Pack& pack) { return pack.maker.empty() ? std::string(1, '\x7f') : lowered(pack.maker); }

} // namespace melodee::packs
