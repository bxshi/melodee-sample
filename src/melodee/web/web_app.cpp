// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/web/web_app.h"
#include "melodee/web/card_files.h"
#include "melodee/web/web_bundle.h"
#include "melodee/plugin/plugin_files.h"
#include "melodee/shell/update.h"
#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <vector>

namespace melodee::web {
namespace fs = std::filesystem;
namespace {
constexpr uint64_t update_limit = uint64_t(1) << 30;       // sd_update::zips_at() looks at nothing bigger
constexpr uint64_t plugin_limit = (uint64_t(4) << 30) - 1; // a FAT32 card's largest file
constexpr uint64_t room_margin = uint64_t(8) << 20;

Reply fail(int status, const std::string& words) { return {status, "application/json; charset=utf-8", "{\"error\":" + json_text(words) + "}"}; }

// The request's body into `path`, flushed to the card. False, with nothing left behind, when it stopped short.
bool receive(const Body& body, uint64_t length, const fs::path& path) {
    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return false;
    std::vector<char> buffer(256 * 1024);
    uint64_t written = 0;
    bool ok = true;
    while (ok && written < length) {
        long got = body(buffer.data(), buffer.size());
        if (got <= 0) { ok = false; break; }
        for (long at = 0; at < got;) {
            ssize_t n = ::write(fd, buffer.data() + at, size_t(got - at));
            if (n <= 0) { ok = false; break; }
            at += n;
        }
        written += uint64_t(got);
    }
    ok = ok && ::fsync(fd) == 0;
    ok = ::close(fd) == 0 && ok;
    std::error_code error;
    if (!ok) fs::remove(path, error);
    return ok;
}

// Room on the card for `length` bytes, kept back from the end.
bool room_for(const fs::path& folder, uint64_t length) {
    std::error_code error;
    auto space = fs::space(folder, error);
    return !error && space.available >= length + room_margin;
}

const char* phase_word(uint8_t phase) {
    switch (UpdatePhase(phase)) {
    case UpdatePhase::Saving: return "saving";
    case UpdatePhase::Checking: return "checking";
    case UpdatePhase::Writing: return "writing";
    case UpdatePhase::Starting: return "starting";
    case UpdatePhase::Failed: return "failed";
    default: return "none";
    }
}
} // namespace

bool WebApp::start(std::string& error) {
    {
        std::lock_guard<std::mutex> held(lock);
        closing = false;
    }
    auto serve = [this](const Request& request, const Body& body) { return handle(request, body); };
    if (!server.start(port, serve, error) && !server.start(spare_port, serve, error)) return false;
    std::string name_error; // without the name the page still opens at the address
    if (!mdns.start(name_error)) std::fprintf(stderr, "melodee: %s not answered: %s\n", mdns_name, name_error.c_str());
    return true;
}

void WebApp::stop() {
    {
        std::lock_guard<std::mutex> held(lock);
        closing = true;
    }
    published.notify_all();
    mdns.stop();
    server.stop();
}

void WebApp::publish(const Facts& now) {
    {
        std::lock_guard<std::mutex> held(lock);
        facts = now;
    }
    mdns.share_files(now.file_sharing);
    published.notify_all();
}

bool WebApp::take_note(std::string& text) {
    std::lock_guard<std::mutex> held(lock);
    if (note.empty()) return false;
    text.swap(note);
    note.clear();
    return true;
}

Facts WebApp::current() {
    std::lock_guard<std::mutex> held(lock);
    return facts;
}

void WebApp::only_from(std::function<Asker(uint32_t)> rule) {
    std::lock_guard<std::mutex> held(lock);
    allowed = std::move(rule);
}

Asker asker_for(uint32_t peer, bool network, const std::function<Asker(uint32_t)>& cable) {
    if ((ntohl(peer) >> 24) == 127) return Asker::Yes;
    return network ? Asker::Pin : cable(peer);
}

namespace {
const char* const pin_words = "Enter the PIN shown on the MPC";
const char* const wait_words = "Too many wrong PINs. Try again in a minute";

// The PIN's page. It carries its style and script: the bundle is behind the PIN. Colours as app.css has them.
const char* const pin_page = R"html(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1"><title>Melodee</title>
<style>
* { box-sizing: border-box; }
body { margin: 0; min-height: 100vh; display: grid; place-items: center; background: #17141F; color: #F3EEF8; color-scheme: dark;
  font: 16px/1.5 system-ui, -apple-system, "Segoe UI", sans-serif; }
form { width: min(340px, calc(100vw - 32px)); display: flex; flex-direction: column; gap: 14px; padding: 24px; background: #221E2C; border-radius: 14px; }
label { font-size: 18px; font-weight: 500; }
p { margin: 0; color: #9A93A8; font-size: 14px; }
input { width: 100%; padding: 12px; font: 500 30px/1.2 ui-monospace, Menlo, Consolas, monospace; letter-spacing: .2em; text-align: center;
  color: inherit; background: #17141F; border: 1px solid #5A5468; border-radius: 10px; }
button { padding: 13px; font: inherit; font-weight: 600; color: #17141F; background: #FF7A5C; border: 0; border-radius: 10px; cursor: pointer; }
button:disabled { opacity: .5; cursor: default; }
:focus-visible { outline: 2px solid #BFE3FF; outline-offset: 2px; }
#say { min-height: 1.5em; color: #FFC145; }
</style></head><body>
<form id="form"><label for="pin">Enter the PIN shown on the MPC</label><p>Settings, SYSTEM, NETWORK</p>
<input id="pin" inputmode="numeric" autocomplete="off" pattern="[0-9]{6}" maxlength="6" required autofocus>
<button id="go">Open</button><p id="say" role="alert"></p></form>
<script>
const form = document.getElementById("form"), pin = document.getElementById("pin"), go = document.getElementById("go"), say = document.getElementById("say");
form.addEventListener("submit", async event => {
  event.preventDefault();
  go.disabled = true; say.textContent = "";
  try {
    const reply = await fetch("/pin", {method: "POST", headers: {"X-Melodee": "1"}, body: pin.value});
    if (reply.ok) { location.reload(); return; }
    const told = await reply.json().catch(() => ({}));
    say.textContent = reply.status === 401 ? "Wrong PIN" : told.error || "Failed";
  } catch (error) { say.textContent = "The MPC stopped answering"; }
  go.disabled = false; pin.select();
});
</script></body></html>
)html";
} // namespace

bool WebApp::ask_pin(const Request& request, const Body& body, Reply& reply) {
    net::PageAccess* pins = access.load();
    if (!pins) { reply = fail(403, "Only the computer joined to the MPC by its cable"); return true; }
    if (request.method == "POST" && request.path == "/pin") {
        char text[16];
        if (request.length == 0 || request.length > sizeof text) { reply = fail(400, pin_words); return true; }
        // Its few bytes come together; one that sends them slowly does not hold the page from the others for long.
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        size_t have = 0;
        while (have < request.length) {
            const long got = body(text + have, size_t(request.length) - have);
            if (got <= 0 || (have += size_t(got), have < request.length && std::chrono::steady_clock::now() > end)) {
                reply = fail(400, pin_words);
                return true;
            }
        }
        std::string token;
        switch (pins->enter(std::string(text, have), token)) {
        case net::PageAccess::Entry::Wrong: reply = fail(401, pin_words); return true;
        case net::PageAccess::Entry::Wait: reply = fail(429, wait_words); return true;
        case net::PageAccess::Entry::In: break;
        }
        reply = {200, "application/json; charset=utf-8", "{}"};
        reply.cookie = "melodee=" + token + "; Path=/; HttpOnly; SameSite=Strict";
        return true;
    }
    const auto cookies = request.headers.find("cookie");
    if (cookies != request.headers.end() && pins->known(cookies->second)) return false;
    const bool page = request.method != "POST" && bundled(request.path).type.rfind("text/html", 0) == 0;
    reply = page ? Reply {401, "text/html; charset=utf-8", pin_page} : fail(401, pin_words);
    return true;
}

Reply WebApp::handle(const Request& request, const Body& body) {
    std::function<Asker(uint32_t)> rule;
    {
        std::lock_guard<std::mutex> held(lock);
        rule = allowed;
    }
    const Asker asker = rule ? rule(request.peer) : Asker::Yes;
    if (asker == Asker::Checking)
        return fail(403, "Checking that this is the computer joined to the MPC by its cable: try again in a moment");
    if (asker == Asker::Pin) {
        if (Reply reply; ask_pin(request, body, reply)) return reply;
    } else if (asker != Asker::Yes) return fail(403, "Only the computer joined to the MPC by its cable");
    const bool get = request.method == "GET" || request.method == "HEAD";
    // The PIN's page, open since before the cable was back: no PIN any more, so its Open gets on.
    if (request.method == "POST" && request.path == "/pin") return {200, "application/json; charset=utf-8", "{}"};
    if (Reply reply; modules_request(manager.load(), current().card_lent, request, body, reply)) return reply;
    if (Reply reply; store_request(plugin_store.load(), current().card_lent, request, reply)) return reply;
    if (get && request.path == "/status") return status();
    if (get && request.path == "/plugins") return plugins();
    if (get && request.path == "/mirror") return mirror();
    if (request.method == "POST" && request.path == "/update") return upload_update(request, body);
    if (request.method == "POST" && request.path == "/plugin") return upload_plugin(request, body);
    if (request.method == "POST" && request.path == "/plugin/delete") return delete_plugin(request);
    if (get && request.path == "/list") return list_files(request);
    if (get && request.path == "/file") return send_file(request);
    if (request.method == "POST" && request.path == "/upload") return upload_file(request, body);
    if (request.method == "POST" && request.path == "/mkdir") return make_folder(request);
    if (request.method == "POST" && request.path == "/delete") return delete_entry(request);
    if (get)
        if (auto file = bundled(request.path)) return bundled_reply(file, manager.load() != nullptr);
    if (get && request.path == "/favicon.ico") return {204, "image/x-icon", ""}; // the page names its own icon
    return fail(404, "Not found");
}

Reply WebApp::status() {
    Facts f = current();
    std::string out = "{\"version\":" + json_text(f.version) + ",\"card\":" + (f.card.empty() ? "false" : "true")
        + ",\"offer\":" + (f.offer_version.empty() ? std::string("null") : json_text(f.offer_version))
        + ",\"phase\":" + json_text(phase_word(f.phase))
        + ",\"error\":" + json_text(update_error_text(UpdateError(f.error)))
        + ",\"card_free\":" + std::to_string(f.card_free) + ",\"card_total\":" + std::to_string(f.card_total) + "}";
    return {200, "application/json; charset=utf-8", out};
}

Reply WebApp::mirror() {
    const std::string head = "<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\"><title>Screen Mirror</title>"
                             "<link rel=\"stylesheet\" href=\"/app.css\">";
    if (uint16_t at = current().mirror_port) {
        const std::string port = std::to_string(at);
        return {200, "text/html; charset=utf-8", head + "<script>location.replace('//' + location.hostname + ':" + port + "/')</script>"
                "</head><body><main><p><a href=\"http://192.168.155.1:" + port + "/\">Screen Mirror</a></p></main></body></html>"};
    }
    return {200, "text/html; charset=utf-8", head + "</head><body><main><p>Screen Mirror is off. On the MPC: Settings, SCREEN, "
            "Screen mirror On.</p></main></body></html>"};
}

Reply WebApp::plugins() {
    Facts f = current();
    if (f.card.empty()) return {200, "application/json; charset=utf-8", "{\"card\":false,\"plugins\":[]}"};
    std::string out = "{\"card\":true,\"plugins\":[";
    bool first = true;
    for (const auto& p : list_plugins(plugin_folder(f.card))) {
        out += first ? "" : ",";
        first = false;
        out += "{\"name\":" + json_text(p.name) + ",\"file\":" + json_text(fs::path(p.path).filename().string())
            + ",\"format\":" + json_text(p.fixed_rate ? "OPEN MPC" : format_tag(p.format))
            + ",\"folder\":" + (p.folder ? "true" : "false") + ",\"loadable\":" + (p.loadable() ? "true" : "false")
            + ",\"why\":" + json_text(p.why) + "}";
    }
    return {200, "application/json; charset=utf-8", out + "]}"};
}

Reply WebApp::upload_update(const Request& request, const Body& body) {
    Facts f = current();
    if (f.card.empty()) return fail(409, "No SD card in the MPC, or it is mounted on a computer");
    if (update_running(f.phase)) return fail(409, "An update is installing");
    auto name = request.query.count("name") ? safe_name(request.query.at("name"), ".zip") : std::string();
    if (name.empty()) return fail(400, "Choose the Melodee release .zip");
    if (request.length == 0) return fail(400, "The file is empty");
    if (request.length > update_limit) return fail(413, "Too big for a Melodee release");
    const fs::path card = f.card;
    if (!room_for(card, request.length)) return fail(507, "The SD card is full");
    const fs::path temp = card / ".melodee-upload.part";
    if (!receive(body, request.length, temp)) return fail(400, "The upload stopped before the end");
    const fs::path zip = card / name; // the same release sent again takes the place of the copy already there
    std::error_code error;
    fs::rename(temp, zip, error);
    if (error) { fs::remove(temp, error); return fail(500, "Could not write to the SD card"); }
    // The service thread checks the card again: wait for that check, at most 30 s (sd-update.sh's check reads every zip).
    std::unique_lock<std::mutex> held(lock);
    const uint64_t before = facts.scans;
    rescan.store(true);
    bool checked = published.wait_for(held, std::chrono::seconds(30), [&] { return facts.scans > before || closing; }) && !closing;
    Facts after = facts;
    held.unlock();
    if (checked && after.offer_zip == zip.string())
        return {200, "application/json; charset=utf-8", "{\"offered\":" + json_text(after.offer_version) + "}"};
    fs::remove(zip, error);
    if (!checked) return fail(500, "The MPC did not check the card");
    return fail(400, "Not a newer signed Melodee release (this MPC runs " + after.version + ")");
}

Reply WebApp::upload_plugin(const Request& request, const Body& body) {
    Facts f = current();
    if (f.card.empty()) return fail(409, "No SD card in the MPC, or it is mounted on a computer");
    auto name = request.query.count("name") ? safe_name(request.query.at("name"), ".zip") : std::string();
    if (name.empty()) return fail(400, "Choose a plug-in .zip");
    if (request.length == 0) return fail(400, "The file is empty");
    if (request.length > plugin_limit) return fail(413, "Too big for the SD card (4 GB at most)");
    const fs::path folder = plugin_folder(f.card);
    std::error_code error;
    fs::create_directories(folder, error);
    if (!room_for(folder, request.length)) return fail(507, "The SD card is full");
    const fs::path temp = folder / ".melodee-upload.part"; // hidden: the picker and unzip_plugins() pass it by
    if (!receive(body, request.length, temp)) return fail(400, "The upload stopped before the end");
    const fs::path zip = free_path(folder, name);
    fs::rename(temp, zip, error);
    if (error) { fs::remove(temp, error); return fail(500, "Could not write to the SD card"); }
    auto placed = unzip_plugins(folder.string());
    if (fs::exists(zip, error)) { // it stayed: say why, as the picker would, and take it away again
        std::string why = "Won't unzip";
        for (const auto& p : list_plugins(folder.string()))
            if (p.path == zip.string() && !p.why.empty()) why = p.why;
        fs::remove(zip, error);
        return fail(why == "Card full" ? 507 : 400, why == "Card full" ? "The SD card is full" : "This zip will not unzip");
    }
    files_changed.store(true); // an open picker on the MPC lists it at once
    {
        std::lock_guard<std::mutex> held(lock);
        note = "Plug-in installed";
    }
    std::string out = "{\"installed\":[";
    for (size_t n = 0; n < placed.size(); ++n) out += (n ? "," : "") + json_text(placed[n]);
    return {200, "application/json; charset=utf-8", out + "]}"};
}

Reply WebApp::delete_plugin(const Request& request) {
    Facts f = current();
    if (f.card.empty()) return fail(409, "No SD card in the MPC, or it is mounted on a computer");
    auto file = request.query.count("file") ? safe_name(request.query.at("file"), "") : std::string();
    if (file.empty()) return fail(400, "No such plug-in");
    const fs::path place = fs::path(plugin_folder(f.card)) / file; // one entry straight in Melodee/Plugins, no further
    std::error_code error;
    if (!fs::exists(fs::symlink_status(place, error))) return fail(404, "No such plug-in");
    fs::remove_all(place, error);
    if (error) return fail(500, "Could not delete it");
    ::sync();
    files_changed.store(true);
    {
        std::lock_guard<std::mutex> held(lock);
        note = "Plug-in removed";
    }
    return {200, "application/json; charset=utf-8", "{}"};
}

// ---- Files: the card's folders, read and changed from the page's Files tab ----

namespace {
std::string query_of(const Request& request, const char* key) {
    auto found = request.query.find(key);
    return found == request.query.end() ? std::string() : found->second;
}
} // namespace

Reply WebApp::list_files(const Request& request) {
    Facts f = current();
    const std::string rel = query_of(request, "path");
    fs::path folder;
    std::string why;
    if (!card_place(f.card, rel, folder, why)) return fail(f.card.empty() ? 409 : 404, why);
    std::error_code error;
    if (!fs::is_directory(folder, error)) return fail(404, "Not a folder");
    return {200, "application/json; charset=utf-8", "{\"path\":" + json_text(rel) + ",\"writable\":"
        + (card_writable(rel) ? "true" : "false") + ",\"entries\":" + folder_json(folder, rel.empty()) + "}"};
}

Reply WebApp::send_file(const Request& request) {
    Facts f = current();
    fs::path file;
    std::string why;
    if (!card_place(f.card, query_of(request, "path"), file, why)) return fail(f.card.empty() ? 409 : 404, why);
    Reply reply {200, file_type(file.filename().string()), {}, file.string(), {}};
    if (query_of(request, "save") == "1") reply.download = file.filename().string(); // else shown or played in place
    return reply;
}

Reply WebApp::upload_file(const Request& request, const Body& body) {
    Facts f = current();
    const std::string rel = query_of(request, "path");
    fs::path folder;
    std::string why;
    if (!card_place(f.card, rel, folder, why)) return fail(f.card.empty() ? 409 : 404, why);
    if (!card_writable(rel)) return fail(403, "This folder is read-only");
    auto name = safe_name(query_of(request, "name"), "");
    if (name.empty()) return fail(400, "Not a name the card takes");
    if (request.length > plugin_limit) return fail(413, "Too big for the SD card (4 GB at most)");
    std::error_code error;
    if (!fs::is_directory(folder, error)) return fail(404, "Not a folder");
    if (!room_for(folder, request.length)) return fail(507, "The SD card is full");
    const fs::path temp = folder / ".melodee-upload.part";
    if (!receive(body, request.length, temp)) return fail(400, "The upload stopped before the end");
    const fs::path to = free_path(folder, name);
    fs::rename(temp, to, error);
    if (error) { fs::remove(temp, error); return fail(500, "Could not write to the SD card"); }
    files_changed.store(true);
    return {200, "application/json; charset=utf-8", "{\"name\":" + json_text(to.filename().string()) + "}"};
}

Reply WebApp::make_folder(const Request& request) {
    Facts f = current();
    const std::string rel = query_of(request, "path");
    fs::path folder;
    std::string why;
    if (!card_place(f.card, rel, folder, why)) return fail(f.card.empty() ? 409 : 404, why);
    if (!card_writable(rel)) return fail(403, "This folder is read-only");
    auto name = safe_name(query_of(request, "name"), "");
    if (name.empty()) return fail(400, "Not a name the card takes");
    std::error_code error;
    if (fs::exists(folder / name, error)) return fail(409, "Already there");
    if (!fs::create_directory(folder / name, error) || error) return fail(500, "Could not write to the SD card");
    files_changed.store(true);
    return {200, "application/json; charset=utf-8", "{\"name\":" + json_text(name) + "}"};
}

Reply WebApp::delete_entry(const Request& request) {
    Facts f = current();
    const std::string rel = query_of(request, "path");
    fs::path place;
    std::string why;
    if (!card_place(f.card, rel, place, why)) return fail(f.card.empty() ? 409 : 404, why);
    if (rel.empty() || !card_writable(rel) || rel == "Melodee") return fail(403, "This one stays"); // Melodee's own folder too
    std::error_code error;
    if (!fs::exists(place, error)) return fail(404, "Not found");
    fs::remove_all(place, error);
    if (error) return fail(500, "Could not delete it");
    ::sync();
    files_changed.store(true);
    return {200, "application/json; charset=utf-8", "{}"};
}

} // namespace melodee::web
