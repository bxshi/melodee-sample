// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/web/schwung_routes.h"
#include "melodee/schwung/manager.h"
#include "melodee/store/store.h"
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
// What a refusal calls what is asked for, on either side of the tab.
struct Words {
    const char *things, *not_listed, *not_there; // not_there: for one that may be on the card alone
};
constexpr Words module_words {"modules", "No module of the catalog is called that", "No module of the catalog or the card is called that"};
constexpr Words plugin_words {"plug-ins", "No plug-in of the list is called that", "No plug-in of the list is called that"};

std::string no_card(bool lent, const Words& words) {
    return lent ? "The SD card is with the computer: take it back on the MPC first"
                : std::string("No SD card in the MPC: ") + words.things + " are kept on the card, put one in first";
}
std::string busy(const Words& words) {
    return std::string("The MPC is busy with other ") + words.things + ": try again once the queue is done";
}

// The two sides of the tab, as the requests below ask either (schwung/manager.h, store/store.h).
std::string state_of(schwung::Manager& manager) { return manager.state_json(); }
std::string state_of(store::Store& plugins) { return schwung::state_json(plugins.state()); }
bool knows(schwung::Manager& manager, const std::string& id, bool installed_too) { return manager.knows(id, installed_too); }
bool knows(store::Store& plugins, const std::string& id, bool) { return plugins.knows(id); } // what is installed is the list's
// Removed as the page's question said it: of a plug-in, whether files added to its folder go too.
bool removes(schwung::Manager& manager, const std::string& id, const Request&) { return manager.remove(id); }
bool removes(store::Store& plugins, const std::string& id, const Request& request) { return plugins.remove(id, query_of(request, "takes_all") == "1"); }

// A post that queues one job: 409 with the card away or the queue full.
template <typename Side>
Reply queue(Side& side, const Words& words, bool lent, bool needs_card, const std::function<bool()>& job, const std::string& what) {
    if (needs_card && !side.has_card()) return refused(409, no_card(lent, words));
    if (!job()) return refused(409, needs_card && !side.has_card() ? no_card(lent, words) : busy(words));
    return queued(what);
}

// The state, with what only the service thread knows of the card.
Reply state_reply(const std::string& state, bool lent) {
    const size_t open = state.find('{');
    if (open == std::string::npos) return refused(404, "Not found");
    const size_t next = state.find_first_not_of(" \t\r\n", open + 1);
    const bool empty = next != std::string::npos && state[next] == '}';
    return answer(200, state.substr(0, open + 1) + "\"lent\": " + (lent ? "true" : "false") + (empty ? "" : ", ") + state.substr(open + 1));
}

// What both sides answer, `what` the path after /schwung/ or /store/: the state, and the posts that queue a job.
template <typename Side>
Reply side_request(Side& side, const Words& words, bool lent, const std::string& what, const Request& request) {
    if (request.method == "GET" || request.method == "HEAD")
        return what == "state" ? state_reply(state_of(side), lent) : refused(404, "Not found");
    if (request.method != "POST") return refused(404, "Not found");
    const std::string id = query_of(request, "id");
    if (what == "refresh") return queue(side, words, lent, false, [&] { return side.refresh(); }, what);
    if (what == "update-all") return queue(side, words, lent, true, [&] { return side.update_all(); }, what);
    if (what == "install")
        return knows(side, id, false) ? queue(side, words, lent, true, [&] { return side.install(id); }, id) : refused(400, words.not_listed);
    if (what == "remove")
        return knows(side, id, true) ? queue(side, words, lent, true, [&] { return removes(side, id, request); }, id) : refused(400, words.not_there);
    return refused(404, "Not found");
}

// A setting typed on the page: the body its value (a key or a token, never in the address), 1 KB at the most.
Reply setting(schwung::Manager& manager, bool lent, const std::string& id, const std::string& key, const Request& request,
              const Body& body) {
    if (!manager.knows(id, true)) return refused(400, module_words.not_there);
    if (key.empty()) return refused(400, "Which setting?");
    if (request.length > 1024) return refused(413, "That is too long for a key or a token");
    std::string value(size_t(request.length), '\0');
    for (size_t at = 0; at < value.size();) {
        const long got = body(&value[at], value.size() - at);
        if (got <= 0) return refused(400, "The setting stopped before the end");
        at += size_t(got);
    }
    return queue(manager, module_words, lent, true, [&] { return manager.set_setting(id, key, value); }, id);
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
    if (!manager.has_card()) return refused(409, no_card(lent, module_words)); // nothing of it read, nothing stored
    std::string why;
    switch (manager.upload(sent, request.length, body, why)) {
    case schwung::Manager::Upload::Queued: return queued(sent);
    case schwung::Manager::Upload::NoCard: return refused(409, no_card(lent, module_words));
    case schwung::Manager::Upload::Busy: return refused(409, why.find("queue") != std::string::npos ? busy(module_words) : sentence(why));
    case schwung::Manager::Upload::TooLarge: return refused(413, "Too big for a module: " + why);
    case schwung::Manager::Upload::NoRoom: return refused(507, sentence(why));
    case schwung::Manager::Upload::Cut: return refused(400, "The upload stopped before the end");
    case schwung::Manager::Upload::CardGone: return refused(409, sentence(why));
    default: return refused(500, sentence(why));
    }
}

} // namespace

bool modules_request(schwung::Manager* manager, bool card_lent, const Request& request, const Body& body, Reply& out) {
    static const std::string side = "/schwung/";
    const std::string& path = request.path;
    const bool page = path == "/modules" || path == "/modules/" || path == "/modules.js";
    if (!page && path.rfind(side, 0) != 0) return false;
    out = refused(404, "Not found");
    if (!manager) return true; // no tab where Schwung has a page of its own
    if (page) {
        const bool get = request.method == "GET" || request.method == "HEAD";
        if (const auto file = get ? bundled(path) : File {}) out = {200, file.type, std::string(file.data, file.size)};
        return true;
    }
    const std::string what = path.substr(side.size());
    const bool post = request.method == "POST";
    if (post && what == "setting") out = setting(*manager, card_lent, query_of(request, "id"), query_of(request, "key"), request, body);
    else if (post && what == "upload") out = upload(*manager, card_lent, request, body);
    else out = side_request(*manager, module_words, card_lent, what, request);
    return true;
}

bool store_request(store::Store* plugins, bool card_lent, const Request& request, Reply& out) {
    static const std::string side = "/store/";
    if (request.path.rfind(side, 0) != 0) return false;
    out = plugins ? side_request(*plugins, plugin_words, card_lent, request.path.substr(side.size()), request) : refused(404, "Not found");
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
