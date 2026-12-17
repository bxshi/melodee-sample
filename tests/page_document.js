// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// A stand-in for the few parts of a browser a page's script uses, for tests/page_script.cpp: a document made from the
// page's own HTML, elements (text, attributes, classes, hidden, children, simple selectors, focus as a browser keeps
// it), session and local storage, timers on a clock the test moves, and fetch and XMLHttpRequest answered by the test. Run before
// the script, then the test (tests/modules_page.js).
"use strict";

const VOID = new Set(["input", "br", "img", "meta", "link", "hr", "path", "circle"]);

class Text {
  constructor(text) { this.nodeType = 3; this.data = text; this.parentElement = null; }
  get textContent() { return this.data; }
}

class Element {
  constructor(tag) {
    this.nodeType = 1;
    this.tagName = tag.toUpperCase();
    this.childNodes = [];
    this.parentElement = null;
    this.attributes = {};
    this.dataset = {};
    this.listeners = {};
    this.hidden = false;
    this.id = "";
    this.className = "";
    this.value = "";
    const style = {};
    style.setProperty = (k, v) => { style[k] = v; };
    style.getPropertyValue = k => style[k] || "";
    this.style = style;
    const el = this;
    this.classList = {
      contains: c => el.className.split(/\s+/).includes(c),
      add: (...cs) => { for (const c of cs) if (!el.classList.contains(c)) el.className = (el.className + " " + c).trim(); },
      remove: (...cs) => { el.className = el.className.split(/\s+/).filter(x => x && !cs.includes(x)).join(" "); },
      toggle: (c, on) => { on = on === undefined ? !el.classList.contains(c) : !!on; on ? el.classList.add(c) : el.classList.remove(c); return on; },
    };
  }
  get children() { return this.childNodes.filter(n => n.nodeType === 1); }
  get firstChild() { return this.childNodes[0] || null; }
  get textContent() { return this.childNodes.map(n => n.textContent).join(""); }
  set textContent(text) {
    this.replaceChildren();
    if (text !== "" && text !== null && text !== undefined) this.append(String(text));
    document.writes++;
  }
  get isConnected() { for (let e = this; e; e = e.parentElement) if (e === document.documentElement) return true; return false; }
  setAttribute(k, v) { this.attributes[k] = String(v); if (k === "id") this.id = String(v); }
  getAttribute(k) { return k in this.attributes ? this.attributes[k] : null; }
  hasAttribute(k) { return k in this.attributes; }
  removeAttribute(k) { delete this.attributes[k]; }
  append(...nodes) {
    for (let n of nodes) {
      if (typeof n === "string") n = new Text(n);
      if (n.parentElement) n.parentElement.childNodes.splice(n.parentElement.childNodes.indexOf(n), 1);
      n.parentElement = this;
      this.childNodes.push(n);
    }
  }
  replaceChildren(...nodes) {
    for (const n of this.childNodes) n.parentElement = null;
    this.childNodes = [];
    this.append(...nodes);
  }
  remove() { if (this.parentElement) { this.parentElement.childNodes.splice(this.parentElement.childNodes.indexOf(this), 1); this.parentElement = null; } }
  contains(other) { for (let e = other; e; e = e.parentElement) if (e === this) return true; return false; }
  addEventListener(type, fn) { (this.listeners[type] = this.listeners[type] || []).push(fn); }
  dispatchEvent(event) {
    event.target = event.target || this;
    event.preventDefault = event.preventDefault || (() => { event.defaultPrevented = true; });
    for (const fn of this.listeners[event.type] || []) fn.call(this, event);
    return !event.defaultPrevented;
  }
  click() { this.dispatchEvent({type: "click"}); }
  focus() { document.focused = this; }
  blur() { if (document.focused === this) document.focused = null; }
  // Shown: in the document, neither it nor what holds it hidden (a browser moves focus off one that is not).
  get shown() { for (let e = this; e; e = e.parentElement) if (e.hidden) return false; return this.isConnected; }
  matches(selector) { return selector.split(",").some(s => matchChain(this, s.trim().split(/\s+/))); }
  querySelectorAll(selector) {
    const out = [];
    const walk = e => { for (const c of e.children) { if (c.matches(selector)) out.push(c); walk(c); } };
    walk(this);
    return out;
  }
  querySelector(selector) { return this.querySelectorAll(selector)[0] || null; }
}

// One simple selector: tag, #id, .classes, [attribute] or [attribute="value"] (data-* read from dataset too).
function matchOne(e, simple) {
  const m = /^([a-z0-9]*)(?:#([\w-]+))?((?:\.[\w-]+)*)((?:\[[^\]]+\])*)$/i.exec(simple);
  if (!m) throw new Error("selector not handled: " + simple);
  if (m[1] && e.tagName !== m[1].toUpperCase()) return false;
  if (m[2] && e.id !== m[2]) return false;
  m.splice(2, 1);
  for (const c of m[2].split(".").filter(Boolean)) if (!e.classList.contains(c)) return false;
  for (const a of m[3].match(/\[[^\]]+\]/g) || []) {
    const [, name, value] = /^\[([\w-]+)(?:="?([^"]*)"?)?\]$/.exec(a);
    const data = name.startsWith("data-") ? e.dataset[name.slice(5).replace(/-(\w)/g, (_, c) => c.toUpperCase())] : undefined;
    const has = e.getAttribute(name) !== null ? e.getAttribute(name) : data;
    if (has === undefined || has === null || (value !== undefined && has !== value)) return false;
  }
  return true;
}
function matchChain(e, parts) {
  if (!matchOne(e, parts[parts.length - 1])) return false;
  if (parts.length === 1) return true;
  for (let up = e.parentElement; up; up = up.parentElement) if (matchChain(up, parts.slice(0, -1))) return true;
  return false;
}

// The page's HTML, as far as a page of Melodee's goes: elements, attributes, text, comments left out.
function parse(html, into) {
  const open = [into];
  const at = () => open[open.length - 1];
  const re = /<!--[\s\S]*?-->|<\/([a-z0-9]+)\s*>|<([a-z0-9]+)((?:\s+[^\s=>/]+(?:="[^"]*")?)*)\s*(\/?)>|([^<]+)/gi;
  for (let m; (m = re.exec(html));) {
    if (m[1]) { open.pop(); continue; }
    if (m[5] !== undefined) { if (m[5].trim()) at().append(m[5].replace(/&amp;/g, "&").replace(/&lt;/g, "<").replace(/&gt;/g, ">")); continue; }
    if (!m[2]) continue;
    const e = document.createElement(m[2].toLowerCase());
    for (const [, k, v] of m[3].matchAll(/([^\s=>/]+)(?:="([^"]*)")?/g)) {
      const value = v === undefined ? "" : v;
      if (k === "hidden") e.hidden = true;
      else if (k === "class") e.className = value;
      else if (k === "id") e.id = value;
      else if (k.startsWith("data-")) e.dataset[k.slice(5).replace(/-(\w)/g, (_, c) => c.toUpperCase())] = value;
      else if (k === "href" || k === "type" || k === "placeholder") { e[k] = value; e.setAttribute(k, value); }
      else e.setAttribute(k, value);
    }
    at().append(e);
    if (!m[4] && !VOID.has(m[2].toLowerCase())) open.push(e);
  }
}

// ---- The document and the window

const document = {
  documentElement: null, body: null, hidden: false, focused: null, writes: 0, listeners: {},
  createElement: tag => new Element(tag),
  createTextNode: text => new Text(text),
  getElementById(id) { const walk = e => { for (const c of e.children) { if (c.id === id) return c; const f = walk(c); if (f) return f; } return null; }; return walk(this.documentElement); },
  querySelectorAll(s) { return this.documentElement.querySelectorAll(s); },
  querySelector(s) { return this.documentElement.querySelector(s); },
  get activeElement() { return this.focused && this.focused.shown ? this.focused : this.body; },
  addEventListener(type, fn) { (this.listeners[type] = this.listeners[type] || []).push(fn); },
  dispatchEvent(event) { for (const fn of this.listeners[event.type] || []) fn(event); },
};
document.documentElement = new Element("html");
document.body = new Element("body");
document.documentElement.append(document.body);
globalThis.document = document;
globalThis.Element = Element;
globalThis.page = html => { document.body.replaceChildren(); parse(html, document.body); };

const windowListeners = {};
globalThis.window = globalThis;
const storage = () => {
  const stored = new Map();
  return {
    getItem: k => stored.has(k) ? stored.get(k) : null,
    setItem: (k, v) => stored.set(k, String(v)),
    removeItem: k => stored.delete(k),
    clear: () => stored.clear(),
  };
};
globalThis.sessionStorage = storage();
globalThis.localStorage = storage();
globalThis.navigator = {userAgent: "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7)"};
globalThis.addEventListener = (type, fn) => { (windowListeners[type] = windowListeners[type] || []).push(fn); };
globalThis.dispatchWindow = event => { for (const fn of windowListeners[event.type] || []) fn(event); };

// ---- Time: timers run only as the test moves the clock

let clock = 0, timerId = 0;
const timers = new Map();
globalThis.setTimeout = (fn, ms) => { timers.set(++timerId, {at: clock + (ms || 0), fn}); return timerId; };
globalThis.clearTimeout = id => { timers.delete(id); };
globalThis.now = () => clock;
// What the promises started can do, done (each await a turn of the queue page_script runs).
globalThis.settle = async () => { for (let i = 0; i < 200; ++i) await null; };
// The clock moved on by `ms`, each timer due run in turn, what it started settled.
globalThis.advance = async ms => {
  const until = clock + ms;
  for (;;) {
    let next = null;
    for (const [id, t] of timers) if (t.at <= until && (!next || t.at < next[1].at)) next = [id, t];
    if (!next) break;
    timers.delete(next[0]);
    clock = next[1].at;
    next[1].fn();
    await settle();
  }
  clock = until;
  await settle();
};

// ---- The network: each request kept, answered at once by `answer` (when it returns one) or later by the test

globalThis.requests = [];
globalThis.answer = () => null;
const response = (status, body) => ({ok: status >= 200 && status < 300, status, text: async () => body, json: async () => JSON.parse(body)});
globalThis.fetch = (url, init) => new Promise((resolve, reject) => {
  const r = {url: String(url), method: (init && init.method) || "GET", headers: (init && init.headers) || {}, done: false};
  r.reply = (status, body) => { r.done = true; resolve(response(status, typeof body === "string" ? body : JSON.stringify(body))); };
  r.fail = () => { r.done = true; reject(new TypeError("Failed to fetch")); };
  requests.push(r);
  const now = answer(r);
  if (now) r.reply(now[0], now[1]);
});
globalThis.XMLHttpRequest = class {
  constructor() { this.upload = {}; this.headers = {}; this.status = 0; this.responseText = ""; }
  open(method, url) { this.method = method; this.url = url; }
  setRequestHeader(k, v) { this.headers[k] = v; }
  send(body) {
    const r = {url: this.url, method: this.method, headers: this.headers, body, xhr: this, done: false};
    r.reply = (status, text) => { r.done = true; this.status = status; this.responseText = typeof text === "string" ? text : JSON.stringify(text); this.onload && this.onload(); };
    r.fail = () => { r.done = true; this.onerror && this.onerror(); };
    requests.push(r);
    const now = answer(r);
    if (now) r.reply(now[0], now[1]);
  }
};
