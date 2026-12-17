// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include "melodee/web/web_bundle.h"
#include "melodee/web/web_server.h"

namespace schwung {
class Manager;
}

// The Modules tab (docs/superpowers/specs/2026-12-16-schwung-modules-design.md, "The Modules tab"): Schwung's catalog
// on Melodee's page, its modules installed, updated and removed on the card by the manager (schwung/manager.h), on the
// manager's own thread. The requests only queue work, or read the state, and answer at once:
//
//   GET  /modules, /modules.js    the page (static/modules.html) and its script
//   GET  /schwung/state           Manager::state_json(), and "lent": the card is with the computer (not only away)
//   POST /schwung/refresh         the catalog fetched again
//   POST /schwung/install?id=     a module of the catalog installed, or updated, with what it needs first
//   POST /schwung/remove?id=      a module removed (refused in the state's "last" while another installed one needs it)
//   POST /schwung/update-all      each module installed that the catalog has newer
//   POST /schwung/setting?id=&key=  the body an installed module's setting (its settings-schema.json's password items:
//                                 a key, a token), kept in its secrets/<key>.txt; empty: deleted. Never shown again
//   POST /schwung/upload?name=    the body a module's .tar.gz or .tgz, streamed onto the card (Manager::upload()), then
//                                 installed; the name only shown (the card's file is the manager's own)
//
// A post answers 202 once queued; 400 for an id the catalog does not have (remove, setting: nor the card), or a file
// whose name ends in neither .tar.gz nor .tgz, or that is empty; 409 with the card away (none, or lent) or the queue
// full; 413 for an upload larger than a module may be, or a setting over 1 KB; 507 for an upload the card has no room
// for. A setting the module does not ask for is refused in the state's "last". Each post needs X-Melodee
// (web_server.h). Without a manager (melodee-move, where Schwung has its own page) every one of them is 404, and no
// page's menu has the tab.
namespace melodee::web {

// `request` answered into `out` where it is the tab's (the paths above); false for any other. `card_lent`: the card is
// with the computer (the service thread's Facts).
bool modules_request(schwung::Manager* manager, bool card_lent, const Request& request, const Body& body, Reply& out);
// A file of the bundle as it is served: an HTML page with its menu's Modules tab taken out where there are no modules
// (`modules` false), so the tab is not there at all rather than leading nowhere.
Reply bundled_reply(const File& file, bool modules);

} // namespace melodee::web
