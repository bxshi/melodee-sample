// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Get more's decisions on Schwung's side (src/melodee/web/static/modules.js), its script run on its own HTML in the stand-in of
// tests/page_document.js, the MPC's answers made up here as the manager gives them (manager.cpp state_json(), the
// route's "lent" added): the offline panel over a try that fails slowly, what a poll redraws, the links it makes, a post
// made while a poll is out, the card away, the words, and the checks before a file is sent.
"use strict";
let checks = 0, failed = 0;
const check = (ok, what) => { ++checks; if (!ok) { ++failed; print("FAIL " + what); } };
page(read("src/melodee/web/static/modules.html"));
const el = id => document.getElementById(id);

const module = over => Object.assign({id: "fake", name: "Fake", description: "A stand-in", author: "tests", type: "sound_generator",
  subcategory: "", repo: "", branch: "main", asset: "", min_host: "", requires: "", tags: [], needs: [], latest: "1.0.0", published: "",
  in_catalog: true, installed: false, installed_version: "", update: false, support: "yes", why_not: "", needed_by: []}, over);
const online = {live: true, at: 1765000000, age: 30, error: ""};
const saved = {live: false, at: 1765000000, age: 600, error: "the catalog could not be fetched: no answer"};
const stateOf = over => Object.assign({lent: false, catalog: online, network: {state: "online", why: ""}, card: "/card/Melodee/Schwung",
  job: null, queue: [], last: null, host_version: "1.10.0", taxonomy: null, modules: [module()],
  upload: {most: 64 << 20, refused: ""}}, over);

// The MPC: the state as `mpc` holds it, a post answered by `posted` (which may change it); a state asked while `held`
// waits for the test.
let mpc = stateOf(), held = false;
let posted = () => [202, {queued: "refresh"}];
const isState = r => r.url.startsWith("/schwung/state");
answer = r => isState(r) ? (held ? null : [200, mpc]) : r.method === "POST" && r.url.startsWith("/schwung/") && !r.xhr ? posted(r) : null;
const asked = () => requests.filter(isState).length;
const poll = () => advance(10000); // the page's slowest poll: whatever it asked by then, answered and shown

(async () => {
  localStorage.setItem("melodee.more", "schwung"); // the side of the page chosen before (tests/plugin_list_page.js: the other)
  document.dispatchEvent({type: "DOMContentLoaded"});
  await settle();
  check(asked() === 1, "the state asked at once");

  // ---- Offline, a saved copy of the catalog: the panel, and Try again over a check that fails at once.
  const tryAgain = el("try-again"), offline = el("offline");
  mpc = stateOf({catalog: saved, network: {state: "offline", why: "no route"}});
  await poll();
  check(!offline.hidden, "the panel is shown offline");
  tryAgain.focus();
  posted = () => [202, {queued: "refresh"}]; // done before the state is asked again: still offline
  tryAgain.click();
  await advance(2000);
  check(!offline.hidden && document.activeElement === tryAgain, "a quick failed try: the panel and its focus stay");
  check(tryAgain.textContent === "Try again" && tryAgain.getAttribute("aria-disabled") !== "true", "a quick failed try: Try again again");
  check(/still no answer/i.test(offline.textContent), "a quick failed try: says still no answer");

  // ---- A try that takes 6 s on the MPC (it asks the USB lease for up to 20 s) and fails.
  await poll();
  posted = () => { mpc = stateOf({catalog: saved, network: {state: "offline", why: "no route"}, queue: [{do: "refresh", id: ""}]}); return [202, {queued: "refresh"}]; };
  tryAgain.focus();
  tryAgain.click();
  await settle();
  mpc = stateOf({catalog: saved, network: {state: "offline", why: "no route"}, job: {do: "refresh", id: "", step: "catalog", done: 0, total: 0}});
  let kept = true, busy = true;
  for (let t = 0; t < 6000; t += 250) {
    await advance(250);
    kept = kept && !offline.hidden && tryAgain.shown && document.activeElement === tryAgain;
    busy = busy && tryAgain.textContent === "Trying…" && tryAgain.getAttribute("aria-disabled") === "true";
  }
  check(kept, "a slow try: the panel stays, and the focus on Try again");
  check(busy, "a slow try: Trying… and not pressable while it runs");
  check(!/still no answer/i.test(offline.textContent), "a slow try: no result before it is done");
  mpc = stateOf({catalog: Object.assign({}, saved, {age: 606}), network: {state: "offline", why: "no route"}});
  await advance(1500);
  check(!offline.hidden && document.activeElement === tryAgain, "a slow failed try: the panel and focus stay after it");
  check(tryAgain.textContent === "Try again" && tryAgain.getAttribute("aria-disabled") !== "true", "a slow failed try: Try again again");
  check(/still no answer/i.test(offline.textContent), "a slow failed try: says still no answer");

  // ---- A try that works: the panel goes, the focus to what stays.
  posted = () => { mpc = stateOf({catalog: saved, network: {state: "offline", why: ""}, job: {do: "refresh", id: "", step: "catalog", done: 0, total: 0}}); return [202, {queued: "refresh"}]; };
  tryAgain.focus();
  tryAgain.click();
  await advance(1500);
  check(!offline.hidden && document.activeElement === tryAgain, "a try running: the panel stays");
  mpc = stateOf();
  await advance(1500);
  check(offline.hidden, "a try that works: the panel goes");
  check(document.activeElement !== document.body && document.activeElement.shown, "a try that works: the focus is kept on the page");

  // ---- A poll redraws only what changed: a link in a row keeps the keyboard's focus.
  posted = () => [202, {queued: "install"}];
  mpc = stateOf({modules: [module({installed: true, installed_version: "1.0.0", requires: "Sound fonts (.sf2) of your own", repo: "someone/fake"})]});
  await poll();
  const row = document.querySelector("li.mod");
  row.querySelector(".more").click();
  await settle();
  const folder = row.querySelector(".needs a"), repo = row.querySelector(".mod-more a");
  check(!!folder && !!repo, "an installed module's folder link and its repository's");
  folder.focus();
  for (let age = 31; age < 34; ++age) {
    mpc = Object.assign({}, mpc, {catalog: Object.assign({}, online, {age})});
    await poll();
  }
  check(document.activeElement === folder, "the folder link keeps focus over polls");
  repo.focus();
  mpc = Object.assign({}, mpc, {catalog: Object.assign({}, online, {age: 40})});
  await poll();
  check(document.activeElement === repo, "the repository link keeps focus over a poll");
  mpc = Object.assign({}, mpc, {modules: [Object.assign({}, mpc.modules[0], {requires: "Samples of your own", author: "someone else"})]});
  await poll();
  check(/Samples of your own/.test(row.querySelector(".needs").textContent) && /someone else/.test(row.querySelector(".mod-more").textContent),
        "what changed is shown");

  // ---- The only link made from the catalog: https://github.com/ and a repository's owner/name, opened apart.
  const repos = ["someone/fake", "javascript:alert(1)", "a/b/c", "../x", "", "evil.com/x?y", " a/b"];
  mpc = stateOf({modules: repos.map((r, i) => module({id: "m" + i, name: "M" + i, repo: r}))});
  await poll();
  for (const li of document.querySelectorAll("li.mod")) if (li.querySelector(".more").getAttribute("aria-expanded") !== "true") li.querySelector(".more").click();
  await settle();
  const links = document.querySelectorAll("#groups a");
  check(links.length === 1 && links[0].href === "https://github.com/someone/fake" && links[0].target === "_blank"
        && links[0].rel === "noopener noreferrer", "one repository link, to GitHub, opened apart");
  for (const a of document.querySelectorAll("a"))
    check(/^(https:\/\/github\.com\/[\w.-]+\/[\w.-]+|\/files#[^:]*|http:\/\/melodee\.local\/modules)$/.test(a.href), "a link to " + a.href);

  // ---- A post made while a poll is out: asked again once that one is in, not at the next poll.
  mpc = stateOf();
  await poll();
  held = true;
  await poll(); // a poll out, unanswered
  const out = requests.filter(r => isState(r) && !r.done);
  check(out.length === 1, "a poll out");
  el("refresh").click();
  await settle();
  const before = asked();
  held = false;
  out[0].reply(200, mpc);
  await settle();
  check(asked() > before, "a post's change asked for once the poll out is in");
  await poll();

  // ---- The words.
  mpc = stateOf({modules: [module({id: "dexed", name: "Dexed", requires: "Optional additional .syx patch banks"}),
                           module({id: "control", name: "Control", type: "tool", subcategory: "tools", support: "move_only",
                                   why_not: "Move only: it takes over the Move's pads, steps and screen"})]});
  await poll();
  const dexed = [...document.querySelectorAll("li.mod")].find(li => li.querySelector(".name").textContent === "Dexed");
  const needs = dexed.querySelector(".needs").textContent;
  check(/^Files you can add/.test(needs) && !/Needs files/.test(needs), "optional files: Files you can add (" + needs + ")");
  const move = [...document.querySelectorAll("li.mod")].find(li => li.querySelector(".name").textContent === "Control");
  const why = move.querySelector(".why").textContent;
  check(!/move only/i.test(why) && (why.match(/Ableton Move/g) || []).length === 1 && /: it takes over the Move's pads, steps and screen\.$/.test(why),
        "Move only said once (" + why + ")");
  check(move.style["--stripe"] !== "var(--dim)", "a Move only row's words not in --dim");

  // ---- The card lent: no count of what is installed, no result from before.
  mpc = stateOf({last: {do: "install", id: "fake", ok: true, why: ""}, modules: [module({installed: true, installed_version: "1.0.0"})]});
  await poll();
  const installedPad = document.querySelector('.pad[data-kind="installed"] .pad-count');
  check(installedPad.textContent === "1" && !el("last").hidden, "the card home: the count and the result");
  mpc = stateOf({lent: true, card: "", last: {do: "install", id: "fake", ok: true, why: ""}, modules: [module()]});
  await poll();
  check(installedPad.textContent === "", "the card lent: no count (" + installedPad.textContent + ")");
  check(el("last").hidden, "the card lent: no result from before (" + el("last").textContent + ")");
  mpc = stateOf({card: "", last: {do: "install", id: "fake", ok: true, why: ""}, modules: [module()]});
  await poll();
  check(installedPad.textContent === "" && el("last").hidden, "no card: no count, no result");

  // ---- A file: refused here, before it is sent, for what the MPC would refuse it for; a reset said as what it may be.
  mpc = stateOf({upload: {most: 1 << 20, refused: ""}});
  await poll();
  const input = el("file-input"), say = el("file-say");
  const send = async file => { input.files = [file]; input.dispatchEvent({type: "change"}); await settle(); };
  const sent = () => requests.filter(r => r.xhr).length;
  let was = sent();
  await send({name: "big.tar.gz", size: 2 << 20});
  check(sent() === was && /too big/i.test(say.textContent), "too big: said, not sent (" + say.textContent + ")");
  mpc = stateOf({upload: {most: 64 << 20, refused: "the card is still being read: try again in a moment"}});
  await send({name: "fake.tar.gz", size: 1000});
  check(sent() === was && /still being read/.test(say.textContent), "the card not read yet: said, not sent (" + say.textContent + ")");
  mpc = stateOf({upload: {most: 64 << 20, refused: "the queue is full: try again once a job is done"}});
  await send({name: "fake.tar.gz", size: 1000});
  check(sent() === was && /queue is full/.test(say.textContent), "the queue full: said, not sent (" + say.textContent + ")");
  mpc = stateOf();
  await send({name: "a:b?*.TGZ", size: 1000});
  const xhr = requests.filter(r => r.xhr);
  check(xhr.length === was + 1 && xhr[xhr.length - 1].url === "/schwung/upload?name=" + encodeURIComponent("a:b?*.TGZ"), "any .tgz sent, its name as sent");
  xhr[xhr.length - 1].fail();
  await settle();
  check(say.textContent !== "The MPC stopped answering." && /may have refused it/.test(say.textContent), "a reset said as what it may be (" + say.textContent + ")");

  print("modules page: " + checks + " checks, " + failed + " failed");
})().catch(e => { print("FAIL threw: " + e + "\n" + (e && e.stack)); print("modules page: threw"); });
