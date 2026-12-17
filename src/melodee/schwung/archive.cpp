// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/schwung/archive.h"
// JUCE's own zlib (its juce_core_zlib), used directly: its gzip stream class cannot tell a stream cut short, or one
// whose check fails, from one that ended.
#include <juce_core/zip/juce_zlib.h>
#include <fcntl.h>
#include <locale.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <wctype.h>
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <map>
#include <unordered_map>
#include <vector>

namespace schwung {
namespace {

namespace fs = std::filesystem;

// What one module's archive can be. Schwung's largest modules unpack to some hundred MB.
constexpr uint64_t most_bytes = 4ull << 30;
constexpr unsigned most_entries = 20000;          // files, folders and links, copies of links among them
constexpr unsigned most_headers = 3 * most_entries; // with pax headers and GNU long names
constexpr size_t most_path = 1024, most_name = 255, most_depth = 32; // exFAT: 255 characters a name
constexpr size_t most_meta = 64 << 10;            // a pax header, a GNU long name
constexpr size_t most_names = 8 << 20;            // the names kept to tell two that are one on the card
constexpr uint64_t most_skipped = 16 << 20;       // data of entries not written (a pax global header, a folder's)
constexpr uint64_t most_trailing = 1 << 20;       // after the archive's end, up to its gzip check
constexpr unsigned most_hops = 16;                // links followed to what they lead to
constexpr size_t block = 512;

// A name in a reason a person reads: control characters as '?', at most 200 bytes.
std::string shown(const std::string& name) {
    std::string out;
    for (unsigned char c : name) {
        if (out.size() >= 200) return out + "...";
        out += c < 0x20 || c == 0x7f ? '?' : char(c);
    }
    return out;
}

// UTF-8 into code points: false where it is not (overlong, surrogates, past U+10FFFF), as exFAT stores UTF-16.
bool decode(const std::string& text, std::vector<char32_t>& out) {
    out.clear();
    for (size_t at = 0; at < text.size();) {
        const unsigned char lead = text[at];
        const int more = lead < 0x80 ? 0 : (lead >> 5) == 6 ? 1 : (lead >> 4) == 14 ? 2 : (lead >> 3) == 30 ? 3 : -1;
        if (more < 0 || at + size_t(more) + 1 > text.size()) return false;
        char32_t c = more == 0 ? lead : more == 1 ? lead & 0x1f : more == 2 ? lead & 0x0f : lead & 0x07;
        for (int n = 1; n <= more; ++n) {
            const unsigned char next = text[at + n];
            if ((next & 0xc0) != 0x80) return false;
            c = (c << 6) | (next & 0x3f);
        }
        static constexpr char32_t least[] {0, 0x80, 0x800, 0x10000};
        if (c < least[more] || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff)) return false;
        out.push_back(c);
        at += size_t(more) + 1;
    }
    return true;
}
void encode(char32_t c, std::string& out) {
    if (c < 0x80) out += char(c);
    else if (c < 0x800) { out += char(0xc0 | (c >> 6)); out += char(0x80 | (c & 0x3f)); }
    else if (c < 0x10000) { out += char(0xe0 | (c >> 12)); out += char(0x80 | ((c >> 6) & 0x3f)); out += char(0x80 | (c & 0x3f)); }
    else { out += char(0xf0 | (c >> 18)); out += char(0x80 | ((c >> 12) & 0x3f)); out += char(0x80 | ((c >> 6) & 0x3f)); out += char(0x80 | (c & 0x3f)); }
}

// A path as exFAT compares it: its up-case table is Unicode's simple upper case of each UTF-16 unit (the BMP).
std::string folded(const std::string& path) {
    static const locale_t utf8 = newlocale(LC_CTYPE_MASK, "C.UTF-8", locale_t(nullptr));
    std::vector<char32_t> points;
    if (!decode(path, points)) return path;
    std::string out;
    for (char32_t c : points) {
        if (c <= 0xffff) c = utf8 ? char32_t(towupper_l(wint_t(c), utf8)) : c < 0x80 ? char32_t(std::toupper(int(c))) : c;
        encode(c, out);
    }
    return out;
}

// Why exFAT cannot hold `name` as one name of a path, empty when it can (its forbidden characters; Linux's exFAT
// drops a name's last dots, so "a." would be another name than the archive's).
std::string unholdable(const std::string& name) {
    if (name.size() > most_name) return "a name longer than the card holds";
    std::vector<char32_t> points;
    if (!decode(name, points)) return "a name that is not UTF-8";
    for (char32_t c : points) {
        if (c < 0x20 || c == 0x7f) return "a control character in a name";
        if (c < 0x80 && std::strchr("\"*:<>?\\|", int(c))) return std::string("'") + char(c) + "', which the card cannot hold in a name";
    }
    if (name.back() == '.') return "a name ending in '.', which the card drops";
    return {};
}

std::string text_field(const unsigned char* at, size_t size) {
    return std::string(reinterpret_cast<const char*>(at), size_t(std::find(at, at + size, 0) - at));
}
// A header's number: octal, or base-256 (GNU, star) for what octal cannot hold.
bool number(const unsigned char* at, size_t size, uint64_t& out) {
    out = 0;
    if (at[0] & 0x80) {
        if (at[0] != 0x80) return false; // negative
        for (size_t n = 1; n < size; ++n) {
            if (out >> 56) return false;
            out = (out << 8) | at[n];
        }
        return true;
    }
    size_t n = 0;
    while (n < size && at[n] == ' ') ++n;
    for (; n < size && at[n] >= '0' && at[n] <= '7'; ++n) {
        if (out >> 60) return false;
        out = out * 8 + uint64_t(at[n] - '0');
    }
    for (; n < size; ++n)
        if (at[n] != ' ' && at[n] != 0) return false;
    return true;
}
bool checksum_ok(const unsigned char* header) {
    uint64_t stored = 0;
    if (!number(header + 148, 8, stored)) return false;
    uint64_t plain = 0;
    int64_t as_signed = 0; // old tars summed signed chars
    for (size_t n = 0; n < block; ++n) {
        const unsigned char c = n >= 148 && n < 156 ? ' ' : header[n];
        plain += c;
        as_signed += static_cast<signed char>(c);
    }
    return stored == plain || int64_t(stored) == as_signed;
}
// A pax header's records ("<length> <key>=<value>\n"); false when they are not that.
bool pax_records(const std::string& data, std::map<std::string, std::string>& out) {
    for (size_t at = 0; at < data.size() && data[at] != 0;) {
        size_t length = 0, n = at;
        for (; n < data.size() && std::isdigit(static_cast<unsigned char>(data[n])) && length < data.size(); ++n) length = length * 10 + size_t(data[n] - '0');
        if (n == at || n >= data.size() || data[n] != ' ' || length < n - at + 3 || at + length > data.size() || data[at + length - 1] != '\n') return false;
        const auto record = data.substr(n + 1, at + length - n - 2);
        const auto equals = record.find('=');
        if (equals == std::string::npos) return false;
        if (equals + 1 == record.size()) out.erase(record.substr(0, equals));
        else out[record.substr(0, equals)] = record.substr(equals + 1);
        at += length;
    }
    return true;
}
std::string joined(const std::vector<std::string>& parts, size_t count) {
    std::string out;
    for (size_t n = 0; n < count && n < parts.size(); ++n) out += (n ? "/" : "") + parts[n];
    return out;
}
std::vector<std::string> split(const std::string& path) {
    std::vector<std::string> parts;
    size_t from = 0;
    for (size_t slash; (slash = path.find('/', from)) != std::string::npos; from = slash + 1) parts.push_back(path.substr(from, slash - from));
    parts.push_back(path.substr(from));
    return parts;
}

// The archive, gunzipped as it is read: a fixed buffer each way, however large it is.
class Gunzip {
public:
    explicit Gunzip(const std::string& path) : input(1 << 16) {
        file = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (file < 0) { problem = std::string("the archive cannot be read: ") + std::strerror(errno); return; }
        if (inflateInit2(&stream, 16 + MAX_WBITS) != Z_OK) { problem = "no memory to unpack it"; return; }
        made = true;
        if (!fill() || stream.avail_in < 2 || stream.next_in[0] != 0x1f || stream.next_in[1] != 0x8b) {
            if (problem.empty()) problem = "not a .tar.gz: it holds no gzip stream";
            return;
        }
        ready = true;
    }
    ~Gunzip() {
        if (made) inflateEnd(&stream);
        if (file >= 0) ::close(file);
    }
    bool ok() const { return ready; }
    bool ended() const { return finished; } // the stream ended where it should, its check made

    // Exactly `size` bytes; false where the stream ends first or is damaged (`problem`).
    bool read(unsigned char* out, size_t size) {
        if (!ready) return false;
        stream.next_out = out;
        stream.avail_out = uInt(size);
        while (stream.avail_out > 0) {
            if (finished) { problem = "the archive ends early"; return false; }
            if (stream.avail_in == 0 && !fill() && failed) return false;
            const int result = inflate(&stream, Z_NO_FLUSH);
            if (result == Z_STREAM_END) { next_member(); continue; }
            if (result == Z_OK) continue;
            if (result == Z_BUF_ERROR && stream.avail_in == 0) {
                if (!input_done) continue;
                problem = "the archive ends early";
                return false;
            }
            problem = "the archive is damaged";
            return false;
        }
        return true;
    }
    bool skip(uint64_t size) {
        unsigned char scratch[4096];
        while (size > 0) {
            const size_t n = size_t(std::min<uint64_t>(size, sizeof scratch));
            if (!read(scratch, n)) return false;
            size -= n;
        }
        return true;
    }
    // After the archive's end: the rest of the stream, so its check is made (a few blocks of padding).
    bool finish() {
        std::vector<unsigned char> scratch(1 << 16);
        uint64_t drained = 0;
        while (!finished) {
            stream.next_out = scratch.data();
            stream.avail_out = uInt(scratch.size());
            if (stream.avail_in == 0 && !fill() && failed) return false;
            const int result = inflate(&stream, Z_NO_FLUSH);
            drained += scratch.size() - stream.avail_out;
            if (drained > most_trailing) { problem = "more after the archive's end than an archive has"; return false; }
            if (result == Z_STREAM_END) { finished = true; break; }
            if (result == Z_OK || (result == Z_BUF_ERROR && stream.avail_in == 0 && !input_done)) continue;
            problem = result == Z_BUF_ERROR ? "the archive ends early" : "the archive is damaged";
            return false;
        }
        return true;
    }
    std::string problem;

private:
    bool fill() {
        if (input_done) return false;
        ssize_t got;
        do got = ::read(file, input.data(), input.size()); while (got < 0 && errno == EINTR);
        if (got <= 0) {
            input_done = true;
            if (got < 0) { failed = true; problem = std::string("the archive cannot be read: ") + std::strerror(errno); }
            return false;
        }
        stream.next_in = input.data();
        stream.avail_in = uInt(got);
        return true;
    }
    // gzip allows members one after another; anything else after one is not the archive's.
    void next_member() {
        if (stream.avail_in == 0) fill();
        if (stream.avail_in >= 2 && stream.next_in[0] == 0x1f && stream.next_in[1] == 0x8b && inflateReset(&stream) == Z_OK) return;
        finished = true;
    }
    std::vector<unsigned char> input;
    z_stream stream {};
    int file = -1;
    bool made = false, ready = false, finished = false, input_done = false, failed = false;
};

class Unpacker {
public:
    Unpacker(const std::string& archive, const std::string& into, const UnpackLimits& limits)
        : in(archive), root(into), limits(limits), buffer(1 << 16) {
        // MELODEE_SCHWUNG_FOLD=off (the tests, on exFAT): names not folded, so the card's own refusal is what is seen.
        const char* fold_setting = std::getenv("MELODEE_SCHWUNG_FOLD");
        fold = !(fold_setting && !std::strcmp(fold_setting, "off"));
    }
    bool run();
    std::string why;
    bool stopped = false, made_root = false;

private:
    enum class Kind : uint8_t { Folder, File, Link };
    struct Entry { Kind kind = Kind::File; std::string target; }; // target: a link's, as the archive gives it
    static const char* word(Kind kind) { return kind == Kind::Folder ? "folder" : kind == Kind::File ? "file" : "link"; }

    bool fail(const std::string& reason) {
        if (why.empty()) why = reason;
        return false;
    }
    bool fail_stream() { return fail(in.problem + (last.empty() ? std::string() : " (at " + shown(last) + ")")); }
    bool stopping() const { return limits.stop && limits.stop->load(std::memory_order_relaxed); }
    bool stop() {
        stopped = true;
        why = "stopped";
        return false;
    }
    bool parts_of(const std::string& name, std::vector<std::string>& parts, const std::string& what);
    bool claim(const std::string& path, Kind kind, bool& again);
    bool charge(const std::string& path, uint64_t bytes);
    bool count(const std::string& path);
    bool make_folders(const std::vector<std::string>& parts, size_t count);
    bool write_file(const std::string& path, uint64_t size, bool executable, bool again);
    bool copy_file(const std::string& from, const std::string& to, const std::string& link);
    bool copy_folder(const std::string& from, const std::string& to, const std::string& link, unsigned depth);
    bool resolve(const std::string& link, std::string& target);
    bool materialize(const std::string& link, const std::string& at, unsigned depth);
    bool skip_data(uint64_t size);

    Gunzip in;
    std::string root;
    const UnpackLimits& limits;
    std::vector<unsigned char> buffer;
    uint64_t allowed = 0, used = 0, cluster = 4096, skipped = 0;
    unsigned entries_made = 0;
    size_t name_bytes = 0;
    bool fold = true;
    std::string last; // the entry being read, for a reason
    std::map<std::string, Entry> entries;                 // each path the archive holds, exact
    std::unordered_map<std::string, std::string> by_fold; // as the card compares names: the exact path
    std::vector<std::string> links;
};

// The archive's name as parts ("./" and empty parts dropped), each one the card can hold.
bool Unpacker::parts_of(const std::string& name, std::vector<std::string>& parts, const std::string& what) {
    parts.clear();
    if (name.empty()) return fail("an entry with no name in the archive");
    if (name[0] == '/') return fail(shown(what) + ": an absolute path");
    for (auto& part : split(name)) {
        if (part.empty() || part == ".") continue;
        if (part == "..") return fail(shown(what) + ": '..' in a path");
        parts.push_back(std::move(part));
    }
    if (name.size() > most_path) return fail(shown(what) + ": a path longer than a module's");
    if (parts.size() > most_depth) return fail(shown(what) + ": folders deeper than a module's");
    for (const auto& part : parts)
        if (const auto problem = unholdable(part); !problem.empty()) return fail(shown(what) + ": " + problem);
    return true;
}

// `path` as `kind`: refused where the archive has another name the card takes for the same one, or the same name as
// something else; `again` where it has this one already (a folder named twice, a file written again, as tar does).
bool Unpacker::claim(const std::string& path, Kind kind, bool& again) {
    again = false;
    const auto key = fold ? folded(path) : path;
    if (const auto known = by_fold.find(key); known != by_fold.end()) {
        if (known->second != path) return fail(shown(known->second) + " and " + shown(path) + ": two names that are one on the card");
        const auto& entry = entries[path];
        if (entry.kind != kind) return fail(shown(path) + ": both a " + word(entry.kind) + " and a " + word(kind) + " in the archive");
        if (kind == Kind::Link) return fail(shown(path) + ": a link named twice in the archive");
        again = true;
        return true;
    }
    name_bytes += 2 * (path.size() + key.size()) + 96;
    if (name_bytes > most_names) return fail("more names than a module has (at " + shown(path) + ")");
    by_fold.emplace(key, path);
    entries[path] = {kind, {}};
    return count(path);
}

// The room a file takes on the card (whole clusters), against what the card can spare.
bool Unpacker::charge(const std::string& path, uint64_t bytes) {
    // Each sum checked before it is made: a size near 2^64 would wrap to nothing.
    const uint64_t taken = bytes > allowed ? allowed + 1 : (bytes + cluster - 1) / cluster * cluster;
    if (taken > allowed || used > allowed - taken)
        return fail(shown(path) + " does not fit: the module needs more than the card's free space less "
                    + std::to_string(unpack_reserve >> 20) + " MB");
    used += taken;
    return true;
}
bool Unpacker::count(const std::string& path) {
    if (++entries_made > most_entries) return fail("more than " + std::to_string(most_entries) + " entries, more than a module has (at " + shown(path) + ")");
    return true;
}

bool Unpacker::make_folders(const std::vector<std::string>& parts, size_t count_of) {
    for (size_t n = 1; n <= count_of; ++n) {
        const auto path = joined(parts, n);
        bool again = false;
        if (!claim(path, Kind::Folder, again)) return false;
        if (again) continue;
        if (!charge(path, cluster)) return false;
        if (::mkdir((root + "/" + path).c_str(), 0755) != 0)
            return fail(shown(path) + ": " + (errno == EEXIST ? "another name in the archive is the same one on the card" : std::strerror(errno)));
    }
    return true;
}

bool Unpacker::skip_data(uint64_t size) {
    if (size > most_skipped) return fail("more in the archive than its files (at " + shown(last) + ")");
    const uint64_t padded = (size + block - 1) / block * block;
    skipped += padded;
    if (skipped > most_skipped) return fail("more in the archive than its files (at " + shown(last) + ")");
    return in.skip(padded) || fail_stream();
}

bool Unpacker::write_file(const std::string& path, uint64_t size, bool executable, bool again) {
    if (!charge(path, size)) return false;
    const int file = ::open((root + "/" + path).c_str(), O_WRONLY | O_CREAT | O_CLOEXEC | O_NOFOLLOW | (again ? O_TRUNC : O_EXCL), executable ? 0755 : 0644);
    if (file < 0) return fail(shown(path) + ": " + (errno == EEXIST ? "another name in the archive is the same one on the card" : std::strerror(errno)));
    uint64_t left = size, since = 0;
    bool ok = true;
    while (ok && left > 0) {
        const size_t n = size_t(std::min<uint64_t>(left, buffer.size()));
        if (!in.read(buffer.data(), n)) { ok = fail_stream(); break; }
        for (size_t done = 0; done < n;) {
            const ssize_t wrote = ::write(file, buffer.data() + done, n - done);
            if (wrote < 0 && errno == EINTR) continue;
            if (wrote <= 0) { ok = fail(shown(path) + ": " + std::strerror(wrote < 0 ? errno : ENOSPC)); break; }
            done += size_t(wrote);
        }
        left -= n;
        if ((since += n) >= (1u << 20)) {
            since = 0;
            if (stopping()) ok = stop();
        }
    }
    if (::close(file) != 0 && ok) ok = fail(shown(path) + ": " + std::strerror(errno));
    return ok && (size % block == 0 || in.skip(block - size % block) || fail_stream());
}

// A link's copy: the bytes of the file it leads to, written in its place.
bool Unpacker::copy_file(const std::string& from, const std::string& to, const std::string& link) {
    struct stat about {};
    if (::stat((root + "/" + from).c_str(), &about) != 0) return fail(shown(link) + ": " + std::strerror(errno));
    if (!count(to) || !charge(to, uint64_t(about.st_size))) return false;
    const int source = ::open((root + "/" + from).c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (source < 0) return fail(shown(link) + ": " + std::strerror(errno));
    const int file = ::open((root + "/" + to).c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, about.st_mode & 0111 ? 0755 : 0644);
    if (file < 0) {
        const int error = errno;
        ::close(source);
        return fail(shown(to) + ": " + (error == EEXIST ? "another name in the archive is the same one on the card" : std::strerror(error)));
    }
    bool ok = true;
    for (uint64_t since = 0;; since += buffer.size()) {
        if (since >= (1u << 20)) {
            since = 0;
            if (stopping()) { ok = stop(); break; }
        }
        const ssize_t got = ::read(source, buffer.data(), buffer.size());
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) { ok = fail(shown(link) + ": " + std::strerror(errno)); break; }
        if (got == 0) break;
        for (ssize_t done = 0; ok && done < got;) {
            const ssize_t wrote = ::write(file, buffer.data() + done, size_t(got - done));
            if (wrote < 0 && errno == EINTR) continue;
            if (wrote <= 0) ok = fail(shown(to) + ": " + std::strerror(wrote < 0 ? errno : ENOSPC));
            else done += wrote;
        }
        if (!ok) break;
    }
    ::close(source);
    if (::close(file) != 0 && ok) ok = fail(shown(to) + ": " + std::strerror(errno));
    return ok;
}

// A link to a folder: the folder copied in its place, as the archive holds it (a link in it copied in turn).
bool Unpacker::copy_folder(const std::string& from, const std::string& to, const std::string& link, unsigned depth) {
    if (depth > most_hops) return fail(shown(link) + ": links in links deeper than a module's");
    if (!count(to) || !charge(to, cluster)) return false;
    if (::mkdir((root + "/" + to).c_str(), 0755) != 0)
        return fail(shown(to) + ": " + (errno == EEXIST ? "another name in the archive is the same one on the card" : std::strerror(errno)));
    const auto inside = from + "/";
    for (auto it = entries.lower_bound(inside); it != entries.end() && it->first.compare(0, inside.size(), inside) == 0; ++it) {
        if (stopping()) return stop();
        const auto here = to + "/" + it->first.substr(inside.size());
        if (it->second.kind == Kind::Folder) {
            if (!count(here) || !charge(here, cluster)) return false;
            if (::mkdir((root + "/" + here).c_str(), 0755) != 0) return fail(shown(here) + ": " + std::strerror(errno));
        } else if (it->second.kind == Kind::File) {
            if (!copy_file(it->first, here, link)) return false;
        } else if (!materialize(it->first, here, depth + 1)) {
            return false;
        }
    }
    return true;
}

// Where a link leads, followed through the links on its way as the system would: a file or folder of the archive,
// outside neither the archive nor itself.
// Each target is at most most_path bytes and most_depth parts (checked as its header is read), and at most most_hops
// are followed: the walk is short, whatever the archive.
bool Unpacker::resolve(const std::string& link, std::string& target) {
    const auto slash = link.rfind('/');
    std::string at = slash == std::string::npos ? std::string() : link.substr(0, slash); // where the walk is
    size_t depth = at.empty() ? 0 : size_t(std::count(at.begin(), at.end(), '/')) + 1;
    std::deque<std::string> todo;
    const auto lead = [&](const std::string& to) {
        if (to.empty() || to[0] == '/') return false;
        const auto more = split(to);
        todo.insert(todo.begin(), more.begin(), more.end());
        return true;
    };
    const auto up = [&] {
        const auto last_slash = at.rfind('/');
        at.erase(last_slash == std::string::npos ? 0 : last_slash);
        --depth;
    };
    const auto self = entries.find(link);
    if (self == entries.end() || !lead(self->second.target)) return fail(shown(link) + ": a link leading outside the archive");
    unsigned hops = 0;
    while (!todo.empty()) {
        if (stopping()) return stop();
        const auto part = todo.front();
        todo.pop_front();
        if (part.empty() || part == ".") continue;
        if (part == "..") {
            if (at.empty()) return fail(shown(link) + ": a link leading outside the archive");
            up();
            continue;
        }
        at += (at.empty() ? "" : "/") + part;
        if (++depth > most_depth) return fail(shown(link) + ": a link leading deeper than a module's folders");
        const auto found = entries.find(at);
        if (found == entries.end() || found->second.kind != Kind::Link) continue;
        if (++hops > most_hops) return fail(shown(link) + ": a link that leads round in a circle");
        up();
        if (!lead(found->second.target)) return fail(shown(link) + ": a link leading outside the archive");
    }
    target = at;
    if (target.empty() || target == link || link.compare(0, target.size() + 1, target + "/") == 0)
        return fail(shown(link) + ": a link that leads into itself");
    if (!entries.count(target)) return fail(shown(link) + ": a link to " + shown(target) + ", which is not in the archive");
    return true;
}

// The link `link` written at `at` as a copy of what it leads to.
bool Unpacker::materialize(const std::string& link, const std::string& at, unsigned depth) {
    std::string target;
    if (!resolve(link, target)) return false;
    return entries.at(target).kind == Kind::File ? copy_file(target, at, link) : copy_folder(target, at, link, depth);
}

bool Unpacker::run() {
    std::error_code error;
    if (fs::exists(root, error) && !fs::is_empty(root, error)) return fail(shown(root) + " is not empty");
    // `into` alone is made, in a folder that is there: a card that has gone leaves its mount point, the MPC's own.
    if (::mkdir(root.c_str(), 0755) != 0 && !(errno == EEXIST && fs::is_directory(fs::symlink_status(root, error))))
        return fail(shown(root) + " cannot be made: " + std::strerror(errno));
    made_root = true;
    uint64_t free_bytes = limits.free_bytes;
    struct statvfs disk {};
    if (::statvfs(root.c_str(), &disk) == 0) {
        cluster = std::max<uint64_t>(512, disk.f_frsize);
        if (!free_bytes) free_bytes = uint64_t(disk.f_bavail) * disk.f_frsize;
    }
    allowed = free_bytes > unpack_reserve ? std::min(free_bytes - unpack_reserve, most_bytes) : 0;
    if (!in.ok()) return fail(in.problem);

    unsigned char header[block];
    std::map<std::string, std::string> pax;
    std::string long_name, long_link;
    unsigned headers = 0;
    for (;;) {
        if (stopping()) return stop();
        if (!in.read(header, block)) return fail_stream();
        if (std::all_of(header, header + block, [](unsigned char c) { return c == 0; })) {
            // The end: a second empty block, or a lone one where the stream ends (as GNU tar takes it).
            if (!in.read(header, block)) {
                if (in.ended()) break;
                return fail_stream();
            }
            if (!std::all_of(header, header + block, [](unsigned char c) { return c == 0; })) return fail("the archive is damaged: an empty block inside it");
            break;
        }
        if (++headers > most_headers) return fail("more than " + std::to_string(most_entries) + " entries, more than a module has");
        if (!checksum_ok(header)) return fail("the archive is damaged" + (last.empty() ? std::string() : " (after " + shown(last) + ")"));
        uint64_t size = 0;
        const bool sized = number(header + 124, 12, size);
        const char type = char(header[156]);
        if (type == 'x' || type == 'g' || type == 'L' || type == 'K') {
            if (!sized || size > most_meta) return fail("a header larger than any (after " + shown(last) + ")");
            std::string data(size_t((size + block - 1) / block * block), '\0');
            if ((skipped += data.size()) > most_skipped) return fail("more headers in the archive than its files have (after " + shown(last) + ")");
            if (!in.read(reinterpret_cast<unsigned char*>(data.data()), data.size())) return fail_stream();
            data.resize(size_t(size));
            if (type == 'x' && !pax_records(data, pax)) return fail("the archive is damaged: a pax header that is not one");
            if (type == 'L') long_name = data.substr(0, data.find('\0'));
            if (type == 'K') long_link = data.substr(0, data.find('\0'));
            continue; // 'g': a global header, nothing Melodee takes from it
        }
        // The entry's name and link: pax's, GNU's long ones, or the header's (ustar's prefix before its name).
        std::string name = text_field(header, 100), link = text_field(header + 157, 100);
        if (!std::memcmp(header + 257, "ustar\0", 6) && header[345]) name = text_field(header + 345, 155) + "/" + name;
        if (!long_name.empty()) name = long_name;
        if (!long_link.empty()) link = long_link;
        if (pax.count("path")) name = pax["path"];
        if (pax.count("linkpath")) link = pax["linkpath"];
        if (pax.count("size")) {
            const auto& given = pax["size"];
            if (given.empty() || given.size() > 19 || !std::all_of(given.begin(), given.end(), [](char c) { return c >= '0' && c <= '9'; }))
                return fail(shown(name) + ": the archive is damaged");
            size = std::stoull(given);
        } else if (!sized) {
            return fail(shown(name) + ": a size no file has (negative, or more than a header holds)");
        }
        // Refused as soon as it is known, before any sum is made with it.
        if (size > most_bytes) return fail(shown(name) + ": a size of " + std::to_string(size) + " bytes, more than a module's files can be");
        const bool sparse = std::any_of(pax.begin(), pax.end(), [](const auto& record) { return record.first.rfind("GNU.sparse.", 0) == 0; });
        pax.clear();
        long_name.clear();
        long_link.clear();
        last = name;
        if (stopping()) return stop();
        if (limits.keep && !limits.keep(name)) { // passed over: its data unread, nothing made
            if (!in.skip((size + block - 1) / block * block)) return fail_stream();
            continue;
        }

        std::vector<std::string> parts;
        if (!parts_of(name, parts, name)) return false;
        const bool folder = type == '5' || type == 'D' || ((type == '0' || type == '\0') && name.back() == '/');
        if (parts.empty()) { // the archive's own top ("./")
            if (!folder) return fail(shown(name) + ": a file with no name");
            if (!skip_data(size)) return false;
            continue;
        }
        const auto path = joined(parts, parts.size());
        bool again = false;
        if (folder) {
            if (!make_folders(parts, parts.size()) || !skip_data(size)) return false;
        } else if (type == '0' || type == '\0' || type == '7') {
            if (sparse) return fail(shown(name) + ": a sparse file, which Melodee does not unpack");
            uint64_t mode = 0;
            number(header + 100, 8, mode);
            if (!make_folders(parts, parts.size() - 1) || !claim(path, Kind::File, again) || !write_file(path, size, mode & 0111, again)) return false;
        } else if (type == '1') { // a hard link: a copy of the archive's file it names
            std::vector<std::string> to;
            if (link.empty() || link[0] == '/' || ("/" + link + "/").find("/../") != std::string::npos)
                return fail(shown(name) + ": a link leading outside the archive");
            if (!parts_of(link, to, name)) return false;
            const auto target = joined(to, to.size());
            if (target == path) return fail(shown(name) + ": a link to itself");
            const auto found = entries.find(target);
            if (found == entries.end() || found->second.kind != Kind::File) return fail(shown(name) + ": a link to " + shown(target) + ", which is not a file before it in the archive");
            if (!make_folders(parts, parts.size() - 1) || !claim(path, Kind::File, again) || !skip_data(size)) return false;
            if (again) ::unlink((root + "/" + path).c_str());
            if (!copy_file(target, path, name)) return false;
        } else if (type == '2') { // a link: copied once the whole archive is out, as what it leads to may come later
            if (link.size() > most_path) return fail(shown(name) + ": a link longer than a module's paths");
            if (split(link).size() > most_depth) return fail(shown(name) + ": a link deeper than a module's folders");
            if (!make_folders(parts, parts.size() - 1) || !claim(path, Kind::Link, again) || !skip_data(size)) return false;
            entries[path].target = link;
            links.push_back(path);
        } else if (type == '3' || type == '4') {
            return fail(shown(name) + ": a device, which a module has no use for");
        } else if (type == '6') {
            return fail(shown(name) + ": a fifo, which a module has no use for");
        } else {
            return fail(shown(name) + ": an entry of a kind Melodee does not unpack ('" + shown(std::string(1, type)) + "')");
        }
    }
    for (const auto& link : links) {
        last = link;
        if (stopping()) return stop();
        if (!materialize(link, link, 0)) return false;
    }
    last.clear();
    return in.finish() || fail_stream();
}

} // namespace

bool unpack(const std::string& archive, const std::string& into, const UnpackLimits& limits, std::string& why) {
    Unpacker unpacker(archive, into, limits);
    if (unpacker.run()) {
        why.clear();
        return true;
    }
    why = unpacker.why;
    std::error_code error;
    if (unpacker.made_root && !unpacker.stopped) fs::remove_all(into, error);
    return false;
}

} // namespace schwung
