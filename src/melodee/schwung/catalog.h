// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <cstddef>
#include <string>
#include <vector>

// Schwung's catalog as Schwung Manager reads it (its schwung-manager at v1.10.0): the module list
// (module-catalog.json), what the catalog site knows of each module's releases (release-metadata.json), a module's
// own release.json, the version compare and the update rule, and which modules Melodee can host. Text in, values
// out: no file and no network here. Every byte comes from the internet: an entry that names no id, or an id no
// folder may have, is left out; a field a URL could not carry is left empty.
namespace schwung {

// The Schwung release Melodee carries Schwung's code from (src/melodee/dependencies.py, SCHWUNG_VERSION): a module's
// min_host_version is compared with it.
constexpr const char* host_version = "1.10.0";
// What a catalog is read to at the most: its modules (Schwung's has some 200; the rest is left out), the modules one
// module needs (one with more is not supported), and how deep needs are followed (install_order()).
constexpr size_t most_modules = 4096, most_needs = 64;

struct CatalogModule {
    std::string id, name, description, author, type, subcategory, repo, branch, asset, min_host, requires_text;
    std::vector<std::string> tags, needs; // needs: requires_modules
    std::string latest, published;        // release-metadata.json's, when it has them
    // Each release the catalog site saw (release-metadata.json's releases[]): the version as module.json writes it
    // (the tag without its "v") and when it was published (RFC 3339, UTC), for update_available().
    struct Dated { std::string version, published; };
    std::vector<Dated> releases;
};
struct Catalog { int version = 0; std::vector<CatalogModule> modules; std::string taxonomy_json; };
// False with `why` when `json` is no catalog. Metadata may be empty or broken: the catalog is read without it (no
// latest, no dates). `latest` is the stable channel's version, without a leading "v".
bool read_catalog(const std::string& json, const std::string& metadata_json, Catalog& out, std::string& why);
const CatalogModule* find_module(const Catalog& catalog, const std::string& id);

struct Release { std::string version, url; };
// A module's release.json: the stable channel's (channels.stable, else the top-level version and download_url),
// from the multi-module shape too (modules.<id>). False when it names no download for this module.
bool read_release(const std::string& release_json, const CatalogModule& module, Release& out);
// What Schwung Manager falls back to without one: releases/latest/download/<asset> of the module's repository, with
// no version (module.json's own is kept). An empty url where the catalog's repository or asset cannot be one.
Release latest_asset(const CatalogModule& module);

// <0, 0, >0 as `a` is older, the same as, or newer than `b` (module_channel.go versionNewer(): numbers by dots, a
// prerelease of a version older than the version itself).
int compare_versions(const std::string& a, const std::string& b);
// When `version` of this module was published, from the catalog site's list; empty when it cannot be dated.
std::string published_at(const CatalogModule& module, const std::string& version);
// Whether the catalog's latest supersedes what is installed (module_channel.go updateAvailable()): by publish date
// where both can be dated (`installed_at`: the installed version's, published_at()), else by version.
bool update_available(const std::string& installed, const std::string& installed_at, const CatalogModule& module);

enum class Support { Yes, MoveOnly, NotWorking };
// Whether Melodee can host it, and why not: sound generators, audio and MIDI effects can; tools and overtake modules
// take over the Move's pads and screen (Move only); one needing more than most_needs others, a min_host_version newer
// than host_version, or a module on the short list of those found not to work here (catalog.cpp), cannot.
Support support_of(const CatalogModule& module, std::string& why);
// The folder a kind installs to (main.go getInstallSubdir()), of the three Melodee hosts: "sound_generators",
// "audio_fx", "midi_fx"; null for the others.
const char* folder_of(const std::string& type);
// An id a module's folder can be named by on the card, and in a URL: letters, digits, '.', '_' and '-', not starting
// or ending with '.' (Linux's exFAT drops a last one: "fake." would be "fake"), at most 100 bytes.
bool valid_id(const std::string& id);

} // namespace schwung
