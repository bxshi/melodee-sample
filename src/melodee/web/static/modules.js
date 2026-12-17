// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The Get more tab (modules.html), one side of it at a time: Ellic Studio's plug-in list as the MPC's store holds it
// (/store/state), or Schwung's catalog as its manager does (/schwung/state); the two states have one shape. And their
// jobs: install, update, remove, and on Schwung's side a module's archive sent from the computer and a module's
// settings. Anyone can write to the catalog, so every word of either goes in as text (textContent), never as markup, and
// the one link made from it is to a module's repository on GitHub. The state is asked every second while a job runs,
// every ten seconds otherwise, and not at all while the tab is hidden; each poll changes only what changed in it (a link
// or button keeps the keyboard's focus).
// tests/modules_page.js and tests/plugin_list_page.js check what it decides.
"use strict";
(() => {
  const el = id => document.getElementById(id);
  const make = (tag, cls, text) => {
    const e = document.createElement(tag);
    if (cls) e.className = cls;
    if (text !== undefined) e.textContent = text;
    return e;
  };
  // The two sides: where each is asked, what its things and its list are called, its kinds. `keep`: its names in the
  // session's storage. `flash`, [words, kind]: the MPC's refusal of what was asked there last, shown until dismissed,
  // asked again or left; one that comes after the side was left is shown once it is chosen again.
  const SIDES = {
    ellic: {path: "/store", keep: "plugins.", list: "list", thing: "plug-in", things: "plug-ins",
      lead: "Instruments and effects for Melodee. They install onto the SD card, ready in the plug-in picker.",
      kinds: [
        {key: "sound_generator", name: "Instruments", one: "Instrument", tone: "var(--coral)"},
        {key: "audio_fx", name: "Effects", one: "Effect", tone: "var(--mint)"},
      ]},
    schwung: {path: "/schwung", keep: "modules.", list: "catalog", thing: "module", things: "modules",
      lead: "Synths and effects for Melodee, from Schwung's catalog. They install onto the SD card, ready in the rack's slots.",
      kinds: [
        {key: "sound_generator", name: "Synths", tone: "var(--coral)", folder: "sound_generators"},
        {key: "audio_fx", name: "Audio FX", tone: "var(--mint)", folder: "audio_fx"},
        {key: "midi_fx", name: "MIDI FX", tone: "var(--lilac)", folder: "midi_fx"},
      ]},
  };
  // The side chosen, kept by the browser where it keeps anything.
  const CHOICE = "melodee.more";
  // The browser's storage by name. One told to keep nothing throws as soon as it is named, and a full one as it is
  // written to: what it does not take is kept here, for as long as the page is open.
  function kept(area) {
    const here = new Map();
    const of = (does, otherwise) => { try { return does(window[area]); } catch (e) { return otherwise(); } };
    return {
      getItem: key => here.has(key) ? here.get(key) : of(s => s.getItem(key), () => null),
      setItem: (key, value) => of(s => { s.setItem(key, value); here.delete(key); }, () => { here.set(key, String(value)); }),
      removeItem: key => { here.delete(key); of(s => s.removeItem(key), () => {}); },
    };
  }
  const store = kept("sessionStorage"), browser = kept("localStorage");
  let side = SIDES.ellic;
  const plugins = () => side === SIDES.ellic;

  // The side's kinds; on Ellic Studio's, then one for each group its list has (GreasyCratez), whose plug-ins are in that
  // one alone. The same objects for as long as the state is the same.
  let kindList = [], kindsOf = null;
  function kinds() {
    if (!plugins() || !state) return side.kinds;
    if (kindsOf !== state) {
      const groups = [...new Set(state.modules.map(m => m.subcategory).filter(Boolean))];
      kindList = [...side.kinds, ...groups.map(name => ({key: "group:" + name, name, tone: "var(--lilac)"}))];
      kindsOf = state;
    }
    return kindList;
  }
  const kindOf = m => kinds().find(k => k.key === (plugins() && m.subcategory ? "group:" + m.subcategory : m.type));
  const REPO = /^[A-Za-z0-9][A-Za-z0-9-]{0,38}\/(?!\.\.?$)[A-Za-z0-9._-]{1,100}$/; // GitHub's owner/name: no path out of it

  let state = null, raw = "", timer = 0, asking = false, uploading = false;
  let again = false, asks = 0, answered = 0; // a poll asked for while one is out; polls begun, and the one shown last's
  // Try again: under way from the post until a state asked after it shows no check; `tryFrom` the polls begun by then.
  let trying = false, tryFrom = Infinity, tried = false, wasOffline = false;
  const shownAs = () => ({kind: store.getItem(side.keep + "kind") || "all", sub: store.getItem(side.keep + "sub") || "", search: ""});
  let view = null; // from start() on
  const rows = new Map(); // id: the module's lane, kept from one state to the next (focus stays where it was)
  const opened = new Set(); // ids whose details are open
  // The id whose removal is being asked about, and whether files added to its folder go too, as the question says it: the
  // MPC is told the same, and refuses where the card has changed since.
  let confirming = "", allGo = false;

  // ---- Words

  const sentence = t => (t = String(t || "").trim().replace(/[\s,;:]+$/, "")) ? t[0].toUpperCase() + t.slice(1) + (/[.!?]$/.test(t) ? "" : ".") : "";
  const upper = t => t[0].toUpperCase() + t.slice(1);
  const put = (node, text) => { if (node.textContent !== text) node.textContent = text; };
  // A part built again only when what it shows changes, so a poll leaves a link in it as it was (focus and all).
  const built = new WeakMap();
  function rebuild(node, key, build) {
    if (built.get(node) === key) return;
    built.set(node, key);
    node.replaceChildren();
    build();
  }
  const mb = b => (b / 1048576).toFixed(b < 10485760 ? 1 : 0);
  function ago(seconds) {
    if (seconds < 90) return "just now";
    if (seconds < 3600) return Math.round(seconds / 60) + " min ago";
    if (seconds < 86400 * 2) return Math.round(seconds / 3600) + " h ago";
    return Math.round(seconds / 86400) + " days ago";
  }
  const byId = id => (state && state.modules.find(m => m.id === id)) || null;
  const nameOf = id => { const m = byId(id); return m && m.name ? m.name : id; };
  const hasCard = () => !!(state && state.card) && !state.lent;
  function subLabel(m) {
    const t = state && state.taxonomy;
    const list = t && t.subcategories && t.subcategories[m.type];
    const found = (Array.isArray(list) ? list : []).find(s => s && s.id === m.subcategory)
      || (t && Array.isArray(t.categories) ? t.categories : []).find(s => s && s.id === m.subcategory);
    return found && typeof found.label === "string" ? found.label : m.subcategory;
  }
  function jobWords(job) {
    const name = job.do === "install_file" ? job.id : nameOf(job.id);
    switch (job.step) {
      case "catalog": return "Checking the " + side.list;
      case "release": return "Finding the latest " + name;
      case "download": return "Downloading " + name;
      case "install": return (job.do === "update_all" ? "Updating " : "Installing ") + name;
      case "remove": return "Removing " + name;
      case "setting": return "Saving a setting of " + name;
      default: return job.do === "refresh" ? "Checking the " + side.list : job.do === "update_all" ? "Updating " + side.things : "Getting ready";
    }
  }
  const chipWords = {release: "Starting", download: "Downloading", install: "Installing", remove: "Removing"};
  function queued(job) {
    const name = job.do === "install_file" ? job.id : nameOf(job.id);
    return {install: "install " + name, remove: "remove " + name, install_file: "install " + name,
            update_all: "update all", refresh: "check the " + side.list, setting: "save a setting of " + name}[job.do] || job.do;
  }
  function lastWords(last) {
    const name = nameOf(last.id); // an installed file's: the module it was
    const why = sentence(last.why);
    if (last.ok) {
      if (plugins() && last.do === "install" && why) return [why, "notice"]; // "Echo is installed, but its panel is missing"
      const done = {install: "Installed " + name + ".", install_file: "Installed " + name + " from the file.",
                    remove: "Removed " + name + ".", update_all: upper(side.things) + " updated."}[last.do];
      if (last.do === "setting") // "Discogs Token saved": a module reads its keys as it starts
        return [name + ": " + why + ". " + name + " uses it from the next time it is loaded.", "ok"];
      return done ? [done + (why ? " " + why : ""), why ? "notice" : "ok"] : null;
    }
    const not = {install: "Not installed: " + name + ".", install_file: "Not installed: " + last.id + ".",
                 remove: "Not removed: " + name + ".", update_all: "Not everything was updated.",
                 setting: "Not saved: " + name + "."}[last.do];
    return not ? [not + (why ? " " + why : ""), "bad"] : null;
  }

  // ---- Asking the MPC

  async function ask() {
    clearTimeout(timer);
    if (uploading) return;
    if (asking) { again = true; return; } // a post's change: asked for once the poll out is in, not ten seconds on
    asking = true;
    const n = ++asks, from = side;
    try {
      const r = await fetch(from.path + "/state", {cache: "no-store"});
      const text = r.ok ? await r.text() : "";
      if (text && from === side) { // the other side's answer, come after the switch, is dropped
        answered = n;
        if (text !== raw || trying) {
          raw = text;
          state = JSON.parse(text);
          show();
        }
      }
    } catch (e) { /* the header's link says the MPC is gone */ }
    asking = false;
    if (again) {
      again = false;
      return ask();
    }
    const first = state && !state.catalog.at && !state.catalog.error; // the first look at the catalog, under way
    const working = state && (state.job || state.queue.length || first);
    if (!document.hidden) timer = setTimeout(ask, working ? 1000 : 10000); // hidden: asked at once when it is shown
  }

  // `then(ok)` once the MPC has answered, before the state is asked again.
  async function post(path, then, body = "") {
    const from = side;
    let ok = false, said = null;
    try {
      const r = await fetch(path, {method: "POST", headers: {"X-Melodee": "1"}, body});
      ok = r.ok;
      if (!r.ok) {
        let why = "The MPC refused it";
        try { why = (await r.json()).error || why; } catch (e) { /* no words came */ }
        said = [sentence(why), "bad"];
      }
    } catch (e) {
      said = ["The MPC stopped answering.", "bad"];
    }
    from.flash = said;
    if (ok) store.removeItem(from.keep + "dismissed");
    if (from !== side) return; // its side is not shown any more
    if (then) then(ok);
    if (state) showLast();
    raw = ""; // shown again, whatever came
    return ask();
  }

  // ---- The page's parts

  function showCatalog() {
    const c = state.catalog, line = el("catalog-line"), words = el("catalog-words");
    const checking = !!(state.job && (state.job.do === "refresh" || state.job.step === "catalog")) || state.queue.some(j => j.do === "refresh");
    let s, w;
    if (checking) { s = "busy"; w = "Checking the " + side.list; }
    else if (c.live) { s = "on"; w = upper(side.list) + " up to date, checked " + ago(c.age || 0); }
    else if (c.at) { s = "stale"; w = "Saved copy of the " + side.list + ", from " + ago(c.age || 0); }
    else if (c.error) { s = "off"; w = "No " + side.list + " yet"; }
    else { s = "busy"; w = "Reading the " + side.list; }
    line.dataset.state = s;
    put(words, w);
    line.title = c.error || "";
    el("refresh").setAttribute("aria-disabled", String(checking));

    // The panel as the last check left it, kept while one runs (on the MPC it asks the USB lease for up to 20 s): it,
    // the focus in it and the list under it stay put, and Try again says Trying… until the check is done.
    const offline = !c.live && state.network.state === "offline";
    if (trying && answered > tryFrom && !checking) { trying = false; tried = offline; }
    if (!checking && !trying) wasOffline = offline;
    if (!wasOffline) tried = false;
    const box = el("offline");
    if (!wasOffline && !box.hidden && box.contains(document.activeElement)) el("refresh").focus(); // never hidden under it
    box.hidden = !wasOffline;
    showTry();
    put(el("catalog-error"), !c.live && !checking && !wasOffline ? sentence(c.error) : "");
    el("catalog-error").hidden = !el("catalog-error").textContent;
    put(el("offline-why"), wasOffline && c.at ? "Until then, this is the " + side.list + " as it was " + ago(c.age || 0) + "." : "");
    el("browse").hidden = !c.at && !state.modules.length;
  }

  function showTry() {
    const b = el("try-again");
    put(b, trying ? "Trying…" : "Try again");
    b.setAttribute("aria-disabled", String(trying));
    put(el("try-said"), tried && !trying ? "Still no answer. Check the steps above, then try again." : "");
  }

  function showCard() {
    const n = el("card-note");
    if (state.lent) n.textContent = "The SD card is with your computer. Take it back on the MPC to install or remove " + side.things + ".";
    else if (!state.card) n.textContent = "No SD card in the MPC. " + upper(side.things) + " are kept on the card: put one in to install them.";
    n.hidden = hasCard();
    n.className = "note notice";
    el("from-file").hidden = plugins(); // Schwung's: a module downloaded on the computer installs without the MPC online
    el("file-drop").classList.toggle("off", !hasCard());
    el("file-drop").setAttribute("aria-disabled", String(!hasCard()));
  }

  function showJob() {
    const job = state.job, box = el("job");
    const shown = job && !(job.do === "refresh" && !state.queue.length && job.step === "catalog");
    box.hidden = !shown;
    if (shown) {
      put(el("job-words"), jobWords(job));
      const sized = job.step === "download" && job.total > 0;
      put(el("job-size"), sized ? mb(job.done) + " of " + mb(job.total) + " MB" : "");
      const bar = el("job-bar");
      bar.style.width = sized ? Math.min(100, 100 * job.done / job.total) + "%" : "100%";
      bar.parentElement.classList.toggle("working", !sized);
      const next = state.queue.filter(j => j.do !== "refresh");
      el("job-next").hidden = !next.length;
      put(el("job-next"), next.length ? "Then: " + next.slice(0, 4).map(queued).join(", ") + (next.length > 4 ? " and " + (next.length - 4) + " more" : "") : "");
      store.removeItem(side.keep + "dismissed"); // a new result is coming
    }
  }

  function showLast() {
    const box = el("last");
    let words = side.flash, key = "flash";
    // A result from before is the card's: not shown while the card is away (lent or out), when it may not hold.
    if (!words && state.last && !state.job && hasCard()) { words = lastWords(state.last); key = JSON.stringify(state.last); }
    if (!words || store.getItem(side.keep + "dismissed") === key) { box.hidden = true; return; }
    put(el("last-words"), words[0]);
    box.className = "note " + words[1];
    box.dataset.key = key;
    box.hidden = false;
  }

  // ---- The list

  function matches(m, q) {
    if (!q) return true;
    const text = [m.name, m.id, m.author, m.description, m.subcategory, subLabel(m), ...(m.tags || [])].join("\n").toLowerCase();
    return q.split(/\s+/).every(w => text.includes(w));
  }
  function counted(list) {
    return {
      all: list.filter(m => m.support !== "move_only").length,
      installed: list.filter(m => m.installed).length,
      updates: list.filter(m => m.update).length,
      ...Object.fromEntries(kinds().map(k => [k.key, list.filter(m => kindOf(m) === k && m.support !== "move_only").length])),
    };
  }

  function showKinds() {
    const box = el("kinds"), n = counted(state.modules);
    const pads = [{key: "all", name: "All", tone: "var(--sec)"}, ...kinds(),
                  {key: "installed", name: "Installed", tone: "var(--amber)"}, {key: "updates", name: "Updates", tone: "var(--amber)"}];
    if (!pads.some(p => p.key === view.kind)) view.kind = "all"; // a group the list has no more
    rebuild(box, JSON.stringify(pads), () => {
      for (const p of pads) {
        const b = make("button", "pad");
        b.type = "button";
        b.dataset.kind = p.key;
        b.style.setProperty("--tone", p.tone);
        b.append(make("span", "pad-name", p.name), make("span", "pad-count"));
        b.addEventListener("click", () => {
          view.kind = p.key;
          view.sub = "";
          store.setItem(side.keep + "kind", view.kind);
          store.setItem(side.keep + "sub", "");
          showList();
        });
        box.append(b);
      }
    });
    for (const b of box.children) {
      const count = n[b.dataset.kind] || 0;
      const card = b.dataset.kind === "installed" || b.dataset.kind === "updates"; // the card's: no count while it is away
      put(b.querySelector(".pad-count"), card && !hasCard() ? "" : String(count));
      b.setAttribute("aria-pressed", String(b.dataset.kind === view.kind));
      b.hidden = b.dataset.kind === "updates" && !count && view.kind !== "updates";
    }
    const up = el("update-all");
    const updated = state.modules.filter(m => m.update && !m.takes_all).length; // one copied there by hand: only by its own Update
    up.hidden = !updated || !hasCard();
    put(up, "Update all (" + updated + ")");
    up.setAttribute("aria-disabled", String(!hasCard()));
  }

  let subsKey = "";
  function showSubs(list) {
    const box = el("subs"), kind = kinds().find(k => k.key === view.kind);
    const here = kind ? list.filter(m => kindOf(m) === kind && m.support !== "move_only") : [];
    const subs = [...new Set(here.map(m => m.subcategory).filter(Boolean))];
    const order = ((kind && state.taxonomy && state.taxonomy.subcategories && state.taxonomy.subcategories[kind.key]) || []).map(s => s && s.id);
    subs.sort((a, b) => ((order.indexOf(a) + 1) || 999) - ((order.indexOf(b) + 1) || 999) || a.localeCompare(b));
    if (view.sub && !subs.includes(view.sub)) view.sub = "";
    const key = JSON.stringify([view.kind, view.sub, subs.map(id => [id, subLabel({type: kind && kind.key, subcategory: id}), here.filter(m => m.subcategory === id).length])]);
    if (key === subsKey) return;
    subsKey = key;
    box.replaceChildren();
    box.hidden = !kind || subs.length < 2;
    if (box.hidden) return;
    for (const id of ["", ...subs]) {
      const b = make("button", "sub", id ? subLabel({type: kind.key, subcategory: id}) : "Every kind");
      b.type = "button";
      b.setAttribute("aria-pressed", String(view.sub === id));
      b.addEventListener("click", () => { view.sub = id; store.setItem(side.keep + "sub", id); showList(); el("subs").querySelector('[aria-pressed="true"]').focus(); });
      if (id) b.append(make("span", "sub-count", String(here.filter(m => m.subcategory === id).length)));
      box.append(b);
    }
    box.style.setProperty("--tone", kind.tone);
  }

  function row(m) {
    let r = rows.get(m.id);
    if (r) return r;
    const li = make("li", "mod");
    li.id = "module-" + rows.size;
    const main = make("div", "mod-main");
    const title = make("div", "mod-title");
    title.append(make("span", "name"), make("span", "ver"), make("span", "chip"));
    main.append(title, make("div", "mod-by"), make("p", "mod-desc"), make("p", "mod-note needs"), make("p", "mod-note why"));
    const more = make("div", "mod-more");
    more.id = li.id + "-more";
    main.append(more);
    const acts = make("div", "mod-acts");
    const details = make("button", "quiet small more", "Details");
    details.type = "button";
    details.setAttribute("aria-controls", more.id);
    details.addEventListener("click", () => { opened.has(m.id) ? opened.delete(m.id) : opened.add(m.id); fill(li, byId(m.id) || m); });
    const go = make("button", "small go");
    go.type = "button";
    go.addEventListener("click", () => { if (go.getAttribute("aria-disabled") !== "true") post(side.path + "/install?id=" + encodeURIComponent(m.id)); });
    const rm = make("button", "quiet small rm", "Remove");
    rm.type = "button";
    rm.addEventListener("click", () => {
      if (rm.getAttribute("aria-disabled") === "true") return;
      confirming = m.id;
      allGo = !!(byId(m.id) || m).takes_all;
      fill(li, byId(m.id) || m);
      li.querySelector(".ask .keep").focus();
    });
    acts.append(details, go, rm);
    const ask = make("div", "ask");
    ask.setAttribute("role", "group");
    const sure = make("button", "small yes", "Remove");
    sure.type = "button";
    sure.style.setProperty("--tone", "var(--rec)");
    sure.addEventListener("click", () => {
      confirming = "";
      fill(li, byId(m.id) || m);
      li.querySelector(".rm").focus();
      post(side.path + "/remove?id=" + encodeURIComponent(m.id) + (allGo ? "&takes_all=1" : ""));
    });
    const keep = make("button", "quiet small keep", "Keep");
    keep.type = "button";
    keep.addEventListener("click", () => { confirming = ""; fill(li, byId(m.id) || m); li.querySelector(".rm").focus(); });
    ask.append(make("span", "ask-words"), sure, keep);
    const bar = make("span", "gauge row-bar");
    bar.append(make("i"));
    li.append(main, acts, ask, bar);
    rows.set(m.id, li);
    return li;
  }

  function fact(dl, term, value) {
    if (!value) return;
    const d = make("div");
    d.append(make("dt", "", term), make("dd", "", value));
    dl.append(d);
  }

  function fill(li, m) {
    const kind = kindOf(m);
    li.style.setProperty("--stripe", kind ? kind.tone : "var(--mid)"); // its words in it too: readable
    const job = state.job && (state.job.id === m.id) && state.job.do !== "refresh" && state.job.do !== "install_file" ? state.job : null;
    const waiting = state.queue.find(j => j.id === m.id && (j.do === "install" || j.do === "remove"));
    li.classList.toggle("off", m.support !== "yes" && !m.installed);
    li.classList.toggle("working", !!job);
    put(li.querySelector(".name"), m.name || m.id);
    put(li.querySelector(".ver"), m.installed && m.update && m.latest ? (m.installed_version ? m.installed_version + " → " + m.latest : m.latest + " out")
      : m.installed ? m.installed_version : m.latest);

    let chip = "";
    if (job) chip = chipWords[job.step] || "Working";
    else if (waiting) chip = waiting.do === "remove" ? "Removing next" : "Queued";
    else if (m.update) chip = "Update";
    else if (m.installed) chip = m.in_catalog ? "Installed" : "From a file";
    else if (m.support === "move_only") chip = "Move only";
    else if (m.support === "not_working") chip = "Can't run here";
    const c = li.querySelector(".chip");
    put(c, chip);
    c.hidden = !chip;
    c.dataset.tone = m.update ? "update" : m.installed ? "on" : job || waiting ? "busy" : "off";

    const by = li.querySelector(".mod-by");
    const sub = m.subcategory && !plugins() ? subLabel(m) : ""; // a plug-in's group is the kind it is listed in
    rebuild(by, JSON.stringify([sub, m.author]), () => {
      if (sub) by.append(make("span", "sub-name", sub));
      if (m.author) by.append(make("span", "author", m.author)); // as the catalog says it ("X by Y (port: Z)" often)
    });
    put(li.querySelector(".mod-desc"), m.description);

    // Files of its own the module needs (samples, sound fonts), or may be given ("Optional ..."): said before it is
    // installed, and where they go.
    const needs = li.querySelector(".needs");
    needs.hidden = !m.requires || m.support === "move_only";
    rebuild(needs, JSON.stringify([m.requires, kind && kind.folder, m.id, m.installed]), () => {
      if (!m.requires || !kind) return;
      const where = "Melodee/Schwung/modules/" + kind.folder + "/" + m.id + "/";
      const optional = /^\s*optional\b[\s:,-]*/i;
      needs.append(make("strong", "", optional.test(m.requires) ? "Files you can add: " : "Needs files of your own: "),
                   make("span", "", sentence(m.requires.replace(optional, "")) + " "), make("span", "", "They go in "), make("code", "", where));
      if (m.installed) {
        const a = make("a", "", "Open the folder in Files");
        a.href = "/files#" + where.split("/").filter(Boolean).map(encodeURIComponent).join("/");
        needs.append(document.createTextNode(" "), a);
      } else {
        needs.append(make("span", "", ", once it is installed."));
      }
    });

    const why = li.querySelector(".why");
    const needers = (m.needed_by || []).map(nameOf);
    const first = (m.needs || []).filter(id => { const d = byId(id); return !d || !d.installed; }).map(nameOf);
    const moveWhy = String(m.why_not || "").replace(/^\s*move only\s*[:.,-]?\s*/i, ""); // the catalog's reason says it too
    put(why, m.support === "move_only" ? "Runs only on Ableton Move" + (moveWhy ? ": " + moveWhy.trim().replace(/[^.!?]$/, "$&.") : ".")
      : m.support === "not_working" ? sentence(m.why_not)
      : m.installed && m.again ? sentence(m.again)
      : needers.length ? needers.join(", ") + (needers.length > 1 ? " need it: remove them first." : " needs it: remove " + needers[0] + " first.")
      : !m.installed && first.length ? "Installs " + first.join(", ") + " first." : "");
    why.hidden = !why.textContent;

    const go = li.querySelector(".go"), rm = li.querySelector(".rm");
    const can = hasCard() && !job && !waiting;
    go.textContent = m.update ? "Update" : m.installed && m.again ? "Install again" : "Install";
    go.hidden = !m.in_catalog || m.support !== "yes" || (m.installed && !m.update && !m.again);
    go.setAttribute("aria-disabled", String(!can));
    rm.hidden = !m.installed;
    rm.setAttribute("aria-disabled", String(!can || needers.length > 0));
    rm.title = needers.length ? "Needed by " + needers.join(", ") : "";

    const ask = li.querySelector(".ask");
    ask.hidden = confirming !== m.id;
    li.querySelector(".mod-acts").hidden = confirming === m.id;
    put(ask.querySelector(".ask-words"), "Remove " + (m.name || m.id) + " from the card?"
      + (plugins() ? " You can install it again. Files you added " + (allGo ? "go too." : "stay.") : ""));

    const bar = li.querySelector(".row-bar");
    bar.hidden = !job;
    if (job) bar.firstChild.style.width = job.step === "download" && job.total ? 100 * job.done / job.total + "%" : "100%";

    const open = opened.has(m.id), more = li.querySelector(".mod-more");
    li.querySelector(".more").setAttribute("aria-expanded", String(open));
    more.hidden = !open;
    li.classList.toggle("open", open);
    if (open) {
      const typed = side.kinds.find(k => k.key === m.type);
      const facts = [["Kind", typed ? (typed.one || typed.name) + (sub ? ", " + sub : "") : m.type],
        ["Version", !m.installed ? m.latest // one installed whose version is not known: left unsaid
          : [m.installed_version && m.installed_version + " installed", m.update && m.latest + " out"].filter(Boolean).join(", ")],
        ["Download", m.size ? mb(m.size) + " MB" : ""],
        ["Released", m.published ? m.published.slice(0, 10) : ""], ["Needs Schwung", m.min_host ? m.min_host + " or newer" : ""],
        ["Installs first", (m.needs || []).map(nameOf).join(", ")],
        ["Comes with", m.python ? "Python 3.13 of its own: " + mb(m.python.fetch) + " MB more to download, about " + mb(m.python.card) + " MB on the card" : ""],
        ["Tags", (m.tags || []).join(", ")], ["Author", m.author]];
      const repo = REPO.test(m.repo || "") ? m.repo : "";
      const settings = m.installed && Array.isArray(m.settings) ? m.settings : [];
      rebuild(more, JSON.stringify([facts, repo, settings]), () => {
        const dl = make("dl");
        for (const [term, value] of facts) fact(dl, term, value);
        more.append(dl);
        if (repo) {
          const a = make("a", "repo", "Source and notes on GitHub");
          a.href = "https://github.com/" + repo;
          a.target = "_blank";
          a.rel = "noopener noreferrer";
          more.append(a);
        }
        if (settings.length) more.append(settingsOf(m, settings));
      });
    }
  }

  // What the module asks for (its settings-schema.json's keys and tokens): typed here, kept on the card in its
  // secrets/ folder, never shown again; Clear deletes one. Beside the module's own words, what is so on the MPC.
  const ON_MPC = {"webstream/discogs_token": "Crate Dig needs one: without it, Discogs refuses its searches."};
  let fields = 0;
  function settingsOf(m, settings) {
    const box = make("div", "mod-settings");
    box.append(make("h3", "", "Settings"), make("p", "mod-note", "Used from the next time " + (m.name || m.id) + " is loaded."));
    for (const s of settings) {
      const path = "/schwung/setting?id=" + encodeURIComponent(m.id) + "&key=" + encodeURIComponent(s.key);
      const form = make("form", "setting");
      const input = make("input");
      input.type = "password";
      input.id = "setting-" + ++fields;
      input.autocomplete = "new-password";
      input.spellcheck = false;
      input.placeholder = s.set ? "Saved: type a new one to change it" : "Not set";
      const label = make("label", "", s.label || s.key);
      label.htmlFor = input.id;
      const save = make("button", "small", "Save");
      save.type = "submit";
      form.append(label, input, save);
      if (s.set) {
        const clear = make("button", "quiet small", "Clear");
        clear.type = "button";
        clear.addEventListener("click", () => post(path, null, ""));
        form.append(clear);
      }
      form.addEventListener("submit", e => {
        e.preventDefault();
        const value = input.value.trim();
        if (!value) return input.focus();
        post(path, ok => { if (ok) input.value = ""; }, value); // refused: what was typed stays
      });
      box.append(form);
      const so = ON_MPC[m.id + "/" + s.key];
      if (so) {
        const note = make("p", "mod-note");
        note.append(make("strong", "", "On the MPC: "), document.createTextNode(so));
        box.append(note);
      }
      if (s.help || s.url) {
        const help = make("p", "mod-note", s.help ? s.help + " " : "");
        if (s.url) {
          const a = make("a", "", "Get one");
          a.href = s.url;
          a.target = "_blank";
          a.rel = "noopener noreferrer";
          help.append(a);
        }
        box.append(help);
      }
    }
    return box;
  }

  function group(title, tone, list, cls) {
    const box = make(cls === "move" ? "details" : "section", "group " + (cls || ""));
    const head = make(cls === "move" ? "summary" : "h2", "group-head");
    head.style.setProperty("--tone", tone);
    head.append(make("span", "label", title), make("span", "group-count", String(list.length)));
    box.append(head);
    if (cls === "move") box.append(make("p", "group-lead", "These run only on Ableton Move, where Schwung has screens of its own: listed here, not installed."));
    const ul = make("ul", "lanes");
    for (const m of list) { const r = row(m); fill(r, m); ul.append(r); }
    box.append(ul);
    return box;
  }

  // By name, those that cannot run here last; while searching, those whose name has the words first.
  let named = () => 0;
  const byName = (a, b) => (a.support === "not_working") - (b.support === "not_working") || named(a) - named(b)
    || (a.name || a.id).localeCompare(b.name || b.id);
  let shownKey = "";

  function showList() {
    showKinds();
    const q = view.search.trim().toLowerCase();
    const list = state.modules.filter(m => matches(m, q));
    named = m => q && q.split(/\s+/).every(w => (m.name || m.id).toLowerCase().includes(w)) ? 0 : 1;
    showSubs(list);
    const kind = kinds().find(k => k.key === view.kind);
    const keep = m => (view.kind === "installed" ? m.installed : view.kind === "updates" ? m.update : !kind || kindOf(m) === kind)
      && (!kind || !view.sub || m.subcategory === view.sub);
    const parts = [];
    for (const k of kinds()) {
      const here = list.filter(m => kindOf(m) === k && m.support !== "move_only" && keep(m)).sort(byName);
      if (here.length) parts.push([k.name, k.tone, here, ""]);
    }
    const other = list.filter(m => !kindOf(m) && m.support !== "move_only" && keep(m)).sort(byName);
    if (other.length) parts.push(["Other", "var(--sec)", other, ""]);
    const move = list.filter(m => m.support === "move_only" && (view.kind === "all" || (view.kind === "installed" && m.installed))).sort(byName);
    if (move.length) parts.push(["Move only", "var(--mid)", move, "move"]);

    // Built again only when what is listed changes (a filter, a search): otherwise each lane is filled where it is.
    const key = JSON.stringify(parts.map(p => [p[0], p[2].map(m => m.id)]));
    const groups = el("groups");
    if (key !== shownKey) {
      const wasOpen = groups.querySelector("details.move") ? groups.querySelector("details.move").open : false;
      shownKey = key;
      groups.replaceChildren(...parts.map(p => group(...p)));
      const d = groups.querySelector("details.move");
      if (d) d.open = wasOpen || !!q || view.kind === "installed";
    } else {
      for (const p of parts) for (const m of p[2]) fill(row(m), m);
    }
    const none = el("none-found");
    none.hidden = parts.length > 0;
    const card = view.kind === "installed" || view.kind === "updates";
    put(none, q ? "Nothing matches “" + view.search.trim() + "”." : card && !hasCard() ? "What is installed is on the SD card: it shows once the card is back."
      : view.kind === "updates" ? "Every installed " + side.thing + " is up to date." : view.kind === "installed" ? "No " + side.things + " installed yet." : "Nothing here yet.");
  }

  function show() {
    showCatalog();
    showCard();
    showJob();
    showLast();
    if (!el("browse").hidden) showList();
  }

  // ---- Which side

  function showSide() {
    for (const b of document.querySelectorAll("[data-source]")) b.setAttribute("aria-pressed", String(SIDES[b.dataset.source] === side));
    put(el("lead"), side.lead);
    el("catalog-line").dataset.state = "wait";
    put(el("catalog-words"), "Reading the " + side.list);
    el("search").setAttribute("aria-label", "Search " + side.things);
  }

  // The other side: nothing of this one kept on the page, and its own state asked for.
  function turnTo(name) {
    if (uploading || SIDES[name] === side) return;
    side.flash = null; // seen
    side = SIDES[name];
    browser.setItem(CHOICE, name);
    state = null;
    raw = "";
    confirming = "";
    trying = tried = wasOffline = false;
    view = shownAs();
    el("search").value = "";
    rows.clear();
    opened.clear();
    shownKey = subsKey = "";
    el("groups").replaceChildren();
    for (const id of ["catalog-error", "card-note", "offline", "job", "last", "browse", "from-file"]) el(id).hidden = true;
    showSide();
    ask();
  }

  // ---- A module's archive from the computer

  function busySending(on) { // the side stays Schwung's until the file is there
    uploading = on;
    for (const b of document.querySelectorAll("[data-source]")) b.setAttribute("aria-disabled", String(on));
  }

  async function sendFile(file) {
    if (plugins()) return;
    const say = el("file-say");
    const tell = (text, kind) => { say.textContent = text; say.className = "say " + kind; };
    if (!file || uploading) return;
    if (!/\.(tar\.gz|tgz)$/i.test(file.name)) return tell("That is not a module's archive: choose a .tar.gz or .tgz file.", "bad");
    if (!file.size) return tell("That file is empty.", "bad");
    // What the MPC would refuse it for (too big, the card away or not read yet, the queue full), asked now and said
    // before anything is sent: refused as it comes in, a large file is cut off, which a browser can only call a reset.
    busySending(true);
    clearTimeout(timer);
    tell("Checking with the MPC…", "");
    let now = null;
    try {
      const r = await fetch("/schwung/state", {cache: "no-store"});
      if (r.ok) {
        raw = await r.text();
        now = state = JSON.parse(raw);
        show();
      }
    } catch (e) { /* said below */ }
    const most = now && now.upload ? now.upload.most : 0;
    const refused = !now ? "The MPC is not answering."
      : now.lent ? "The SD card is with your computer: take it back on the MPC first."
      : !now.card ? "Put an SD card in the MPC first."
      : most && file.size > most ? "Too big for a module: it is " + mb(file.size) + " MB, and a module is " + mb(most) + " MB at the most."
      : now.upload && now.upload.refused ? sentence(now.upload.refused) : "";
    if (refused) {
      busySending(false);
      el("file-input").value = "";
      tell(refused, "bad");
      ask();
      return;
    }
    try { sending = true; } catch (e) { /* app.js not loaded: nothing else asks */ }
    el("from-file").classList.add("busy");
    el("file-action").hidden = false;
    el("file-bar").style.width = "0";
    tell("Sending " + file.name + "…", "");
    const xhr = new XMLHttpRequest();
    xhr.open("POST", "/schwung/upload?name=" + encodeURIComponent(file.name));
    xhr.setRequestHeader("X-Melodee", "1");
    xhr.upload.onprogress = e => { if (e.lengthComputable) el("file-bar").style.width = (100 * e.loaded / e.total) + "%"; };
    const done = (text, kind) => {
      busySending(false);
      try { sending = false; } catch (e) { /* as above */ }
      el("from-file").classList.remove("busy");
      el("file-action").hidden = true;
      tell(text, kind);
      el("file-input").value = "";
      raw = "";
      ask();
    };
    xhr.onload = () => {
      if (xhr.status === 202) { store.removeItem(side.keep + "dismissed"); done("Sent. Installing " + file.name + " on the MPC.", "ok"); return; }
      let why = "The MPC refused it";
      try { why = JSON.parse(xhr.responseText).error || why; } catch (e) { /* no words came */ }
      done(sentence(why), "bad");
    };
    // Cut off: refused as it came (checked before, but the card may have gone since, or the queue filled), or the MPC
    // gone; the state asked again says which.
    xhr.onerror = () => done("The upload broke off: the MPC may have refused it (its card taken out or lent, or busy) or stopped answering.", "bad");
    xhr.send(file);
  }

  function start() {
    if (!el("modules")) return;
    if (browser.getItem(CHOICE) === "schwung") side = SIDES.schwung;
    view = shownAs();
    showSide();
    for (const b of document.querySelectorAll("[data-source]")) b.addEventListener("click", () => turnTo(b.dataset.source));
    el("refresh").addEventListener("click", () => { if (el("refresh").getAttribute("aria-disabled") !== "true") post(side.path + "/refresh"); });
    // Try again: the catalog asked for at once; Trying… until a state asked after the post shows the check done (at
    // once, or 20 s on), then Still no answer if it is still offline (showCatalog()).
    el("try-again").addEventListener("click", () => {
      if (trying) return;
      trying = true;
      tried = false;
      tryFrom = Infinity;
      showTry();
      post(side.path + "/refresh", ok => {
        if (ok) tryFrom = asks; // polls begun after this one show it
        else trying = false;
        showTry();
      });
    });
    el("update-all").addEventListener("click", () => { if (el("update-all").getAttribute("aria-disabled") !== "true") post(side.path + "/update-all"); });
    el("last-close").addEventListener("click", () => {
      if (el("last").dataset.key === "flash") side.flash = null;
      else store.setItem(side.keep + "dismissed", el("last").dataset.key || "");
      el("last").hidden = true;
      el("search").focus();
    });
    el("search").addEventListener("input", e => { view.search = e.target.value; if (state) showList(); });

    // Which computer: the one the page is open on, to start with.
    const pick = os => {
      for (const b of document.querySelectorAll("[data-os]")) b.setAttribute("aria-pressed", String(b.dataset.os === os));
      for (const s of document.querySelectorAll(".os-steps")) s.hidden = s.dataset.for !== os;
    };
    for (const b of document.querySelectorAll("[data-os]")) b.addEventListener("click", () => pick(b.dataset.os));
    const ua = navigator.userAgent;
    pick(/Windows/.test(ua) ? "windows" : /Mac/.test(ua) ? "mac" : /Linux|X11|CrOS/.test(ua) ? "linux" : "mac");

    const input = el("file-input"), drop = el("file-drop"), veil = el("page-veil");
    input.addEventListener("change", () => sendFile(input.files[0]));
    drop.tabIndex = 0;
    drop.setAttribute("role", "button");
    drop.addEventListener("keydown", e => { if (e.key === "Enter" || e.key === " ") { e.preventDefault(); input.click(); } });
    let depth = 0;
    const files = e => e.dataTransfer && [...e.dataTransfer.types].includes("Files");
    addEventListener("dragenter", e => { if (!files(e) || uploading || plugins() || !hasCard()) return; depth++; veil.hidden = false; });
    addEventListener("dragleave", e => { if (!files(e)) return; if (--depth <= 0) { depth = 0; veil.hidden = true; } });
    addEventListener("dragover", e => { if (files(e)) e.preventDefault(); });
    addEventListener("drop", e => {
      if (!files(e)) return;
      e.preventDefault();
      depth = 0;
      veil.hidden = true;
      if (!uploading) sendFile(e.dataTransfer.files[0]);
    });
    addEventListener("visibilitychange", () => { document.hidden ? clearTimeout(timer) : ask(); });
    ask();
  }

  document.addEventListener("DOMContentLoaded", start);
})();
