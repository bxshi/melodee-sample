// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/store/list.h"
#include <juce_core/juce_core.h>
#include <fcntl.h>
#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cmath>
#include <cstdlib>
#include <thread>
#include <unordered_set>
#include <utility>

extern char** environ;

namespace store {
namespace {

// What one entry keeps at the most, and how deep a list may nest (its own is three: list, entry, library).
constexpr size_t most_id = 100, most_name = 128, most_free_text = 1024, most_version = 64, most_url = 2048, most_path = 1024, most_keep = 64;
constexpr int most_depth = 16;
constexpr size_t signature_bytes = 64; // Ed25519's

juce::var parse(const std::string& text) {
    juce::var value;
    if (text.empty() || !juce::JSON::parse(juce::String::fromUTF8(text.data(), int(text.size())), value).wasOk()) return {};
    return value;
}
const juce::var& field(const juce::var& object, const char* name) { return object[juce::Identifier(name)]; }

// The parser recurses once a level, so text nested far deeper than any list is can end it. Counted outside strings.
bool nested_too_deep(const std::string& text) {
    int depth = 0;
    bool in_string = false, escaped = false;
    for (char c : text) {
        if (in_string) {
            escaped = !escaped && c == '\\';
            in_string = escaped || c != '"';
        } else if (c == '"') {
            in_string = true;
            escaped = false;
        } else if (c == '[' || c == '{') {
            if (++depth > most_depth) return true;
        } else if (c == ']' || c == '}') {
            --depth;
        }
    }
    return false;
}

// A field that is a string, or not there. False for any other kind: the entry is not one to trust.
bool optional_text(const juce::var& object, const char* name, std::string& out) {
    out.clear();
    const auto& value = field(object, name);
    if (value.isVoid()) return true;
    if (!value.isString()) return false;
    out = value.toString().toStdString();
    return true;
}
// At most `most` bytes, cut where a character begins, a control character as a space (text a screen will show).
std::string shown(std::string text, size_t most) {
    if (text.size() > most) {
        size_t at = most;
        while (at > 0 && (static_cast<unsigned char>(text[at]) & 0xc0) == 0x80) --at;
        text.resize(at);
    }
    for (auto& c : text)
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f) c = ' ';
    return text;
}
// A whole number from 0 up, as JSON writes one (7 or 7.0); not a string, a fraction, a negative or beyond 2^53.
bool whole(const juce::var& value, uint64_t& out) {
    if (value.isInt() || value.isInt64()) {
        const auto number = juce::int64(value); // not int64_t: on Linux it is another type, and the cast ambiguous
        if (number < 0) return false;
        out = uint64_t(number);
        return true;
    }
    if (!value.isDouble()) return false;
    const double number = value;
    if (!(number >= 0 && number <= 9007199254740992.0) || number != std::floor(number)) return false;
    out = uint64_t(number);
    return true;
}

// One name exFAT can hold (and the card's Linux driver as well): not empty, "." or "..", no control character, none
// of / \ : * ? " < > |, not ending in a space or a dot, at most 255 UTF-16 units.
bool name_ok(const std::string& name) {
    if (name.empty() || name == "." || name == ".." || name.back() == ' ' || name.back() == '.') return false;
    size_t units = 0;
    for (unsigned char c : name) {
        if (c < 0x20 || c == 0x7f) return false;
        switch (c) {
        case '/': case '\\': case ':': case '*': case '?': case '"': case '<': case '>': case '|': return false;
        default: break;
        }
        if ((c & 0xc0) != 0x80) units += c >= 0xf0 ? 2 : 1; // a four-byte character is two units
    }
    return units <= 255;
}
// Where a release zip is: GitHub's, in characters a URL and a request line carry as they are.
bool url_ok(const std::string& url) {
    static const std::string github = "https://github.com/";
    if (url.size() <= github.size() || url.size() > most_url || url.compare(0, github.size(), github) != 0) return false;
    for (unsigned char c : url)
        if (c <= 0x20 || c >= 0x7f || c == '\\' || c == '"' || c == '<' || c == '>') return false;
    return true;
}
// 64 hexadecimal digits, kept in lower case.
bool sha256_ok(std::string& hash) {
    if (hash.size() != 64) return false;
    for (auto& c : hash) {
        if (c >= 'A' && c <= 'F') c = char(c - 'A' + 'a');
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}
bool version_ok(const std::string& version) {
    if (version.empty() || version.size() > most_version) return false;
    for (unsigned char c : version)
        if (c <= 0x20 || c >= 0x7f) return false;
    return true;
}

} // namespace

bool single_file(const Entry& e) {
    const auto name = e.url.substr(e.url.rfind('/') + 1);
    return !(name.size() > 4 && folded(name.substr(name.size() - 4)) == ".zip");
}

namespace {

// One entry, or false where anything in it is not to be trusted.
bool read_entry(const juce::var& value, Entry& e) {
    if (!value.isObject()) return false;
    std::string name, about, author, licence, needs;
    if (!optional_text(value, "id", e.id) || !id_ok(e.id)) return false;
    if (!optional_text(value, "name", name) || !optional_text(value, "about", about) || !optional_text(value, "author", author) ||
        !optional_text(value, "licence", licence) || !optional_text(value, "needs", needs))
        return false;
    e.name = shown(name, most_name);
    e.about = shown(about, most_free_text);
    e.author = shown(author, most_name);
    e.licence = shown(licence, most_version);
    e.needs = shown(needs, most_free_text);
    if (e.name.find_first_not_of(' ') == std::string::npos) return false;
    if (!optional_text(value, "type", e.type) || (e.type != "instrument" && e.type != "effect" && e.type != "midi-fx")) return false;
    if (!optional_text(value, "group", e.group) || (!e.group.empty() && !name_ok(e.group))) return false;
    if (!optional_text(value, "version", e.version) || !version_ok(e.version)) return false;
    if (!optional_text(value, "url", e.url) || !url_ok(e.url)) return false;
    if (!optional_text(value, "sha256", e.sha256) || !sha256_ok(e.sha256)) return false;
    if (!whole(field(value, "size"), e.size) || e.size == 0 || !whole(field(value, "card"), e.card)) return false;
    if (!optional_text(value, "folder", e.folder) || !path_ok(e.folder)) return false;
    // A copy is known to be this version by its main library, which sits in the entry's folder.
    const auto& library = field(value, "library");
    if (!library.isObject() || !optional_text(library, "path", e.library.path) || !optional_text(library, "sha256", e.library.sha256)) return false;
    if (!sha256_ok(e.library.sha256) || !whole(field(library, "size"), e.library.size)) return false;
    if (!path_ok(e.library.path) || e.library.path.size() <= e.folder.size() + 1 || e.library.path.compare(0, e.folder.size() + 1, e.folder + "/") != 0)
        return false;
    // One file for a release: it is the library, under its own name, and the library's hash and size are the file's.
    if (single_file(e) && (e.url.substr(e.url.rfind('/') + 1) != e.library.path.substr(e.folder.size() + 1) ||
                           e.library.size != e.size || e.library.sha256 != e.sha256))
        return false;
    const auto& keep = field(value, "keep");
    if (!keep.isVoid()) {
        const auto* names = keep.getArray();
        if (!names || names->size() > int(most_keep)) return false;
        for (const auto& one : *names) {
            if (!one.isString() || !path_ok(one.toString().toStdString())) return false;
            e.keep.push_back(one.toString().toStdString());
        }
    }
    // One folder name, so it cannot be a path to anywhere.
    if (!optional_text(value, "panel", e.panel) || (!e.panel.empty() && !name_ok(e.panel))) return false;
    return true;
}

// The zip the panels are in, or nothing.
void read_panels(const juce::var& value, decltype(List::panels)& out) {
    out = {};
    if (!value.isObject()) return;
    decltype(List::panels) panels;
    if (!optional_text(value, "url", panels.url) || !url_ok(panels.url) || !optional_text(value, "sha256", panels.sha256) ||
        !sha256_ok(panels.sha256) || !whole(field(value, "size"), panels.size) || panels.size == 0)
        return;
    out = std::move(panels);
}

// A folder made for one check, and gone after it, whatever happened.
class PrivateFolder {
public:
    explicit PrivateFolder(const std::string& inside) {
        if (inside.empty()) return;
        std::string pattern = inside + "/store-list-XXXXXX"; // mkdtemp makes it mode 0700
        if (mkdtemp(&pattern[0])) path_ = pattern;
    }
    PrivateFolder(const PrivateFolder&) = delete;
    PrivateFolder& operator=(const PrivateFolder&) = delete;
    ~PrivateFolder() {
        if (path_.empty()) return;
        for (const char* name : {"list", "signature", "key.pem"}) unlink(file(name).c_str());
        rmdir(path_.c_str());
    }
    bool ok() const { return !path_.empty(); }
    std::string file(const char* name) const { return path_ + "/" + name; }
    // `data` as a new file, mode 0600; false if any of it did not reach the file.
    bool write(const char* name, const std::string& data) const {
        const int fd = open(file(name).c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd < 0) return false;
        size_t done = 0;
        bool ok = true;
        while (ok && done < data.size()) {
            const auto n = ::write(fd, data.data() + done, data.size() - done);
            if (n < 0 && errno == EINTR) continue;
            ok = n > 0;
            if (ok) done += size_t(n);
        }
        return close(fd) == 0 && ok;
    }

private:
    std::string path_;
};

} // namespace

bool id_ok(const std::string& id) {
    if (id.empty() || id.size() > most_id) return false;
    for (unsigned char c : id)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
    return true;
}
bool path_ok(const std::string& path) {
    if (path.empty() || path.size() > most_path) return false;
    size_t from = 0;
    for (;;) {
        const auto slash = path.find('/', from);
        if (!name_ok(path.substr(from, slash == std::string::npos ? std::string::npos : slash - from))) return false;
        if (slash == std::string::npos) return true;
        from = slash + 1;
    }
}
std::string folded(const std::string& name) { return juce::String::fromUTF8(name.data(), int(name.size())).toLowerCase().toStdString(); }

bool read_list(const std::string& json, List& out, std::string& why) {
    out = {};
    why.clear();
    if (json.size() > most_bytes || nested_too_deep(json)) { why = "the list cannot be read: it is too large or too deeply nested"; return false; }
    const auto list = parse(json);
    if (!list.isObject()) { why = "the list cannot be read"; return false; }
    uint64_t format = 0, serial = 0;
    if (!whole(field(list, "format"), format) || format == 0) { why = "the list says no format"; return false; }
    if (format > 1) { why = "Update Melodee to see this list"; return false; }
    if (!whole(field(list, "serial"), serial) || serial > uint64_t(INT64_MAX)) { why = "the list has no serial"; return false; }
    const auto* entries = field(list, "entries").getArray();
    if (!entries) { why = "the list names no plug-ins"; return false; }
    out.serial = int64_t(serial);
    read_panels(field(list, "panels"), out.panels);
    std::unordered_set<std::string> ids, panels; // the first entry of an id is the one kept
    std::unordered_set<std::string> last_names;   // folded: a copy made by hand is looked for in Plugins under it
    std::vector<std::string> folders;             // folded: exFAT does not tell "A" from "a"
    for (const auto& item : *entries) {
        if (out.entries.size() >= most_entries) break;
        Entry entry;
        if (!read_entry(item, entry) || !ids.insert(entry.id).second) continue;
        // An install replaces a whole folder, so no two entries may share one, or hold one inside another.
        const auto folder = folded(entry.folder);
        bool shared = false;
        for (const auto& other : folders)
            shared = shared || other == folder || other.compare(0, folder.size() + 1, folder + "/") == 0 ||
                     folder.compare(0, other.size() + 1, other + "/") == 0;
        if (shared || !last_names.insert(folder.substr(folder.rfind('/') + 1)).second) continue;
        folders.push_back(folder);
        if (!entry.panel.empty() && !panels.insert(folded(entry.panel)).second) entry.panel.clear();
        out.entries.push_back(std::move(entry));
    }
    return true;
}

bool signature_ok(const std::string& json, const std::string& signature, const char* key_pem, const std::string& run_folder) {
    if (!key_pem || !*key_pem || json.empty() || signature.size() != signature_bytes) return false;
    const PrivateFolder folder(run_folder);
    if (!folder.ok() || !folder.write("list", json) || !folder.write("signature", signature) || !folder.write("key.pem", key_pem)) return false;
    const char* env = std::getenv("MELODEE_OPENSSL");
    const std::string program = env && *env ? env : "openssl";
    const std::string list = folder.file("list"), sig = folder.file("signature"), key = folder.file("key.pem");
    // As base/install/sd-update.sh checks a release; no shell reads any of it.
    const char* const args[] = {program.c_str(), "pkeyutl", "-verify", "-pubin", "-inkey", key.c_str(), "-rawin",
                                "-in", list.c_str(), "-sigfile", sig.c_str(), nullptr};
    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions) != 0) return false;
    bool ready = true;
    for (int fd = 0; fd <= 2; ++fd) ready = ready && posix_spawn_file_actions_addopen(&actions, fd, "/dev/null", fd == 0 ? O_RDONLY : O_WRONLY, 0) == 0;
    pid_t pid = 0;
    const bool started = ready && posix_spawnp(&pid, program.c_str(), &actions, nullptr, const_cast<char* const*>(args), environ) == 0;
    posix_spawn_file_actions_destroy(&actions);
    if (!started) return false;
    // Waits up to signature_timeout_ms; a program still running then is killed and reaped.
    int status = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(signature_timeout_ms);
    for (;;) {
        const pid_t done = waitpid(pid, &status, WNOHANG);
        if (done == pid) return WIFEXITED(status) && WEXITSTATUS(status) == 0;
        if (done < 0 && errno != EINTR) return false;
        if (std::chrono::steady_clock::now() >= deadline) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    kill(pid, SIGKILL);
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    return false;
}

} // namespace store
