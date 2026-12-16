// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// The Modules tab (modules.html): Schwung's catalog as the MPC's manager holds it (/schwung/state), and its jobs:
// install, update, remove, a module's archive sent from the computer. Anyone can write to the catalog, so every word
// of it goes in as text (textContent), never as markup, and the one link made from it is to a module's repository on
// GitHub. The state is asked every second while a job runs, every ten seconds otherwise.
"use strict";
(() => {
  const el = id => document.getElementById(id);
  const make = (tag, cls, text) => {
    const e = document.createElement(tag);
    if (cls) e.className = cls;
    if (text !== undefined) e.textContent = text;
    return e;
  };
  const KINDS = [
    {key: "sound_generator", name: "Synths", tone: "var(--coral)", folder: "sound_generators"},
    {key: "audio_fx", name: "Audio FX", tone: "var(--mint)", folder: "audio_fx"},
    {key: "midi_fx", name: "MIDI FX", tone: "var(--lilac)", folder: "midi_fx"},
  ];
  const kindOf = type => KINDS.find(k => k.key === type);
  const REPO = /^[A-Za-z0-9._-]+\/[A-Za-z0-9._-]+$/;
  const store = window.sessionStorage;

  let state = null, raw = "", timer = 0, asking = false, uploading = false;
  const view = {kind: store.getItem("modules.kind") || "all", sub: store.getItem("modules.sub") || "", search: ""};
  const rows = new Map(); // id: the module's lane, kept from one state to the next (focus stays where it was)
  const opened = new Set(); // ids whose details are open
  let confirming = ""; // the id whose removal is being asked about
  let flash = null; // [words, kind]: the MPC's refusal of what was just asked, shown until dismissed or asked again

  // ---- Words

  const sentence = t => (t = String(t || "").trim()) ? t[0].toUpperCase() + t.slice(1) + (/[.!?]$/.test(t) ? "" : ".") : "";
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
      case "catalog": return "Checking the catalog";
      case "release": return "Finding the latest " + name;
      case "download": return "Downloading " + name;
      case "install": return (job.do === "update_all" ? "Updating " : "Installing ") + name;
      case "remove": return "Removing " + name;
      default: return job.do === "refresh" ? "Checking the catalog" : job.do === "update_all" ? "Updating modules" : "Getting ready";
    }
  }
  const chipWords = {release: "Starting", download: "Downloading", install: "Installing", remove: "Removing"};
  function queued(job) {
    const name = job.do === "install_file" ? job.id : nameOf(job.id);
    return {install: "install " + name, remove: "remove " + name, install_file: "install " + name,
            update_all: "update all", refresh: "check the catalog"}[job.do] || job.do;
  }
  function lastWords(last) {
    const name = nameOf(last.id); // an installed file's: the module it was
    const why = sentence(last.why);
    if (last.ok) {
      const done = {install: "Installed " + name + ".", install_file: "Installed " + name + " from the file.",
                    remove: "Removed " + name + ".", update_all: "Modules updated."}[last.do];
      return done ? [done + (why ? " " + why : ""), why ? "notice" : "ok"] : null;
    }
    const not = {install: "Not installed: " + name + ".", install_file: "Not installed: " + last.id + ".",
                 remove: "Not removed: " + name + ".", update_all: "Not everything was updated."}[last.do];
    return not ? [not + (why ? " " + why : ""), "bad"] : null;
  }

  // ---- Asking the MPC

  async function ask() {
    clearTimeout(timer);
    if (asking || uploading) return;
    asking = true;
    try {
      const r = await fetch("/schwung/state", {cache: "no-store"});
      if (r.ok) {
        const text = await r.text();
        if (text !== raw) {
          raw = text;
          state = JSON.parse(text);
          show();
        }
      }
    } catch (e) { /* the header's link says the MPC is gone */ }
    asking = false;
    const first = state && !state.catalog.at && !state.catalog.error; // the first look at the catalog, under way
    const working = state && (state.job || state.queue.length || first);
    timer = setTimeout(ask, working ? 1000 : 10000);
  }

  async function post(path) {
    try {
      const r = await fetch(path, {method: "POST", headers: {"X-Melodee": "1"}, body: ""});
      if (!r.ok) {
        let why = "The MPC refused it";
        try { why = (await r.json()).error || why; } catch (e) { /* no words came */ }
        flash = [sentence(why), "bad"];
      } else {
        flash = null;
        store.removeItem("modules.dismissed");
      }
    } catch (e) {
      flash = ["The MPC stopped answering.", "bad"];
    }
    if (state) showLast();
    raw = ""; // shown again, whatever came
    return ask();
  }

  // ---- The page's parts

  function showCatalog() {
    const c = state.catalog, line = el("catalog-line"), words = el("catalog-words");
    const checking = (state.job && state.job.step === "catalog") || state.queue.some(j => j.do === "refresh");
    let s, w;
    if (checking) { s = "busy"; w = "Checking the catalog"; }
    else if (c.live) { s = "on"; w = "Catalog up to date, checked " + ago(c.age || 0); }
    else if (c.at) { s = "stale"; w = "Saved copy of the catalog, from " + ago(c.age || 0); }
    else if (c.error) { s = "off"; w = "No catalog yet"; }
    else { s = "busy"; w = "Reading the catalog"; }
    line.dataset.state = s;
    words.textContent = w;
    line.title = c.error || "";
    el("refresh").setAttribute("aria-disabled", String(checking));

    const offline = !c.live && !checking && state.network.state === "offline";
    el("offline").hidden = !offline;
    el("catalog-error").textContent = !c.live && !checking && !offline ? sentence(c.error) : "";
    el("catalog-error").hidden = !el("catalog-error").textContent;
    el("offline-why").textContent = offline && c.at ? "Until then, this is the catalog as it was " + ago(c.age || 0) + "." : "";
    el("browse").hidden = !c.at && !state.modules.length;
  }

  function showCard() {
    const n = el("card-note");
    if (state.lent) n.textContent = "The SD card is with your computer. Take it back on the MPC to install or remove modules.";
    else if (!state.card) n.textContent = "No SD card in the MPC. Modules are kept on the card: put one in to install them.";
    n.hidden = hasCard();
    n.className = "note notice";
    el("from-file").hidden = false; // a module downloaded on the computer installs without the MPC online
    el("file-drop").classList.toggle("off", !hasCard());
    el("file-drop").setAttribute("aria-disabled", String(!hasCard()));
  }

  function showJob() {
    const job = state.job, box = el("job");
    const shown = job && !(job.do === "refresh" && !state.queue.length && job.step === "catalog");
    box.hidden = !shown;
    if (shown) {
      el("job-words").textContent = jobWords(job);
      const sized = job.step === "download" && job.total > 0;
      el("job-size").textContent = sized ? mb(job.done) + " of " + mb(job.total) + " MB" : "";
      const bar = el("job-bar");
      bar.style.width = sized ? Math.min(100, 100 * job.done / job.total) + "%" : "100%";
      bar.parentElement.classList.toggle("working", !sized);
      const next = state.queue.filter(j => j.do !== "refresh");
      el("job-next").hidden = !next.length;
      el("job-next").textContent = next.length ? "Then: " + next.slice(0, 4).map(queued).join(", ") + (next.length > 4 ? " and " + (next.length - 4) + " more" : "") : "";
      store.removeItem("modules.dismissed"); // a new result is coming
    }
  }

  function showLast() {
    const box = el("last");
    let words = flash, key = "flash";
    if (!words && state.last && !state.job) { words = lastWords(state.last); key = JSON.stringify(state.last); }
    if (!words || store.getItem("modules.dismissed") === key) { box.hidden = true; return; }
    el("last-words").textContent = words[0];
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
      ...Object.fromEntries(KINDS.map(k => [k.key, list.filter(m => m.type === k.key && m.support !== "move_only").length])),
    };
  }

  function showKinds() {
    const box = el("kinds"), n = counted(state.modules);
    const pads = [{key: "all", name: "All", tone: "var(--sec)"}, ...KINDS,
                  {key: "installed", name: "Installed", tone: "var(--amber)"}, {key: "updates", name: "Updates", tone: "var(--amber)"}];
    if (!box.children.length)
      for (const p of pads) {
        const b = make("button", "pad");
        b.type = "button";
        b.dataset.kind = p.key;
        b.style.setProperty("--tone", p.tone);
        b.append(make("span", "pad-name", p.name), make("span", "pad-count"));
        b.addEventListener("click", () => {
          view.kind = p.key;
          view.sub = "";
          store.setItem("modules.kind", view.kind);
          store.setItem("modules.sub", "");
          showList();
        });
        box.append(b);
      }
    for (const b of box.children) {
      const count = n[b.dataset.kind] || 0;
      b.querySelector(".pad-count").textContent = String(count);
      b.setAttribute("aria-pressed", String(b.dataset.kind === view.kind));
      b.hidden = b.dataset.kind === "updates" && !count && view.kind !== "updates";
    }
    const up = el("update-all");
    up.hidden = !n.updates;
    up.textContent = "Update all (" + n.updates + ")";
    up.setAttribute("aria-disabled", String(!hasCard()));
  }

  let subsKey = "";
  function showSubs(list) {
    const box = el("subs"), kind = kindOf(view.kind);
    const here = kind ? list.filter(m => m.type === kind.key && m.support !== "move_only") : [];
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
      b.addEventListener("click", () => { view.sub = id; store.setItem("modules.sub", id); showList(); el("subs").querySelector('[aria-pressed="true"]').focus(); });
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
    go.addEventListener("click", () => { if (go.getAttribute("aria-disabled") !== "true") post("/schwung/install?id=" + encodeURIComponent(m.id)); });
    const rm = make("button", "quiet small rm", "Remove");
    rm.type = "button";
    rm.addEventListener("click", () => {
      if (rm.getAttribute("aria-disabled") === "true") return;
      confirming = m.id;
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
      post("/schwung/remove?id=" + encodeURIComponent(m.id));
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
    const kind = kindOf(m.type);
    li.style.setProperty("--stripe", kind ? kind.tone : "var(--dim)");
    const job = state.job && (state.job.id === m.id) && state.job.do !== "refresh" && state.job.do !== "install_file" ? state.job : null;
    const waiting = state.queue.find(j => j.id === m.id && (j.do === "install" || j.do === "remove"));
    li.classList.toggle("off", m.support !== "yes" && !m.installed);
    li.classList.toggle("working", !!job);
    li.querySelector(".name").textContent = m.name || m.id;
    li.querySelector(".ver").textContent = m.installed && m.update && m.latest ? m.installed_version + " → " + m.latest
      : m.installed ? m.installed_version : m.latest;

    let chip = "";
    if (job) chip = chipWords[job.step] || "Working";
    else if (waiting) chip = waiting.do === "remove" ? "Removing next" : "Queued";
    else if (m.update) chip = "Update";
    else if (m.installed) chip = m.in_catalog ? "Installed" : "From a file";
    else if (m.support === "move_only") chip = "Move only";
    else if (m.support === "not_working") chip = "Can't run here";
    const c = li.querySelector(".chip");
    c.textContent = chip;
    c.hidden = !chip;
    c.dataset.tone = m.update ? "update" : m.installed ? "on" : job || waiting ? "busy" : "off";

    const by = li.querySelector(".mod-by");
    by.replaceChildren();
    const sub = m.subcategory ? subLabel(m) : "";
    if (sub) by.append(make("span", "sub-name", sub));
    if (m.author) by.append(make("span", "author", m.author)); // as the catalog says it ("X by Y (port: Z)" often)
    li.querySelector(".mod-desc").textContent = m.description;

    // Files of its own the module needs (samples, sound fonts): said before it is installed, and where they go.
    const needs = li.querySelector(".needs");
    needs.replaceChildren();
    needs.hidden = !m.requires || m.support === "move_only";
    if (m.requires && kind) {
      const where = "Melodee/Schwung/modules/" + kind.folder + "/" + m.id + "/";
      needs.append(make("strong", "", "Needs files of your own: "), make("span", "", sentence(m.requires) + " "),
                   make("span", "", "They go in "), make("code", "", where));
      if (m.installed) {
        const a = make("a", "", "Open the folder in Files");
        a.href = "/files#" + where.split("/").filter(Boolean).map(encodeURIComponent).join("/");
        needs.append(document.createTextNode(" "), a);
      } else {
        needs.append(make("span", "", ", once it is installed."));
      }
    }

    const why = li.querySelector(".why");
    const needers = (m.needed_by || []).map(nameOf);
    const first = (m.needs || []).filter(id => { const d = byId(id); return !d || !d.installed; }).map(nameOf);
    why.textContent = m.support === "move_only" ? "Runs only on Ableton Move. " + sentence(m.why_not)
      : m.support === "not_working" ? sentence(m.why_not)
      : needers.length ? needers.join(", ") + (needers.length > 1 ? " need it: remove them first." : " needs it: remove " + needers[0] + " first.")
      : !m.installed && first.length ? "Installs " + first.join(", ") + " first." : "";
    why.hidden = !why.textContent;

    const go = li.querySelector(".go"), rm = li.querySelector(".rm");
    const can = hasCard() && !job && !waiting;
    go.textContent = m.update ? "Update" : "Install";
    go.hidden = !m.in_catalog || m.support !== "yes" || (m.installed && !m.update);
    go.setAttribute("aria-disabled", String(!can));
    rm.hidden = !m.installed;
    rm.setAttribute("aria-disabled", String(!can || needers.length > 0));
    rm.title = needers.length ? "Needed by " + needers.join(", ") : "";

    const ask = li.querySelector(".ask");
    ask.hidden = confirming !== m.id;
    li.querySelector(".mod-acts").hidden = confirming === m.id;
    ask.querySelector(".ask-words").textContent = "Remove " + (m.name || m.id) + " from the card?";

    const bar = li.querySelector(".row-bar");
    bar.hidden = !job;
    if (job) bar.firstChild.style.width = job.step === "download" && job.total ? 100 * job.done / job.total + "%" : "100%";

    const open = opened.has(m.id), more = li.querySelector(".mod-more");
    li.querySelector(".more").setAttribute("aria-expanded", String(open));
    more.hidden = !open;
    li.classList.toggle("open", open);
    if (open) {
      more.replaceChildren();
      const dl = make("dl");
      fact(dl, "Kind", kind ? kind.name + (sub ? ", " + sub : "") : m.type);
      fact(dl, "Version", m.installed ? m.installed_version + (m.update ? " installed, " + m.latest + " out" : " installed") : m.latest);
      fact(dl, "Released", m.published ? m.published.slice(0, 10) : "");
      fact(dl, "Needs Schwung", m.min_host ? m.min_host + " or newer" : "");
      fact(dl, "Installs first", (m.needs || []).map(nameOf).join(", "));
      fact(dl, "Tags", (m.tags || []).join(", "));
      fact(dl, "Author", m.author);
      more.append(dl);
      if (REPO.test(m.repo || "")) {
        const a = make("a", "repo", "Source and notes on GitHub");
        a.href = "https://github.com/" + m.repo;
        a.target = "_blank";
        a.rel = "noopener noreferrer";
        more.append(a);
      }
    }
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
    const kind = kindOf(view.kind);
    const keep = m => (view.kind === "installed" ? m.installed : view.kind === "updates" ? m.update : !kind || m.type === kind.key)
      && (!kind || !view.sub || m.subcategory === view.sub);
    const parts = [];
    for (const k of KINDS) {
      const here = list.filter(m => m.type === k.key && m.support !== "move_only" && keep(m)).sort(byName);
      if (here.length) parts.push([k.name, k.tone, here, ""]);
    }
    const other = list.filter(m => !kindOf(m.type) && m.support !== "move_only" && keep(m)).sort(byName);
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
    none.textContent = q ? "Nothing matches “" + view.search.trim() + "”." : view.kind === "updates" ? "Every installed module is up to date."
      : view.kind === "installed" ? "No modules installed yet." : "Nothing here yet.";
  }

  function show() {
    showCatalog();
    showCard();
    showJob();
    showLast();
    if (!el("browse").hidden) showList();
  }

  // ---- A module's archive from the computer

  function sendFile(file) {
    const say = el("file-say");
    if (!file) return;
    if (!hasCard()) { say.textContent = "Put an SD card in the MPC first."; say.className = "say bad"; return; }
    if (!/\.(tar\.gz|tgz)$/i.test(file.name)) { say.textContent = "That is not a module's archive: choose a .tar.gz or .tgz file."; say.className = "say bad"; return; }
    if (!file.size) { say.textContent = "That file is empty."; say.className = "say bad"; return; }
    uploading = true;
    try { sending = true; } catch (e) { /* app.js not loaded: nothing else asks */ }
    el("from-file").classList.add("busy");
    el("file-action").hidden = false;
    el("file-bar").style.width = "0";
    say.textContent = "Sending " + file.name + "…";
    say.className = "say";
    const xhr = new XMLHttpRequest();
    xhr.open("POST", "/schwung/upload?name=" + encodeURIComponent(file.name));
    xhr.setRequestHeader("X-Melodee", "1");
    xhr.upload.onprogress = e => { if (e.lengthComputable) el("file-bar").style.width = (100 * e.loaded / e.total) + "%"; };
    const done = (text, kind) => {
      uploading = false;
      try { sending = false; } catch (e) { /* as above */ }
      el("from-file").classList.remove("busy");
      el("file-action").hidden = true;
      say.textContent = text;
      say.className = "say " + kind;
      el("file-input").value = "";
      raw = "";
      ask();
    };
    xhr.onload = () => {
      if (xhr.status === 202) { store.removeItem("modules.dismissed"); done("Sent. Installing " + file.name + " on the MPC.", "ok"); return; }
      let why = "The MPC refused it";
      try { why = JSON.parse(xhr.responseText).error || why; } catch (e) { /* no words came */ }
      done(sentence(why), "bad");
    };
    xhr.onerror = () => done("The MPC stopped answering.", "bad");
    xhr.send(file);
  }

  function start() {
    if (!el("modules")) return;
    el("refresh").addEventListener("click", () => { if (el("refresh").getAttribute("aria-disabled") !== "true") post("/schwung/refresh"); });
    // Try again: the catalog asked for at once; the button says so until the answer is in (a refusal can be instant).
    el("try-again").addEventListener("click", async () => {
      const b = el("try-again");
      if (b.getAttribute("aria-disabled") === "true") return;
      b.setAttribute("aria-disabled", "true");
      b.textContent = "Trying…";
      const shown = new Promise(r => setTimeout(r, 900));
      await post("/schwung/refresh");
      await new Promise(r => setTimeout(r, 400)); // the try itself, on the MPC
      raw = "";
      await ask();
      await shown;
      b.textContent = "Try again";
      b.setAttribute("aria-disabled", "false");
      if (!el("offline").hidden) el("offline-why").textContent = "Tried again just now: still no answer. " + el("offline-why").textContent;
    });
    el("update-all").addEventListener("click", () => { if (el("update-all").getAttribute("aria-disabled") !== "true") post("/schwung/update-all"); });
    el("last-close").addEventListener("click", () => {
      if (el("last").dataset.key === "flash") flash = null;
      else store.setItem("modules.dismissed", el("last").dataset.key || "");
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
    addEventListener("dragenter", e => { if (!files(e) || uploading || !hasCard()) return; depth++; veil.hidden = false; });
    addEventListener("dragleave", e => { if (!files(e)) return; if (--depth <= 0) { depth = 0; veil.hidden = true; } });
    addEventListener("dragover", e => { if (files(e)) e.preventDefault(); });
    addEventListener("drop", e => {
      if (!files(e)) return;
      e.preventDefault();
      depth = 0;
      veil.hidden = true;
      if (!uploading) sendFile(e.dataTransfer.files[0]);
    });
    addEventListener("visibilitychange", () => { if (!document.hidden) ask(); });
    ask();
  }

  document.addEventListener("DOMContentLoaded", start);
})();
