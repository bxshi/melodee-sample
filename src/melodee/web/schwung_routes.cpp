// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/web/schwung_routes.h"
#include "melodee/schwung/manager.h"
#include <cctype>
#include <cstring>
#include <functional>
#include <string>

namespace melodee::web {
namespace {

constexpr const char* json_type = "application/json; charset=utf-8";
// The tab as each page's menu holds it (tools/web_bundle.py, static/shell.html), on a line of its own.
constexpr const char* tab_link = "<a href=\"/modules\"";

Reply answer(int status, const std::string& body) { return {status, json_type, body}; }
Reply refused(int status, const std::string& words) { return answer(status, "{\"error\":" + json_text(words) + "}"); }
Reply queued(const std::string& what) { return answer(202, "{\"queued\":" + json_text(what) + "}"); }

std::string query_of(const Request& request, const char* key) {
    const auto found = request.query.find(key);
    return found == request.query.end() ? std::string() : found->second;
}
// The manager's reason as the page says it: a sentence.
std::string sentence(std::string why) {
    if (!why.empty() && why[0] >= 'a' && why[0] <= 'z') why[0] = char(why[0] - 'a' + 'A');
    return why;
}
std::string no_card(bool lent) {
    return lent ? "The SD card is with the computer: take it back on the MPC first"
                : "No SD card in the MPC: modules are kept on the card, put one in first";
}
const char* busy = "The MPC is busy with other modules: try again once the queue is done";

// A post that queues one job: 409 with the card away or the queue full.
Reply queue(schwung::Manager& manager, bool lent, bool needs_card, const std::function<bool()>& job, const std::string& what) {
    if (needs_card && !manager.has_card()) return refused(409, no_card(lent));
    if (!job()) return refused(409, needs_card && !manager.has_card() ? no_card(lent) : busy);
    return queued(what);
}

// A setting typed on the page: the body its value (a key or a token, never in the address), 1 KB at the most.
Reply setting(schwung::Manager& manager, bool lent, const std::string& id, const std::string& key, const Request& request,
              const Body& body) {
    if (!manager.knows(id, true)) return refused(400, "No module of the catalog or the card is called that");
    if (key.empty()) return refused(400, "Which setting?");
    if (request.length > 1024) return refused(413, "That is too long for a key or a token");
    std::string value(size_t(request.length), '\0');
    for (size_t at = 0; at < value.size();) {
        const long got = body(&value[at], value.size() - at);
        if (got <= 0) return refused(400, "The setting stopped before the end");
        at += size_t(got);
    }
    return queue(manager, lent, true, [&] { return manager.set_setting(id, key, value); }, id);
}

Reply upload(schwung::Manager& manager, bool lent, const Request& request, const Body& body) {
    // A module's archive by its name, as Schwung Manager takes one (.tar.gz, .tgz), whatever else the name holds: the
    // card's file is named by the manager, the name sent only shown.
    const std::string sent = query_of(request, "name");
    const auto ends = [&](const std::string& end) {
        if (sent.size() <= end.size()) return false;
        for (size_t i = 0; i < end.size(); ++i)
            if (std::tolower(static_cast<unsigned char>(sent[sent.size() - end.size() + i])) != end[i]) return false;
        return true;
    };
    if (!ends(".tar.gz") && !ends(".tgz")) return refused(400, "Choose a module's .tar.gz or .tgz file");
    if (request.length == 0) return refused(400, "The file is empty");
    if (!manager.has_card()) return refused(409, no_card(lent)); // nothing of it read, nothing stored
    std::string why;
    switch (manager.upload(sent, request.length, body, why)) {
    case schwung::Manager::Upload::Queued: return queued(sent);
    case schwung::Manager::Upload::NoCard: return refused(409, no_card(lent));
    case schwung::Manager::Upload::Busy: return refused(409, why.find("queue") != std::string::npos ? busy : sentence(why));
    case schwung::Manager::Upload::TooLarge: return refused(413, "Too big for a module: " + why);
    case schwung::Manager::Upload::NoRoom: return refused(507, sentence(why));
    case schwung::Manager::Upload::Cut: return refused(400, "The upload stopped before the end");
    case schwung::Manager::Upload::CardGone: return refused(409, sentence(why));
    default: return refused(500, sentence(why));
    }
}

} // namespace

bool modules_request(schwung::Manager* manager, bool card_lent, const Request& request, const Body& body, Reply& out) {
    const std::string& path = request.path;
    const bool page = path == "/modules" || path == "/modules/" || path == "/modules.js";
    if (!page && path.rfind("/schwung/", 0) != 0) return false;
    const bool get = request.method == "GET" || request.method == "HEAD";
    out = refused(404, "Not found");
    if (!manager) return true; // no tab where Schwung has a page of its own
    if (page) {
        if (const auto file = get ? bundled(path) : File {}) out = {200, file.type, std::string(file.data, file.size)};
        return true;
    }
    if (get) {
        if (path == "/schwung/state") { // the manager's, with what only the service thread knows of the card
            const std::string state = manager->state_json();
            const size_t open = state.find('{');
            if (open != std::string::npos) {
                const size_t next = state.find_first_not_of(" \t\r\n", open + 1);
                const bool empty = next != std::string::npos && state[next] == '}';
                out = answer(200, state.substr(0, open + 1) + "\"lent\": " + (card_lent ? "true" : "false") + (empty ? "" : ", ")
                                      + state.substr(open + 1));
            }
        }
        return true;
    }
    if (request.method != "POST") return true;
    const std::string id = query_of(request, "id");
    schwung::Manager& m = *manager;
    if (path == "/schwung/refresh") out = queue(m, card_lent, false, [&] { return m.refresh(); }, "refresh");
    else if (path == "/schwung/update-all") out = queue(m, card_lent, true, [&] { return m.update_all(); }, "update-all");
    else if (path == "/schwung/install") {
        out = m.knows(id, false) ? queue(m, card_lent, true, [&] { return m.install(id); }, id)
                                 : refused(400, "No module of the catalog is called that");
    } else if (path == "/schwung/remove") {
        out = m.knows(id, true) ? queue(m, card_lent, true, [&] { return m.remove(id); }, id)
                                : refused(400, "No module of the catalog or the card is called that");
    } else if (path == "/schwung/setting") out = setting(m, card_lent, id, query_of(request, "key"), request, body);
    else if (path == "/schwung/upload") out = upload(m, card_lent, request, body);
    return true;
}

Reply bundled_reply(const File& file, bool modules) {
    std::string body(file.data, file.size);
    if (!modules && file.type.rfind("text/html", 0) == 0)
        for (size_t at; (at = body.find(tab_link)) != std::string::npos;) { // the link's whole line, its indent and end too
            const size_t close = body.find("</a>", at);
            if (close == std::string::npos) break;
            size_t from = at, to = close + std::strlen("</a>");
            while (from > 0 && (body[from - 1] == ' ' || body[from - 1] == '\t')) --from;
            if ((from == 0 || body[from - 1] == '\n') && to < body.size() && body[to] == '\n') ++to;
            body.erase(from, to - from);
        }
    return {200, file.type, std::move(body)};
}

} // namespace melodee::web
