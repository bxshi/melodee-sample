// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Run between tests/page_document.js and a page's script: a browser that keeps nothing (its storage turned off), which
// throws as soon as either storage is named. keepAgain() gives them back.
"use strict";
globalThis.keepAgain = (kept => () => {
  for (const area of Object.keys(kept)) Object.defineProperty(globalThis, area, {configurable: true, writable: true, value: kept[area]});
})({sessionStorage, localStorage});
for (const area of ["sessionStorage", "localStorage"])
  Object.defineProperty(globalThis, area, {configurable: true, get() { throw new Error("SecurityError: " + area); }});
