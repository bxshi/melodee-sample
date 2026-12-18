// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The signed plug-in list (melodee/store/list.h), run by tests/test_store.py:
//
//   list_tests FIXTURES RUN
//
// FIXTURES holds plugins.json and plugins.json.sig (the site's list, as the site signed it) and what the test made
// for the signature checks: key.pem, other-key.pem, message.json, message.sig (message.json signed by key.pem).
// RUN is an empty folder to run openssl in: nothing may be left in it.
#include "melodee/shell/update.h"
#include "melodee/store/list.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int failures = 0;
#define CHECK(condition)                                                                  \
    do {                                                                                  \
        if (!(condition)) {                                                               \
            std::cout << "FAIL line " << __LINE__ << ": " #condition << std::endl;        \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)
#define CHECK_EQ(a, b)                                                                                    \
    do {                                                                                                  \
        const auto got = (a);                                                                             \
        const auto want = (b);                                                                            \
        if (!(got == want)) {                                                                             \
            std::cout << "FAIL line " << __LINE__ << ": " #a " is not " #b << std::endl;                  \
            ++failures;                                                                                   \
        }                                                                                                 \
    } while (0)

std::string slurp(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

// What a test changes in an entry: its fields as JSON text after the name, e.g. {"folder", "\"../x\""}.
using Changes = std::vector<std::pair<std::string, std::string>>;

std::string entry_json(const std::string& id, const Changes& changes = {}) {
    std::vector<std::pair<std::string, std::string>> fields = {
        {"id", "\"" + id + "\""},
        {"name", "\"Name\""},
        {"about", "\"About\""},
        {"author", "\"Author\""},
        {"type", "\"effect\""},
        {"group", "\"\""},
        {"version", "\"1.0.0\""},
        {"licence", "\"MIT\""},
        {"url", "\"https://github.com/o/r/releases/download/v1/x.zip\""},
        {"sha256", "\"" + std::string(64, 'a') + "\""},
        {"size", "100"},
        {"card", "200"},
        {"folder", "\"Vendor - VST - Name\""},
        {"keep", "[]"},
        {"needs", "\"\""},
        {"library", "{\"path\": \"Vendor - VST - Name/x.so\", \"size\": 5, \"sha256\": \"" + std::string(64, 'b') + "\"}"},
        {"panel", "\"\""},
    };
    // Entries are told apart by folder, so each is given its own unless a test says where it is.
    bool placed = false;
    for (const auto& change : changes) placed = placed || change.first == "folder" || change.first == "library";
    if (!placed) {
        fields[12].second = "\"Folder " + id + "\"";
        fields[15].second = "{\"path\": \"Folder " + id + "/x.so\", \"size\": 5, \"sha256\": \"" + std::string(64, 'b') + "\"}";
    }
    for (const auto& [name, value] : changes)
        for (auto& field : fields)
            if (field.first == name) field.second = value;
    std::string out = "{";
    for (size_t i = 0; i < fields.size(); ++i) out += (i ? ", \"" : "\"") + fields[i].first + "\": " + fields[i].second;
    return out + "}";
}
std::string list_json(const std::vector<std::string>& entries, const std::string& head = "\"format\": 1, \"serial\": 7") {
    std::string out = "{" + head + ", \"entries\": [";
    for (size_t i = 0; i < entries.size(); ++i) out += (i ? ", " : "") + entries[i];
    return out + "]}";
}

store::List read_ok(const std::string& json) {
    store::List list;
    std::string why;
    const bool ok = store::read_list(json, list, why);
    if (!ok) std::cout << "read_list refused: " << why << std::endl;
    CHECK(ok);
    return list;
}
bool refused(const std::string& json, std::string* why_out = nullptr) {
    store::List list;
    std::string why;
    const bool ok = store::read_list(json, list, why);
    if (ok) return false;
    CHECK(!why.empty());
    CHECK(list.entries.empty());
    if (why_out) *why_out = why;
    return true;
}
// Whether an entry with these changes is left out of an otherwise good list that has one good entry before it.
bool left_out(const Changes& changes, const std::string& head = "\"format\": 1, \"serial\": 7") {
    const auto list = read_ok(list_json({entry_json("good"), entry_json("bad", changes)}, head));
    CHECK(!list.entries.empty() && list.entries[0].id == "good");
    return list.entries.size() == 1;
}
bool kept(const Changes& changes) {
    const auto list = read_ok(list_json({entry_json("good", changes)}));
    return list.entries.size() == 1;
}
std::string quoted(const std::string& text) { return "\"" + text + "\""; }

void real_list(const fs::path& fixtures, const std::string& run) {
    const auto json = slurp(fixtures / "plugins.json");
    const auto list = read_ok(json);
    CHECK_EQ(list.entries.size(), size_t(84));
    CHECK_EQ(list.serial, int64_t(2));
    CHECK(list.panels.url.rfind("https://github.com/", 0) == 0);
    CHECK_EQ(list.panels.sha256.size(), size_t(64));
    CHECK(list.panels.size > 0);
    for (const auto& e : list.entries) {
        CHECK(e.size > 0 && e.card > 0);
        CHECK(e.library.path.rfind(e.folder + "/", 0) == 0);
    }
    CHECK_EQ(list.entries[0].id, std::string("melodee-poly"));
    CHECK_EQ(list.entries[0].type, std::string("instrument"));
    CHECK_EQ(list.entries[0].folder, std::string("Ellic Studio - VST - Melodee Poly"));
    const auto roto = std::find_if(list.entries.begin(), list.entries.end(), [](const store::Entry& e) { return e.id == "rotomatic"; });
    CHECK(roto != list.entries.end()); // a MIDI FX, one .clap from its maker's release
    if (roto != list.entries.end()) CHECK(roto->type == "midi-fx" && store::single_file(*roto));
    CHECK_EQ(list.entries[0].library.size, uint64_t(133536));
    bool modules = false, backspinz = false;
    for (const auto& e : list.entries) {
        if (e.id == "melodee-modules") {
            modules = true;
            CHECK_EQ(e.keep, (std::vector<std::string>{"Modules", "SysEx"}));
            CHECK_EQ(e.folder, std::string("Melodee Modules"));
        }
        if (e.id == "backspinz") {
            backspinz = true;
            CHECK_EQ(e.group, std::string("GreasyCratez"));
            CHECK_EQ(e.panel, std::string("Backspinz Panel"));
            CHECK_EQ(e.folder, std::string("GreasyCratez/GreasyCratez - VST - Backspinz"));
        }
    }
    CHECK(modules && backspinz);
    // The site's own list verifies against the key Melodee carries.
    CHECK(store::signature_ok(json, slurp(fixtures / "plugins.json.sig"), melodee::release_key_pem, run));
    CHECK(!store::signature_ok(json + " ", slurp(fixtures / "plugins.json.sig"), melodee::release_key_pem, run));
}

void whole_list() {
    std::string why;
    CHECK(refused("{\"format\": 2, \"serial\": 1, \"entries\": []}", &why));
    CHECK_EQ(why, std::string("Update Melodee to see this list"));
    CHECK(refused("<html>", &why));
    CHECK_EQ(why, std::string("the list cannot be read"));
    CHECK(refused("{\"serial\": 1, \"entries\": []}", &why));
    CHECK_EQ(why, std::string("the list says no format"));
    CHECK(refused("{\"format\": 1, \"serial\": 1, \"entries\": " + std::string(100, '[') + std::string(100, ']') + "}", &why));
    CHECK_EQ(why, std::string("the list cannot be read: it is too large or too deeply nested"));
    CHECK(refused("{\"format\": 99, \"serial\": 1, \"entries\": []}", &why));
    CHECK_EQ(why, std::string("Update Melodee to see this list"));
    CHECK(refused("{\"format\": 0, \"serial\": 1, \"entries\": []}"));
    CHECK(refused("{\"serial\": 1, \"entries\": []}"));
    CHECK(refused("{\"format\": \"1\", \"serial\": 1, \"entries\": []}"));
    CHECK(refused("{\"format\": 1, \"entries\": []}"));
    CHECK(refused("{\"format\": 1, \"serial\": -1, \"entries\": []}"));
    CHECK(refused("{\"format\": 1, \"serial\": 1.5, \"entries\": []}"));
    CHECK(refused("{\"format\": 1, \"serial\": \"1\", \"entries\": []}"));
    CHECK(refused("{\"format\": 1, \"serial\": 1}"));
    CHECK(refused("{\"format\": 1, \"serial\": 1, \"entries\": {}}"));
    CHECK(refused(""));
    CHECK(refused("{"));
    CHECK(refused("not json"));
    CHECK(refused("[]"));
    CHECK(refused("null"));
    CHECK(refused("\"entries\""));
    CHECK(refused("{\"format\": 1, \"serial\": 1, \"entries\": [}"));
    // Nested deeper than any list is: refused, and the parser's stack is not used up.
    CHECK(refused(std::string(200000, '[')));
    CHECK(refused("{\"format\": 1, \"serial\": 1, \"entries\": " + std::string(200000, '[') + std::string(200000, ']') + "}"));
    CHECK(refused("{\"format\": 1, \"serial\": 1, \"x\": " + std::string(50000, '{') + "}"));
    // Longer than a list can be.
    CHECK(refused("{\"format\": 1, \"serial\": 1, \"entries\": [], \"x\": \"" + std::string(store::most_bytes, 'a') + "\"}"));
    // Empty and extra
    const auto empty = read_ok("{\"format\": 1, \"serial\": 0, \"entries\": []}");
    CHECK(empty.entries.empty() && empty.serial == 0 && empty.panels.url.empty());
    const auto serial = read_ok("{\"format\": 1, \"serial\": 9007199254740991, \"entries\": [], \"future\": [1, {\"a\": null}]}");
    CHECK_EQ(serial.serial, int64_t(9007199254740991LL));
    // `out` is replaced, not added to.
    store::List list;
    std::string reason;
    CHECK(store::read_list(list_json({entry_json("one")}), list, reason));
    CHECK(store::read_list(list_json({entry_json("two")}), list, reason));
    CHECK_EQ(list.entries.size(), size_t(1));
    CHECK(!store::read_list("nope", list, reason));
    CHECK(list.entries.empty());
}

void the_cap() {
    std::vector<std::string> entries;
    for (int i = 0; i < 5000; ++i) entries.push_back(entry_json("p" + std::to_string(i)));
    const auto list = read_ok(list_json(entries));
    CHECK_EQ(list.entries.size(), store::most_entries);
    CHECK_EQ(list.entries.back().id, std::string("p4095"));
}

void ids_and_fields() {
    const auto list = read_ok(list_json({entry_json("a-1"), entry_json("a-1", {{"name", "\"Again\""}}), entry_json("b")}));
    CHECK_EQ(list.entries.size(), size_t(2));
    CHECK_EQ(list.entries[0].name, std::string("Name")); // the first of an id is kept
    CHECK_EQ(list.entries[1].id, std::string("b"));
    for (const char* bad : {"", "A", "Mixed", "has space", "under_score", "dot.ted", "slash/x", "x\\\\y", "\\u00e9", "a\\nb", "..", "a:b"}) {
        const auto one = read_ok(list_json({entry_json(bad), entry_json("good")}));
        CHECK_EQ(one.entries.size(), size_t(1));
        if (!one.entries.empty()) CHECK_EQ(one.entries[0].id, std::string("good"));
    }
    CHECK(kept({{"id", "\"0-9-a\""}}));
    CHECK(left_out({{"id", "7"}}));
    CHECK(left_out({{"id", "null"}}));
    CHECK(left_out({{"id", "[\"a\"]"}}));
    CHECK(left_out({{"id", std::string("\"") + std::string(101, 'a') + "\""}}));
    // type
    CHECK(kept({{"type", "\"instrument\""}}));
    CHECK(kept({{"type", "\"midi-fx\""}}));
    CHECK(left_out({{"type", "\"midi_fx\""}}));
    CHECK(left_out({{"type", "\"\""}}));
    CHECK(left_out({{"type", "\"Effect\""}}));
    CHECK(left_out({{"type", "3"}}));
    // numbers
    CHECK(left_out({{"size", "0"}}));
    CHECK(left_out({{"size", "-5"}}));
    CHECK(left_out({{"size", "\"100\""}}));
    CHECK(left_out({{"size", "1.5"}}));
    CHECK(left_out({{"size", "1e30"}}));
    CHECK(left_out({{"card", "-1"}}));
    CHECK(left_out({{"card", "null"}}));
    // text
    CHECK(left_out({{"name", "\"\""}}));
    CHECK(left_out({{"name", "5"}}));
    CHECK(left_out({{"version", "\"\""}}));
    CHECK(left_out({{"version", "\"1.0\\n0\""}}));
    CHECK(left_out({{"group", "\"a/b\""}}));
    CHECK(left_out({{"group", "\"..\""}}));
    CHECK(kept({{"group", "\"GreasyCratez\""}}));
    // Free text is cut or cleaned, not trusted to be short.
    const auto text = read_ok(list_json({entry_json("t", {{"about", quoted(std::string(100000, 'x'))}, {"name", "\"A\\tB\\u0001C\""}})}));
    CHECK_EQ(text.entries.size(), size_t(1));
    CHECK(text.entries[0].about.size() <= 4096);
    for (unsigned char c : text.entries[0].name) CHECK(c >= 0x20);
    CHECK(left_out({{"id", "\"good\""}})); // a repeat of an id earlier in the list
}

void urls_and_hashes() {
    CHECK(kept({{"url", "\"https://github.com/o/r/releases/download/v1/a%20b.zip\""}}));
    for (const char* bad : {"http://github.com/o/r/x.zip", "https://github.com", "https://github.com.evil.com/x", "https://evil.com/https://github.com/",
                            "https://GitHub.com/o/r/x.zip", "file:///etc/passwd", "ftp://github.com/x", "", " https://github.com/x", "github.com/x",
                            "https://github.com/a b", "https://github.com/a\\nb", "https://github.com/\\u00e9", "https://github.com:443\x40" "evil.com/x",
                            "https://github.com\x40" "evil.com/x", "https://github.com/\\\\evil.com"})
        CHECK(left_out({{"url", quoted(bad)}}));
    CHECK(left_out({{"url", "5"}}));
    CHECK(left_out({{"url", quoted("https://github.com/" + std::string(3000, 'a'))}}));
    CHECK(kept({{"sha256", quoted(std::string(64, '0'))}}));
    CHECK(kept({{"sha256", quoted("0123456789abcdefABCDEF0123456789abcdef0123456789abcdef0123456789")}}));
    for (const char* bad : {"", "abc", "g", "0x"})
        CHECK(left_out({{"sha256", quoted(bad)}}));
    CHECK(left_out({{"sha256", quoted(std::string(63, 'a'))}}));
    CHECK(left_out({{"sha256", quoted(std::string(65, 'a'))}}));
    CHECK(left_out({{"sha256", quoted(std::string(63, 'a') + "g")}}));
    CHECK(left_out({{"sha256", quoted(std::string(64, 'a') + "\\n")}}));
    CHECK(left_out({{"sha256", "12"}}));
    // The library's hash, size and path are held to the same rules.
    const auto library = [](const std::string& path, const std::string& size, const std::string& sha) {
        return Changes{{"library", "{\"path\": " + path + ", \"size\": " + size + ", \"sha256\": " + sha + "}"}};
    };
    const std::string good_path = "\"Vendor - VST - Name/x.so\"", good_sha = quoted(std::string(64, 'b'));
    CHECK(kept(library(good_path, "5", good_sha)));
    CHECK(kept(library(good_path, "0", good_sha)));
    CHECK(left_out(library(good_path, "5", quoted("zz"))));
    CHECK(left_out(library(good_path, "-5", good_sha)));
    CHECK(left_out(library(good_path, "\"5\"", good_sha)));
    CHECK(left_out({{"library", "null"}}));
    CHECK(left_out({{"library", "\"x\""}}));
    CHECK(left_out({{"library", "{}"}}));
    // A release of one file: the library itself, by name, size and hash.
    const auto one_file = [&](const std::string& url, const std::string& path, const std::string& size, const std::string& sha) {
        auto changes = library(path, size, sha);
        changes.push_back({"url", quoted("https://github.com/o/r/releases/download/v1/" + url)});
        changes.push_back({"folder", "\"Vendor - CLAP - Name\""});
        changes.push_back({"sha256", good_sha});
        changes.push_back({"size", "5"});
        return changes;
    };
    const std::string clap_path = "\"Vendor - CLAP - Name/x.clap\"";
    CHECK(kept(one_file("x.clap", clap_path, "5", good_sha)));
    CHECK(left_out(one_file("y.clap", clap_path, "5", good_sha)));
    CHECK(left_out(one_file("x.clap", "\"Vendor - CLAP - Name/in/x.clap\"", "5", good_sha)));
    CHECK(left_out(one_file("x.clap", clap_path, "6", good_sha)));
    CHECK(left_out(one_file("x.clap", clap_path, "5", quoted(std::string(64, 'c')))));
    const auto zipped = read_ok(list_json({entry_json("z")})).entries;
    CHECK(zipped.size() == 1 && !store::single_file(zipped[0]));
}

// Names the card cannot hold, and paths that leave their folder.
void paths() {
    const std::vector<std::string> bad_names = {"", ".", "..", "a/", "/a", "a//b", "/abs", "../x", "x/..", "x/../y", "x/./y", "a\\\\b", "a:b", "a*b", "a?b",
                                               "a\\\"b", "a<b", "a>b", "a|b", "a\\u0001b", "a\\tb", "a\\nb", "a\\u007fb", "trailing ", "trailing.", "dir /x",
                                               "dir./x", "C:/x", "C:x", "x/y/", "x/y "};
    for (const auto& name : bad_names) {
        const auto json = quoted(name);
        CHECK(left_out({{"folder", json}}));
        CHECK(left_out({{"keep", "[" + json + "]"}}));
        if (!name.empty()) CHECK(left_out({{"panel", json}})); // no panel is an empty name
        CHECK(left_out({{"library", "{\"path\": \"Vendor - VST - Name/" + name + "\", \"size\": 5, \"sha256\": \"" + std::string(64, 'b') + "\"}"}}));
    }
    // A name of 255 is the longest; the folder and the path inside it are in parts.
    const std::string longest(255, 'x'), too_long(256, 'x');
    CHECK(kept({{"keep", "[" + quoted(longest) + "]"}}));
    CHECK(left_out({{"keep", "[" + quoted(too_long) + "]"}}));
    CHECK(kept({{"panel", quoted(longest)}}));
    CHECK(left_out({{"panel", quoted(too_long)}}));
    // 255 characters of two bytes each is fine to exFAT (UTF-16 units); 256 is not.
    std::string accents;
    for (int i = 0; i < 255; ++i) accents += "\\u00e9";
    const std::string two_bytes = accents, two_bytes_over = accents + "\\u00e9";
    CHECK(kept({{"panel", quoted(two_bytes)}}));
    CHECK(left_out({{"panel", quoted(two_bytes_over)}}));
    // Names with spaces and dots inside, as the real list has.
    CHECK(kept({{"panel", "\"Backspinz Panel\""}}));
    CHECK(kept({{"panel", "\"a.b c\""}}));
    CHECK(kept({{"keep", "[\"Modules\", \"a/b\", \".hidden\"]"}}));
    CHECK(kept({{"folder", "\"GreasyCratez/GreasyCratez - VST - X\""},
                {"library", "{\"path\": \"GreasyCratez/GreasyCratez - VST - X/VST/x.so\", \"size\": 5, \"sha256\": \"" + std::string(64, 'b') + "\"}"}}));
    // panel is one folder name
    CHECK(left_out({{"panel", "\"a/b\""}}));
    CHECK(left_out({{"panel", "5"}}));
    // keep: a list of names
    CHECK(left_out({{"keep", "\"Modules\""}}));
    CHECK(left_out({{"keep", "[5]"}}));
    CHECK(left_out({{"keep", "[\"ok\", \"../no\"]"}}));
    CHECK(left_out({{"keep", "{\"a\": 1}"}}));
    std::string many = "[";
    for (int i = 0; i < 100; ++i) many += (i ? ", " : "") + quoted("k" + std::to_string(i));
    CHECK(left_out({{"keep", many + "]"}}));
    // library.path must be inside folder, not beside it, equal to it, or a longer name that starts the same
    const auto path = [](const std::string& p) {
        return Changes{{"library", "{\"path\": " + quoted(p) + ", \"size\": 5, \"sha256\": \"" + std::string(64, 'b') + "\"}"}};
    };
    CHECK(left_out(path("Vendor - VST - Name")));
    CHECK(left_out(path("Vendor - VST - Name/")));
    CHECK(left_out(path("Vendor - VST - Name2/x.so")));
    CHECK(left_out(path("Other/x.so")));
    CHECK(left_out(path("x.so")));
    CHECK(left_out(path("Vendor - VST - Name/../x.so")));
    CHECK(left_out(path("Vendor - VST - Name/./x.so")));
    CHECK(left_out(path("/Vendor - VST - Name/x.so")));
    CHECK(left_out(path("Vendor - VST - Name/a:b.so")));
    CHECK(kept(path("Vendor - VST - Name/sub/x.so")));
}

void panels() {
    const std::string url = "\"https://github.com/o/panels/releases/download/v1/p.zip\"", sha = quoted(std::string(64, 'c'));
    const auto with = [&](const std::string& panels_json) {
        return "\"format\": 1, \"serial\": 3, \"panels\": " + panels_json;
    };
    const auto good = read_ok(list_json({entry_json("a", {{"panel", "\"P\""}})}, with("{\"url\": " + url + ", \"sha256\": " + sha + ", \"size\": 77}")));
    CHECK_EQ(good.panels.url, std::string("https://github.com/o/panels/releases/download/v1/p.zip"));
    CHECK_EQ(good.panels.sha256, std::string(64, 'c'));
    CHECK_EQ(good.panels.size, uint64_t(77));
    for (const auto& bad : {std::string("{\"url\": \"http://github.com/x\", \"sha256\": ") + sha + ", \"size\": 77}",
                            "{\"url\": " + url + ", \"sha256\": \"abc\", \"size\": 77}",
                            "{\"url\": " + url + ", \"sha256\": " + sha + ", \"size\": 0}",
                            "{\"url\": " + url + ", \"sha256\": " + sha + "}",
                            "{\"url\": " + url + ", \"size\": 77}",
                            "{\"sha256\": " + sha + ", \"size\": 77}",
                            std::string("[]"), std::string("null"), std::string("\"x\""), std::string("{}"), std::string("5")}) {
        // Where it is bad it is empty, and the entries stay, each in its place, panel names too.
        const auto list = read_ok(list_json({entry_json("a", {{"panel", "\"P\""}}), entry_json("b")}, with(bad)));
        CHECK(list.panels.url.empty() && list.panels.sha256.empty() && list.panels.size == 0);
        CHECK_EQ(list.entries.size(), size_t(2));
        CHECK_EQ(list.entries[0].panel, std::string("P"));
        CHECK_EQ(list.entries[1].id, std::string("b"));
    }
    const auto none = read_ok(list_json({entry_json("a")}));
    CHECK(none.panels.url.empty() && none.entries.size() == 1);
}

// Truncated, flipped and shuffled copies of the real list never make the reader crash (each is run under -fsanitize
// where the build has it); whatever it returns holds its rules.
void hostile_bytes(const std::string& json) {
    unsigned state = 12345;
    const auto next = [&] { return state = state * 1664525u + 1013904223u; };
    for (int round = 0; round < 400; ++round) {
        std::string copy = json;
        switch (round % 4) {
        case 0: copy.resize(next() % copy.size()); break;
        case 1: for (int i = 0; i < 8; ++i) copy[next() % copy.size()] = char(next()); break;
        case 2: copy.erase(next() % copy.size(), next() % 200); break;
        default: copy.insert(next() % copy.size(), std::string(1 + next() % 20, "{}[]\",:\\ \0"[next() % 10])); break;
        }
        store::List list;
        std::string why;
        if (store::read_list(copy, list, why)) {
            CHECK(list.entries.size() <= store::most_entries);
            for (const auto& e : list.entries) {
                CHECK(!e.id.empty());
                CHECK(e.url.rfind("https://github.com/", 0) == 0);
                CHECK_EQ(e.sha256.size(), size_t(64));
                CHECK(e.folder.find("..") == std::string::npos && e.folder[0] != '/');
                CHECK(e.library.path.rfind(e.folder + "/", 0) == 0);
            }
        } else {
            CHECK(!why.empty());
        }
    }
}

void shared_folders() {
    const auto lib = [](const std::string& folder) {
        return "{\"path\": \"" + folder + "/x.so\", \"size\": 5, \"sha256\": \"" + std::string(64, 'b') + "\"}";
    };
    const auto at = [&](const std::string& id, const std::string& folder, const std::string& panel = "") {
        return entry_json(id, {{"folder", quoted(folder)}, {"library", lib(folder)}, {"panel", quoted(panel)}});
    };
    const auto ids = [](const store::List& list) {
        std::string out;
        for (const auto& e : list.entries) out += e.id + " ";
        return out;
    };
    CHECK_EQ(ids(read_ok(list_json({at("a", "F"), at("b", "F")}))), std::string("a "));
    CHECK_EQ(ids(read_ok(list_json({at("a", "Folder"), at("b", "fOLDER")}))), std::string("a "));
    CHECK_EQ(ids(read_ok(list_json({at("a", "F"), at("b", "F/Inner")}))), std::string("a "));
    CHECK_EQ(ids(read_ok(list_json({at("a", "F/Inner"), at("b", "F")}))), std::string("a "));
    CHECK_EQ(ids(read_ok(list_json({at("a", "F"), at("b", "F/Inner"), at("c", "G")}))), std::string("a c "));
    // Beside each other, or a name that only starts the same, they stay.
    CHECK_EQ(ids(read_ok(list_json({at("a", "G/A"), at("b", "G/B"), at("c", "G/A2"), at("d", "G2")}))), std::string("a b c d "));
    // A copy made by hand is looked for directly in Plugins, under the folder's last name: one entry's alone.
    CHECK_EQ(ids(read_ok(list_json({at("a", "G/Good"), at("b", "gOOD"), at("c", "H/Good"), at("d", "Other")}))), std::string("a d "));
    CHECK_EQ(ids(read_ok(list_json({at("a", "Good"), at("b", "G/Good")}))), std::string("a "));
    // The same panel twice: the later entry stays, with none.
    const auto panels = read_ok(list_json({at("a", "A", "P"), at("b", "B", "p"), at("c", "C", "Q")}));
    CHECK_EQ(panels.entries.size(), size_t(3));
    CHECK_EQ(panels.entries[0].panel, std::string("P"));
    CHECK_EQ(panels.entries[1].panel, std::string());
    CHECK_EQ(panels.entries[2].panel, std::string("Q"));
}

bool empty_folder(const std::string& folder) { return fs::is_empty(folder); }

void signatures(const fs::path& fixtures, const std::string& run) {
    const auto key = slurp(fixtures / "key.pem"), other = slurp(fixtures / "other-key.pem");
    const auto message = slurp(fixtures / "message.json"), signature = slurp(fixtures / "message.sig");
    CHECK_EQ(signature.size(), size_t(64));
    CHECK(store::signature_ok(message, signature, key.c_str(), run));
    CHECK(empty_folder(run));
    // Run again: a second folder, as the first is gone.
    CHECK(store::signature_ok(message, signature, key.c_str(), run));
    CHECK(empty_folder(run));
    // One byte of the list changed, or a byte added or dropped.
    for (size_t at : {size_t(0), message.size() / 2, message.size() - 1}) {
        auto changed = message;
        changed[at] ^= 1;
        CHECK(!store::signature_ok(changed, signature, key.c_str(), run));
    }
    CHECK(!store::signature_ok(message + "\n", signature, key.c_str(), run));
    CHECK(!store::signature_ok(message.substr(1), signature, key.c_str(), run));
    CHECK(!store::signature_ok("", signature, key.c_str(), run));
    // One byte of the signature changed.
    for (size_t at : {size_t(0), size_t(31), size_t(63)}) {
        auto changed = signature;
        changed[at] ^= 0x80;
        CHECK(!store::signature_ok(message, changed, key.c_str(), run));
    }
    // Another key, a broken key, no key.
    CHECK(!store::signature_ok(message, signature, other.c_str(), run));
    CHECK(!store::signature_ok(message, signature, "not a key", run));
    CHECK(!store::signature_ok(message, signature, "", run));
    CHECK(!store::signature_ok(message, signature, nullptr, run));
    // No signature, a short one, a long one.
    CHECK(!store::signature_ok(message, "", key.c_str(), run));
    CHECK(!store::signature_ok(message, signature.substr(0, 63), key.c_str(), run));
    CHECK(!store::signature_ok(message, signature + "x", key.c_str(), run));
    CHECK(!store::signature_ok(message, std::string(64, '\0'), key.c_str(), run));
    // Names and bytes that a shell would take for something: nothing is run but openssl.
    CHECK(!store::signature_ok("$(touch " + run + "/pwned)", signature, key.c_str(), run));
    CHECK(empty_folder(run));
    // No folder to run in: false, and nothing is made elsewhere.
    CHECK(!store::signature_ok(message, signature, key.c_str(), run + "/missing"));
    CHECK(!store::signature_ok(message, signature, key.c_str(), ""));
    CHECK(empty_folder(run));
    const char* program = std::getenv("MELODEE_OPENSSL");
    const std::string saved_program = program ? program : "", saved_path = std::getenv("PATH") ? std::getenv("PATH") : "";
    // A program that never ends: killed at the limit, false, nothing left.
    {
        const std::string sleeper = run + "/../sleeper.sh";
        std::ofstream(sleeper) << "#!/bin/sh\nsleep 30\n";
        fs::permissions(sleeper, fs::perms::owner_all);
        setenv("MELODEE_OPENSSL", sleeper.c_str(), 1);
        store::signature_timeout_ms = 300;
        const auto start = std::chrono::steady_clock::now();
        CHECK(!store::signature_ok(message, signature, key.c_str(), run));
        CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(5));
        store::signature_timeout_ms = 10000;
        CHECK(empty_folder(run));
        fs::remove(sleeper);
        if (program) setenv("MELODEE_OPENSSL", saved_program.c_str(), 1); else unsetenv("MELODEE_OPENSSL");
    }
    // No openssl: false, never true.
    setenv("MELODEE_OPENSSL", (run + "/none").c_str(), 1);
    CHECK(!store::signature_ok(message, signature, key.c_str(), run));
    CHECK(empty_folder(run));
    setenv("MELODEE_OPENSSL", "no-such-openssl-here", 1);
    CHECK(!store::signature_ok(message, signature, key.c_str(), run));
    unsetenv("MELODEE_OPENSSL");
    setenv("PATH", run.c_str(), 1);
    CHECK(!store::signature_ok(message, signature, key.c_str(), run));
    CHECK(empty_folder(run));
    // Only the exit status counts: a program that fails is false.
    setenv("PATH", saved_path.c_str(), 1);
    setenv("MELODEE_OPENSSL", "false", 1);
    CHECK(!store::signature_ok(message, signature, key.c_str(), run));
    CHECK(empty_folder(run));
    if (program) setenv("MELODEE_OPENSSL", saved_program.c_str(), 1); else unsetenv("MELODEE_OPENSSL");
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "usage: list_tests FIXTURES RUN" << std::endl;
        return 2;
    }
    const fs::path fixtures = argv[1];
    const std::string run = argv[2];
    real_list(fixtures, run);
    whole_list();
    the_cap();
    ids_and_fields();
    urls_and_hashes();
    paths();
    shared_folders();
    panels();
    hostile_bytes(slurp(fixtures / "plugins.json"));
    signatures(fixtures, run);
    std::cout << (failures ? "FAILED: " + std::to_string(failures) + " checks" : std::string("all checks passed")) << std::endl;
    return failures ? 1 : 0;
}
