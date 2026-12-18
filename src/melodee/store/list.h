// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Ellic Studio's plug-in list as ellicstudio.com serves it (/releases/list/plugins.json, signed with Melodee's
// release key, the signature beside it as plugins.json.sig): the plug-ins whose release zips Melodee can install.
// Text in, values out: no network and no card here. Every byte comes from the internet, so read_list() is only to be
// called on text signature_ok() has accepted, and still takes nothing on trust: an entry whose url, hash, id or
// names could do harm (a path out of Melodee/Plugins, a name the card cannot hold, a link that is not GitHub's) is
// left out whole.
namespace store {

// What a list is read to at the most: its entries (the rest is left out) and its text in bytes (a longer one is
// refused before it is parsed).
constexpr size_t most_entries = 4096, most_bytes = 8 << 20;

struct Library {
    std::string path, sha256; // path: in Melodee/Plugins, inside the entry's folder
    uint64_t size = 0;        // of the main library; with sha256, how an installed copy is known to be this version
};
struct Entry {
    // type: "instrument", "effect" or "midi-fx"; group: empty, or the folder the effect is listed in
    // ("GreasyCratez"); url: the release zip on GitHub, or the plug-in's one file there (single_file()), with its
    // sha256 and size; card: bytes once unpacked; folder: relative to
    // Melodee/Plugins; needs: the ids of entries installed before it, separated by commas or spaces (a word that is no
    // other entry's id is passed over: store.h); panel: one folder name in Melodee/Plugin Screens, or empty (panels.url
    // is the zip it comes in).
    std::string id, name, about, author, type, group, version, licence, url, sha256, folder, needs, panel;
    uint64_t size = 0, card = 0;
    std::vector<std::string> keep; // folders relative to `folder` that an update leaves as the user has them
    Library library;
};
struct List {
    int64_t serial = 0; // a list with a lower one than the one held is not used
    std::vector<Entry> entries;
    // The zip the panels are in; empty where the list's is missing or bad (the entries stay).
    struct { std::string url, sha256; uint64_t size = 0; } panels;
};

// False with `why` when `json` is no list of a format Melodee reads: not JSON, no `entries`, no `serial`, or a
// `format` newer than 1 ("Update Melodee to see this list"). Hostile input of any shape is safe. Otherwise true, and
// `out` holds the entries that passed (an entry whose folder is one an earlier entry's is, or is inside or around it,
// or whose folder has the last name of an earlier entry's, in any letter case, is left out; a panel an earlier entry
// names is cleared): ids unique and made of lower-case letters, digits and dashes (the first of an id is kept), a url
// on https://github.com/, 64-digit hashes, folder and library.path under Melodee/Plugins and keep under folder, with
// no absolute path, "..", or name the card's exFAT cannot hold in them.
bool read_list(const std::string& json, List& out, std::string& why);

// Whether an entry's url is its library alone, not a zip: a release that is one .clap or .so. read_list() takes one
// only where the file's name is library.path's, directly in folder, with the library's size and SHA-256.
bool single_file(const Entry& e);

// What read_list() takes an id, a path and a name by, for what installs an entry too (plugin_installer.h). id_ok():
// lower-case letters, digits and dashes. path_ok(): relative, each name in it one exFAT can hold, none "." or "..".
// folded(): a name as exFAT compares it, without regard to case.
bool id_ok(const std::string& id);
bool path_ok(const std::string& path);
std::string folded(const std::string& name);

// Whether `signature` (the 64 raw bytes of an Ed25519 signature) is of `json` under the public key `key_pem`. Runs
// `openssl pkeyutl -verify -pubin -rawin`, as base/install/sd-update.sh does: it writes the three to a new folder
// (mode 0700) in `run_folder`, which must exist, and removes it afterwards. $MELODEE_OPENSSL, where set, names the
// program instead of "openssl" (the tests'). False for anything but a clean pass: a bad or empty signature, no
// openssl, no room to write, or a program that has not ended after signature_timeout_ms (it is killed).
inline int signature_timeout_ms = 10000; // a test shortens it
bool signature_ok(const std::string& json, const std::string& signature, const char* key_pem, const std::string& run_folder);

} // namespace store
