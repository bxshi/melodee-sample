// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Get more's decisions on Ellic Studio's side (src/melodee/web/static/modules.js), run as tests/modules_page.js runs
// Schwung's, the MPC's answers made up as the store gives them (schwung_routes.h, /store/...): which side opens and is
// remembered, the groups, the words, what each button posts, and an answer for the side just left.
"use strict";
let checks = 0, failed = 0;
const check = (ok, what) => { ++checks; if (!ok) { ++failed; print("FAIL " + what); } };
page(read("src/melodee/web/static/modules.html"));
const el = id => document.getElementById(id);

const plugin = over => Object.assign({id: "poly", name: "Poly", description: "Polysynth", author: "Ellic Studio", type: "sound_generator",
  subcategory: "", repo: "", branch: "", asset: "", min_host: "", requires: "", tags: [], needs: [], latest: "1.1.0", published: "",
  in_catalog: true, installed: false, installed_version: "", update: false, support: "yes", why_not: "", needed_by: [], python: null,
  again: "", settings: [], takes_all: false, size: 772880}, over);
const effect = over => plugin(Object.assign({type: "audio_fx"}, over));
const stateOf = over => Object.assign({lent: false, catalog: {live: true, at: 1765000000, age: 30, error: ""},
  network: {state: "online", why: ""}, card: "/card", job: null, queue: [], last: null, taxonomy: null, modules: [plugin()],
  upload: {most: 0, refused: ""}}, over);
const hostile = "<img src=x onerror=alert(1)>";

let mpc = stateOf(), schwung = stateOf({modules: [plugin({id: "fake", name: "Fake"})], upload: {most: 1 << 20, refused: ""}}), held = false;
const posts = () => requests.filter(r => r.method === "POST").map(r => r.url);
answer = r => r.method === "POST" ? [202, {queued: ""}] : held ? null
  : r.url === "/store/state" ? [200, mpc] : r.url === "/schwung/state" ? [200, schwung] : null;
const poll = () => advance(10000);
const row = name => [...document.querySelectorAll("li.mod")].find(li => li.querySelector(".name").textContent === name);
const side = name => document.querySelector('[data-source="' + name + '"]');
// What can be read on the page, the search field's words with it.
const seen = e => e.nodeType === 3 ? e.data : e.hidden ? ""
  : [e.placeholder, e.getAttribute("aria-label"), ...e.childNodes.map(seen)].filter(Boolean).join(" ");

(async () => {
  // At first a browser that keeps nothing (tests/page_keeps_nothing.js): the page works all the same.
  mpc = stateOf({modules: [effect({id: "amp", name: "Amp"}), plugin({name: hostile, author: hostile, description: hostile}),
                           effect({id: "bugz", name: "Bugz", subcategory: "GreasyCratez", author: "GreasyCratez"}), plugin({id: "pd", name: "PD"})]});
  document.dispatchEvent({type: "DOMContentLoaded"});
  await settle();

  // ---- What opens: Ellic Studio, its instruments, its effects, then GreasyCratez's.
  check(requests[0].url === "/store/state", "Ellic Studio's list is asked for first (" + requests[0].url + ")");
  check(side("ellic").getAttribute("aria-pressed") === "true" && side("schwung").getAttribute("aria-pressed") === "false", "Ellic Studio is lit");
  const heads = [...document.querySelectorAll("#groups .group-head")].map(h => h.textContent);
  check(JSON.stringify(heads) === '["Instruments2","Effects1","GreasyCratez1"]', "the groups, in order (" + heads + ")");
  const pads = [...document.querySelectorAll("#kinds .pad")].filter(p => !p.hidden).map(p => p.querySelector(".pad-name").textContent);
  check(JSON.stringify(pads) === '["All","Instruments","Effects","GreasyCratez","Installed"]', "the filters (" + pads + ")");
  check(!!row(hostile) && row(hostile).querySelectorAll("img").length === 0, "a name that is HTML is shown as text");
  check(el("from-file").hidden, "no file to send on this side");
  check(!/module|catalog/i.test(seen(el("modules"))), "no module and no catalog in its words (" + (/.{30}(module|catalog).{30}/i.exec(seen(el("modules"))) || "")[0] + ")");

  // ---- A filter, and the search.
  const padOf = name => [...document.querySelectorAll("#kinds .pad")].find(p => p.querySelector(".pad-name").textContent === name);
  padOf("GreasyCratez").click();
  check(document.querySelectorAll("li.mod").length === 1 && !!row("Bugz"), "GreasyCratez alone");
  padOf("Effects").click();
  check(document.querySelectorAll("li.mod").length === 1 && !!row("Amp"), "the effects of no group");
  padOf("All").click();
  el("search").value = "greasy";
  el("search").dispatchEvent({type: "input"});
  check(document.querySelectorAll("li.mod").length === 1 && !!row("Bugz"), "found by its group's name");
  el("search").value = "";
  el("search").dispatchEvent({type: "input"});

  // ---- What each button asks, and the removal's question, both ways.
  row("PD").querySelector(".go").click();
  await settle();
  check(posts().pop() === "/store/install?id=pd", "Install (" + posts().pop() + ")");
  el("refresh").click();
  await settle();
  check(posts().pop() === "/store/refresh", "Check again (" + posts().pop() + ")");
  mpc = stateOf({modules: [plugin({installed: true, installed_version: "1.1.0"}), plugin({id: "pd", name: "PD", installed: true, update: true, takes_all: true})]});
  await poll();
  const asks = (name, stay) => {
    const li = row(name), words = li.querySelector(".ask-words").textContent;
    check(/^Remove \S+ from the card\? You can install it again\./.test(words) && /Files you added go too\.$/.test(words) === !stay
          && /Files you added stay\.$/.test(words) === stay, "the question for " + name + " (" + words + ")");
  };
  row("Poly").querySelector(".rm").click();
  asks("Poly", true);
  row("Poly").querySelector(".keep").click();
  check(!/remove/.test(posts().pop()), "Keep posts nothing");
  row("PD").querySelector(".rm").click();
  asks("PD", false);
  row("PD").querySelector(".yes").click();
  await settle();
  check(posts().pop() === "/store/remove?id=pd&takes_all=1", "Remove, saying that added files go (" + posts().pop() + ")");
  check(el("update-all").hidden && !row("PD").querySelector(".go").hidden && row("PD").querySelector(".go").textContent === "Update",
        "an update of one copied there by hand: its own Update, no Update all");
  const two = over => [plugin(Object.assign({installed: true, installed_version: "1.1.0"}, over)), plugin({id: "pd", name: "PD", installed: true, update: true, takes_all: true}),
                       plugin({id: "chip", name: "Chip", installed: true, update: true})];
  mpc = stateOf({modules: two()});
  await poll();
  check(!el("update-all").hidden && el("update-all").textContent === "Update all (1)", "Update all counts what it updates (" + el("update-all").textContent + ")");
  el("update-all").click();
  await settle();
  check(posts().pop() === "/store/update-all", "Update all (" + posts().pop() + ")");

  // ---- The card changes while a removal is asked about: the question and its yes stay as they were, for the MPC to refuse.
  row("Poly").querySelector(".rm").click();
  mpc = stateOf({modules: two({takes_all: true})});
  await poll();
  asks("Poly", true);
  row("Poly").querySelector(".yes").click();
  await settle();
  check(posts().pop() === "/store/remove?id=poly", "the yes says what was asked (" + posts().pop() + ")");
  row("Poly").querySelector(".rm").click();
  asks("Poly", false);
  row("Poly").querySelector(".keep").click();

  // ---- A result dismissed stays so, with nothing kept by the browser either.
  mpc = stateOf({modules: two(), last: {do: "remove", id: "poly", ok: false, why: "the card changed. Look again"}});
  await poll();
  check(!el("last").hidden && el("last-words").textContent === "Not removed: Poly. The card changed. Look again.", "refused by the store, and why (" + el("last-words").textContent + ")");
  el("last-close").click();
  await poll();
  mpc = stateOf({modules: two({again: "Its panel is missing"}), last: mpc.last});
  await poll();
  check(el("last").hidden, "dismissed: not shown again");

  // ---- A version not known is left unsaid.
  row("PD").querySelector(".more").click();
  const version = row("PD").querySelector(".ver").textContent;
  check(version === "1.1.0 out", "an update over a version not known (" + version + ")");
  check(/Version1\.1\.0 out/.test(row("PD").querySelector(".mod-more").textContent), "and in its details (" + row("PD").querySelector(".mod-more").textContent + ")");
  check(/Download0\.7 MB/.test(row("PD").querySelector(".mod-more").textContent), "its size");

  // ---- Its panel missing: said once each, and Install again.
  mpc = stateOf({modules: [effect({id: "bugz", name: "Bugz", subcategory: "GreasyCratez", installed: true, installed_version: "1.1.0", again: "Its panel is missing"})],
                 last: {do: "install", id: "bugz", ok: true, why: "Bugz is installed, but its panel is missing: no answer"}});
  await poll();
  check(row("Bugz").querySelector(".why").textContent === "Its panel is missing." && row("Bugz").querySelector(".go").textContent === "Install again"
        && !row("Bugz").querySelector(".go").hidden, "a panel missing: Install again");
  check(el("last-words").textContent === "Bugz is installed, but its panel is missing: no answer.", "and the last install's result (" + el("last-words").textContent + ")");

  // ---- A job, the card away.
  mpc = stateOf({job: {do: "install", id: "poly", step: "download", done: 1 << 20, total: 4 << 20}, queue: [{do: "update_all", id: ""}]});
  await poll();
  check(/Downloading Poly/.test(el("job").textContent) && /1\.0 of 4\.0 MB/.test(el("job").textContent), "a download (" + el("job").textContent + ")");
  mpc = stateOf({card: ""});
  await poll();
  check(/^No SD card in the MPC\. Plug-ins are kept on the card/.test(el("card-note").textContent) && !el("card-note").hidden, "no card (" + el("card-note").textContent + ")");
  check(row("Poly").querySelector(".go").getAttribute("aria-disabled") === "true", "no card: nothing to install onto");
  check(!/module|catalog/i.test(seen(el("modules"))), "still neither word");

  // ---- The other side: remembered, its own list, an answer for the side left dropped.
  keepAgain();
  held = true;
  await poll();
  const late = requests.filter(r => r.url === "/store/state" && !r.done);
  check(late.length === 1, "a poll of the list out");
  side("schwung").click();
  held = false;
  late[0].reply(200, stateOf({modules: [plugin({id: "late", name: "Late"})]}));
  await settle();
  check(!!row("Fake") && !row("Late") && !row("Poly"), "Schwung's modules, nothing of the list");
  check(!el("from-file").hidden && side("schwung").getAttribute("aria-pressed") === "true", "Schwung's file to send");
  check(localStorage.getItem("melodee.more") === "schwung", "the choice is remembered");
  row("Fake").querySelector(".go").click();
  await settle();
  check(posts().pop() === "/schwung/install?id=fake", "Schwung's Install (" + posts().pop() + ")");
  side("ellic").click();
  await settle();
  check(!!row("Poly") && !row("Fake") && el("from-file").hidden && localStorage.getItem("melodee.more") === "ellic", "and back");

  // ---- A refusal that comes once the other side is shown: kept for its own, and shown there when it is chosen again.
  mpc = stateOf();
  await poll();
  const answers = answer;
  answer = r => r.method === "POST" ? null : answers(r);
  row("Poly").querySelector(".go").click();
  await settle();
  const refusal = requests.filter(r => r.method === "POST" && !r.done);
  check(refusal.length === 1, "an install not answered yet");
  side("schwung").click();
  await settle();
  refusal[0].reply(409, {error: "The MPC is busy with other plug-ins: try again once the queue is done"});
  await settle();
  check(!!row("Fake") && el("last").hidden, "not said over Schwung's modules");
  side("ellic").click();
  await settle();
  check(!el("last").hidden && /^The MPC is busy with other plug-ins/.test(el("last-words").textContent), "said on its own side (" + el("last-words").textContent + ")");
  side("schwung").click();
  await settle();
  side("ellic").click();
  await settle();
  check(el("last").hidden, "once");
  answer = answers;

  // ---- The tab hidden: nothing asked until it is shown, then at once.
  const asked = () => requests.filter(r => r.url === "/store/state").length;
  let before = asked();
  mpc = stateOf({job: {do: "install", id: "poly", step: "install", done: 0, total: 0}});
  document.hidden = true;
  dispatchWindow({type: "visibilitychange"});
  await advance(60000);
  check(asked() === before, "hidden: no polls (" + (asked() - before) + ")");
  document.hidden = false;
  dispatchWindow({type: "visibilitychange"});
  await settle();
  check(asked() === before + 1 && /Installing Poly/.test(el("job").textContent), "shown: asked at once");
  before = asked();
  await advance(3000);
  check(asked() === before + 3, "and every second again while a job runs (" + (asked() - before) + ")");
  held = true;
  await advance(1000);
  document.hidden = true; // while one is out: the last
  dispatchWindow({type: "visibilitychange"});
  held = false;
  requests.filter(r => r.url === "/store/state" && !r.done).forEach(r => r.reply(200, mpc));
  before = asked();
  await advance(60000);
  check(asked() === before, "hidden with one out: none after it (" + (asked() - before) + ")");

  print("plug-in list page: " + checks + " checks, " + failed + " failed");
})().catch(e => { print("FAIL threw: " + e + "\n" + (e && e.stack)); print("plug-in list page: threw"); });
