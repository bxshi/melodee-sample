// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// Host unit tests for src/melodee/controllers/controller_host.{h,cpp} (QuickJS 2025-04-26),
// ClaimedPortLedger, UiState trivial-copyability, and PluginPanel 6-knob window lookup.
#include "melodee/controllers/controller_host.h"
#include "melodee/plugin/plugin_panel.h"
#include "melodee/shell/midi_claim_ledger.h"
#include "melodee/shell/ui_state.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <tuple>
#include <type_traits>
#include <vector>

static_assert(std::is_trivially_copyable_v<melodee::UiState>,
              "UiState must remain trivially copyable with controller_knob fields");

using namespace melodee::controllers;

namespace {

int g_checks = 0;
int g_failures = 0;

void check(bool cond, const std::string& msg) {
    ++g_checks;
    if (!cond) {
        ++g_failures;
        std::cerr << "FAIL: " << msg << "\n";
    }
}

void write_text(const std::filesystem::path& path, const std::string& content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << content;
}

MidiPacket make_packet(std::initializer_list<uint8_t> bytes) {
    MidiPacket p;
    for (uint8_t b : bytes) {
        if (p.size < p.bytes.size()) p.bytes[p.size++] = b;
    }
    return p;
}

std::vector<OutboundMidi> drain_outbound(ControllerHost& host) {
    std::vector<OutboundMidi> out;
    OutboundMidi m;
    while (host.pop_outbound(m)) out.push_back(std::move(m));
    return out;
}

std::vector<Action> drain_actions(ControllerHost& host) {
    std::vector<Action> out;
    Action a;
    while (host.pop_action(a)) out.push_back(std::move(a));
    return out;
}

std::vector<std::string> drain_notices(ControllerHost& host) {
    std::vector<std::string> out;
    std::string s;
    while (host.pop_notice(s)) out.push_back(std::move(s));
    return out;
}

// ---------------------------------------------------------------------------
// Suite 1: Core ControllerHost unit tests
// ---------------------------------------------------------------------------
void test_core_host(const std::filesystem::path& tmp_dir) {
    const auto root = tmp_dir / "controllers_core";

    write_text(root / "mock-ctrl" / "controller.json", R"({
      "api_version": 1,
      "id": "mock-ctrl",
      "name": "Mock Controller",
      "ports": {
        "midi":   { "match": ["MockDev", "MIDI"],   "fallback_index": 0 },
        "daw":    { "match": ["MockDev", "DAW"],    "fallback_index": 1 },
        "plugin": { "match": ["MockDev", "Plugin"], "fallback_index": 2 }
      },
      "consume_ports": ["daw", "plugin"],
      "config": { "greeting": "hi-melodee", "tickMs": 500 }
    })");

    write_text(root / "mock-ctrl" / "driver.js", R"(
      "use strict";
      let timerId = 0;
      let ticks = 0;
      host.onConnect(function(info) {
        host.log("connected:" + host.config.greeting + ":daw=" + info.ports.daw + ":midi=" + info.ports.midi);
        host.sendMidi("daw", [0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7]);
        timerId = host.setInterval(host.config.tickMs, function() {
          ticks++;
          host.sendMidi("plugin", new Uint8Array([0xB0, 0x7F, ticks & 0x7F]));
          if (ticks === 2) host.clearInterval(timerId);
        });
      });
      host.onMidi("daw", function(bytes, role) {
        if (bytes instanceof Uint8Array && bytes.length === 3 && bytes[0] === 0xB0 && bytes[1] === 24) {
          const delta = bytes[2] < 64 ? bytes[2] : bytes[2] - 128;
          host.action("knob_turn", { index: 0, delta: delta, fine: false, layer: "page" });
        } else if (bytes.length === 3 && bytes[0] === 0xB0 && bytes[1] === 14) {
          host.action("wheel", { delta: 1, shift: true });
        } else if (bytes.length === 3 && bytes[0] === 0xB0 && bytes[1] === 76) {
          host.action("press", { control: "play", down: bytes[2] >= 64 });
        } else if (bytes.length === 3 && bytes[0] === 0xB0 && bytes[1] === 17) {
          host.action("shift", { held: bytes[2] >= 64 });
        } else if (bytes.length === 3 && bytes[0] === 0xB0 && bytes[1] === 99) {
          host.notice("MOCK NOTICE");
          const huge = new Uint8Array(260);
          const ok = host.sendMidi("daw", huge);
          host.log("huge_ok=" + ok + " role=" + role + " now=" + host.nowMs());
        } else if (bytes.length === 3 && bytes[0] === 0xB0 && bytes[1] === 100) {
          throw new Error("intentional-test-error");
        }
      });
      host.onMidi("plugin", function(bytes) {
        if (bytes.length === 3 && bytes[0] === 0xB0 && bytes[1] === 25) {
          host.action("knob_set", { index: 1, value: bytes[2], fine: true, layer: "mixer" });
        }
      });
      host.onMidi("*", function(bytes, role) {
        if (role === "midi" && bytes[0] === 0x90) {
          host.log("observed_midi_note=" + bytes[1]);
        }
      });
      host.onState(function(st) {
        host.log("state:" + st.trackIndex + ":" + st.pageName + ":" + st.bpm + ":" + st.knobs[0].label);
      });
      host.onDisconnect(function() {
        if (timerId) host.clearInterval(timerId);
        host.sendMidi("daw", [0xB0, 0x7B, 0x00]);
        host.log("disconnected");
      });
    )");

    // Invalid api_version plugin (must be ignored)
    write_text(root / "bad-version" / "controller.json", R"({
      "api_version": 2, "id": "bad-version", "ports": { "daw": { "match": ["MockDev"] } }
    })");
    write_text(root / "bad-version" / "driver.js", "host.log('should-not-run');");

    // Path traversal plugin (must be ignored)
    write_text(root / "bad-entry" / "controller.json", R"({
      "api_version": 1, "id": "bad-entry", "entry": "../escape.js", "ports": { "daw": { "match": ["MockDev"] } }
    })");

    ControllerHost host;
    std::vector<std::string> logs;
    int wakes = 0;
    host.set_log_sink([&](const std::string& id, const std::string& msg) {
        logs.push_back(id + ":" + msg);
    });
    host.set_wake_callback([&]() { ++wakes; });
    host.set_controllers_dir(root.string());

    check(host.manifests().size() == 1, "discover loads only valid api_version=1 manifest");
    check(!host.manifests().empty() && host.manifests()[0].id == "mock-ctrl", "manifest id is mock-ctrl");

    // Test fallback_index matching + surface port exclusion
    std::vector<PortInfo> ports = {
        {"hw:0,0,0", "Surface", "Control Surface", "SerialMIDI", true, true, true},
        {"hw:1,0,0", "MockDev", "MockDev Port A", "USB", true, true, false}, // fallback 0 -> midi
        {"hw:1,0,1", "MockDev", "MockDev Port B", "USB", true, true, false}, // fallback 1 -> daw
        {"hw:1,0,2", "MockDev", "MockDev Port C", "USB", true, true, false}, // fallback 2 -> plugin
    };
    host.update_ports(ports, 1000);
    check(host.active_count() == 1, "mock-ctrl attaches via fallback_index");
    check(!host.claims_input("hw:0,0,0"), "surface port never claimed");
    check(!host.claims_input("hw:1,0,0"), "midi port NOT in consume_ports");
    check(host.claims_input("hw:1,0,1"), "daw port claimed in consume_ports");
    check(host.claims_input("hw:1,0,2"), "plugin port claimed in consume_ports");

    auto out = drain_outbound(host);
    check(out.size() == 1 && std::string_view(out[0].address) == "hw:1,0,1" && out[0].packet.size == 6 && out[0].packet.bytes[0] == 0xF0,
          "onConnect emitted Inquiry SysEx on daw port");
    check(wakes >= 1, "wake callback invoked on outbound sendMidi");

    // Verify non-consumed port passes through AND wildcard listener observes it
    check(!host.on_midi("hw:1,0,0", make_packet({0x90, 60, 100})), "midi port returns false (passes to MidiIo)");
    // Verify consumed ports return true (dropped from MidiIo)
    check(host.on_midi("hw:1,0,1", make_packet({0xB0, 24, 127})), "daw CC 24 claimed");
    check(host.on_midi("hw:1,0,2", make_packet({0xB0, 25, 64})), "plugin CC 25 claimed");
    check(host.on_midi("hw:1,0,1", make_packet({0xB0, 14, 1})), "daw wheel CC claimed");
    check(host.on_midi("hw:1,0,1", make_packet({0xB0, 76, 127})), "daw play CC claimed");
    check(host.on_midi("hw:1,0,1", make_packet({0xB0, 17, 127})), "daw shift CC claimed");
    check(host.on_midi("hw:1,0,1", make_packet({0xB0, 99, 1})), "daw notice trigger claimed");
    check(host.on_midi("hw:1,0,1", make_packet({0xB0, 100, 1})), "daw exception test claimed");

    HostState st;
    st.track_index = 2;
    st.track_name = "Bass";
    st.track_color = 0x46D9B0;
    st.page_name = "STAGE";
    st.stage_name = "Filter";
    st.bpm = 124.5;
    st.knobs[0] = {0, "CUTOFF", "CUT", "64%", 0.64f, false, true};

    host.tick(1200, &st);

    auto acts = drain_actions(host);
    check(acts.size() == 5, "5 actions decoded (knob_turn, knob_set, wheel, press, shift)");
    if (acts.size() == 5) {
        check(acts[0].kind == Action::Kind::KnobTurn && acts[0].index == 0 && acts[0].delta == -1 && std::string_view(acts[0].layer) == "page",
              "knob_turn relative -1 decoded");
        check(acts[1].kind == Action::Kind::KnobSet && acts[1].index == 1 && acts[1].value == 64 && acts[1].fine && std::string_view(acts[1].layer) == "mixer",
              "knob_set mixer decoded");
        check(acts[2].kind == Action::Kind::Wheel && acts[2].delta == 1 && acts[2].shift,
              "wheel shift+1 decoded");
        check(acts[3].kind == Action::Kind::Press && std::string_view(acts[3].control) == "play" && acts[3].down,
              "press play down decoded");
        check(acts[4].kind == Action::Kind::Shift && acts[4].down,
              "shift held decoded");
    }

    auto notices = drain_notices(host);
    check(notices.size() == 1 && notices[0] == "MOCK NOTICE", "host.notice queued");

    auto has_log = [&](const std::string& sub) {
        return std::any_of(logs.begin(), logs.end(), [&](const std::string& l) { return l.find(sub) != std::string::npos; });
    };
    check(has_log("connected:hi-melodee:daw=true:midi=true"), "onConnect saw config & port map");
    check(has_log("observed_midi_note=60"), "wildcard listener observed non-consumed midi port");
    check(has_log("huge_ok=false role=daw now=1200"), ">256B sendMidi rejected & nowMs() deterministic");
    check(has_log("intentional-test-error"), "JS exception caught and logged cleanly");
    check(has_log("state:2:STAGE:124.5:CUTOFF"), "onState delivered initial state");

    // Unchanged state must NOT re-fire onState
    const size_t logs_before = logs.size();
    st.touched_age_ms = 200;
    host.tick(1400, &st);
    check(logs.size() == logs_before, "unchanged state did not spam onState");

    // Timers: setInterval(500) created at 1000ms -> fires at 1500ms, 2000ms, then cleared
    host.tick(1500, &st);
    auto t1 = drain_outbound(host);
    check(t1.size() == 1 && std::string_view(t1[0].address) == "hw:1,0,2" && t1[0].packet.bytes[2] == 1, "timer fired #1 at 1500ms");

    host.tick(2000, &st);
    auto t2 = drain_outbound(host);
    check(t2.size() == 1 && t2[0].packet.bytes[2] == 2, "timer fired #2 at 2000ms and cleared itself");

    host.tick(2600, &st);
    auto t3 = drain_outbound(host);
    check(t3.empty(), "clearInterval stopped future timer firings");

    // Disconnect on port removal
    host.update_ports({}, 3000);
    check(host.active_count() == 0, "unplug detached mock-ctrl");
    check(!host.claims_input("hw:1,0,1"), "unplug released consumed ports");
    auto disc = drain_outbound(host);
    check(disc.size() == 1 && disc[0].packet.bytes[1] == 0x7B, "onDisconnect sent cleanup MIDI");
    check(has_log("disconnected"), "onDisconnect logged cleanly");
}

// ---------------------------------------------------------------------------
// Suite 2: Generic multi-port control surface end-to-end fixture
// ---------------------------------------------------------------------------
void test_generic_control_surface(const std::filesystem::path& tmp_dir) {
    const auto root = tmp_dir / "controllers_generic";

    write_text(root / "generic-control-surface" / "controller.json", R"({
      "api_version": 1,
      "id": "generic-control-surface",
      "name": "Generic Control Surface",
      "entry": "driver.js",
      "ports": {
        "midi":    { "match": ["Generic Surface", "MIDI Port"],    "fallback_index": 0 },
        "daw":     { "match": ["Generic Surface", "DAW Port"],     "fallback_index": 1 },
        "control": { "match": ["Generic Surface", "Control Port"], "fallback_index": 2 }
      },
      "consume_ports": ["daw", "control"],
      "config": {
        "heartbeatMs": 1000,
        "knobBaseCc": 24,
        "wheelCc": 14,
        "clickCc": 13,
        "shiftCc": 17,
        "layerCc": 12,
        "playCc": 76,
        "recordCc": 77,
        "sampleRecCc": 78,
        "tapCc": 82
      }
    })");

    write_text(root / "generic-control-surface" / "driver.js", R"(
      "use strict";
      const cfg = host.config;
      let shiftHeld = false;
      let layer = "page";
      let hbTimer = 0;

      function pulse(control) {
        host.action("press", { control: control, down: true });
        host.action("press", { control: control, down: false });
      }

      host.onConnect(function(info) {
        // Universal Device Inquiry + display claim SysEx (<= 256 bytes)
        host.sendMidi("control", [0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7]);
        if (info.ports.control) {
          host.sendMidi("control", [0xF0, 0x7D, 0x01, 0x01, 0xF7]);
        }
        hbTimer = host.setInterval(cfg.heartbeatMs, function() {
          host.sendMidi("control", [0xF0, 0x7D, 0x02, 0x01, 0xF7]);
        });
      });

      host.onMidi("daw", function(bytes) {
        if (bytes.length < 3 || (bytes[0] & 0xF0) !== 0xB0) return;
        const cc = bytes[1], val = bytes[2];
        const down = val >= 64;
        if (cc >= cfg.knobBaseCc && cc < cfg.knobBaseCc + 8) {
          const delta = val < 64 ? val : val - 128;
          if (delta !== 0) host.action("knob_turn", { index: cc - cfg.knobBaseCc, delta: delta, fine: false, layer: layer });
        } else if (cc === cfg.wheelCc) {
          const delta = val < 64 ? val : val - 128;
          if (delta !== 0) host.action("wheel", { delta: delta, shift: shiftHeld });
        } else if (cc === cfg.clickCc) {
          host.action("press", { control: shiftHeld ? "back" : "wheel_push", down: down });
        } else if (cc === cfg.shiftCc) {
          shiftHeld = down;
          host.action("shift", { held: shiftHeld });
        } else if (cc === cfg.layerCc && down) {
          layer = layer === "page" ? "mixer" : "page";
          host.notice(layer === "mixer" ? "KNOBS: MIXER" : "KNOBS: PAGE");
        } else if (cc === cfg.playCc && down) {
          pulse(shiftHeld ? "play_continue" : "play");
        } else if (cc === cfg.recordCc && down) {
          pulse(shiftHeld ? "quantize" : "record");
        } else if (cc === cfg.sampleRecCc && down) {
          pulse(shiftHeld ? "rec_quantize" : "sample_record");
        } else if (cc === cfg.tapCc) {
          if (shiftHeld) {
            if (down) pulse("metronome");
          } else {
            host.action("press", { control: "tap_tempo", down: down });
          }
        }
      });

      host.onMidi("control", function(bytes) {
        if (bytes.length === 3 && (bytes[0] & 0xF0) === 0xB0 &&
            bytes[1] >= cfg.knobBaseCc && bytes[1] < cfg.knobBaseCc + 8) {
          host.action("knob_set", { index: bytes[1] - cfg.knobBaseCc, value: bytes[2], fine: false, layer: layer });
        }
      });

      host.onState(function(st) {
        // Emit bounded SysEx display update + pad LED feedback
        const payload = new Uint8Array(208);
        payload[0] = 0xF0;
        payload[1] = 0x7D;
        payload[2] = 0x10;
        payload[3] = st.trackIndex & 0x7F;
        payload[207] = 0xF7;
        host.sendMidi("control", payload);
        if (st.pads.length > 0 && st.pads[0].populated) {
          host.sendMidi("midi", [0x90, 36, st.pads[0].active ? 127 : 40]);
        }
      });

      host.onDisconnect(function() {
        if (hbTimer) host.clearInterval(hbTimer);
        host.sendMidi("control", [0xF0, 0x7D, 0x01, 0x00, 0xF7]);
      });
    )");

    ControllerHost host;
    std::vector<std::string> errors;
    host.set_log_sink([&](const std::string& id, const std::string& msg) {
        if (msg.find("exception") != std::string::npos || msg.find("invalid") != std::string::npos) {
            errors.push_back(id + ":" + msg);
        }
    });
    host.set_controllers_dir(root.string());

    std::vector<PortInfo> ports = {
        {"hw:0,0,0", "Internal", "Control Surface", "SerialMIDI", true, true, true},
        {"hw:2,0,0", "Generic Surface", "Generic Surface / Generic Surface MIDI Port", "USB-Audio", true, true, false},
        {"hw:2,0,1", "Generic Surface", "Generic Surface / Generic Surface DAW Port", "USB-Audio", true, true, false},
        {"hw:2,0,2", "Generic Surface", "Generic Surface / Generic Surface Control Port", "USB-Audio", true, true, false},
    };
    host.update_ports(ports, 1000);
    check(host.active_count() == 1, "generic-control-surface attached");
    check(!host.claims_input("hw:2,0,0"), "MIDI port passes straight to MidiIo");
    check(host.claims_input("hw:2,0,1"), "DAW port claimed");
    check(host.claims_input("hw:2,0,2"), "Control port claimed");

    auto init_out = drain_outbound(host);
    check(init_out.size() == 2, "onConnect sent Inquiry and claim SysEx");
    for (const auto& m : init_out) check(m.packet.size > 0 && m.packet.size <= 256, "connect packet <= 256 bytes");

    HostState st;
    st.track_index = 1;
    st.track_name = "Synth";
    st.track_color = 0x46D9B0;
    st.page_name = "STAGE";
    st.stage_name = "Filter";
    st.bpm = 128.0;
    st.playing = true;
    st.knobs[0] = {0, "CUTOFF", "CUT", "72%", 0.72f, false, true};
    st.pads[0] = {0, true, true, false, 0x46D9B0};
    host.tick(1100, &st);

    auto state_out = drain_outbound(host);
    check(state_out.size() == 2 && state_out[0].packet.size == 208 && std::string_view(state_out[1].address) == "hw:2,0,0",
          "onState emitted 208-byte SysEx display update and pad LED feedback");

    // Relative encoder, wheel, momentary click, layer toggle, and pulse transport + Shift combos
    host.on_midi("hw:2,0,1", make_packet({0xB0, 25, 3}));   // K2 relative +3
    host.on_midi("hw:2,0,1", make_packet({0xB0, 14, 127})); // Wheel -1
    host.on_midi("hw:2,0,1", make_packet({0xB0, 13, 127})); // Click down
    host.on_midi("hw:2,0,1", make_packet({0xB0, 13, 0}));   // Click up
    host.on_midi("hw:2,0,1", make_packet({0xB0, 12, 127})); // Toggle layer -> notice
    host.on_midi("hw:2,0,1", make_packet({0xB0, 77, 127})); // Record pulse
    host.on_midi("hw:2,0,1", make_packet({0xB0, 78, 127})); // Sample record pulse
    host.on_midi("hw:2,0,1", make_packet({0xB0, 17, 127})); // SHIFT held
    host.on_midi("hw:2,0,1", make_packet({0xB0, 77, 127})); // SHIFT + Record -> quantize
    host.on_midi("hw:2,0,1", make_packet({0xB0, 78, 127})); // SHIFT + Sample rec -> rec_quantize
    host.on_midi("hw:2,0,1", make_packet({0xB0, 82, 127})); // SHIFT + Tap -> metronome
    host.on_midi("hw:2,0,1", make_packet({0xB0, 76, 127})); // SHIFT + Play -> play_continue
    host.on_midi("hw:2,0,1", make_packet({0xB0, 17, 0}));   // SHIFT released
    host.on_midi("hw:2,0,2", make_packet({0xB0, 24, 90}));  // Absolute K1 on control port
    host.tick(1200, &st);

    auto acts = drain_actions(host);
    auto has_press = [&](const std::string& ctl, bool down) {
        return std::any_of(acts.begin(), acts.end(), [&](const Action& a) {
            return a.kind == Action::Kind::Press && std::string_view(a.control) == ctl && a.down == down;
        });
    };
    check(std::any_of(acts.begin(), acts.end(), [](const Action& a) {
        return a.kind == Action::Kind::KnobTurn && a.index == 1 && a.delta == 3 && std::string_view(a.layer) == "page";
    }), "relative encoder emitted knob_turn");
    check(std::any_of(acts.begin(), acts.end(), [](const Action& a) {
        return a.kind == Action::Kind::KnobSet && a.index == 0 && a.value == 90 && std::string_view(a.layer) == "mixer";
    }), "absolute encoder emitted knob_set on active mixer layer");
    check(std::any_of(acts.begin(), acts.end(), [](const Action& a) {
        return a.kind == Action::Kind::Wheel && a.delta == -1;
    }), "wheel emitted delta -1");
    check(has_press("wheel_push", true) && has_press("wheel_push", false), "momentary wheel_push down/up");
    check(has_press("record", true) && has_press("record", false), "pulse record down+up");
    check(has_press("sample_record", true) && has_press("sample_record", false), "pulse sample_record down+up");
    check(has_press("quantize", true) && has_press("rec_quantize", true), "shifted quantize & rec_quantize");
    check(has_press("metronome", true) && has_press("play_continue", true), "shifted metronome & play_continue");

    auto notices = drain_notices(host);
    check(notices.size() == 1 && notices[0] == "KNOBS: MIXER", "layer toggle emitted notice");

    // Heartbeat timer at 2000ms
    host.tick(2000, &st);
    auto hb = drain_outbound(host);
    check(hb.size() == 1 && hb[0].packet.size == 5 && hb[0].packet.bytes[2] == 0x02, "heartbeat timer fired");

    // Clean disconnect
    host.update_ports({}, 2100);
    auto bye = drain_outbound(host);
    check(bye.size() == 1 && bye[0].packet.size == 5 && bye[0].packet.bytes[3] == 0x00, "disconnect released display");
    check(errors.empty(), "zero JS exceptions in generic control surface test");
}

void test_safety_guards(const std::filesystem::path& tmp_root) {
    // 1. Eval-time infinite loop aborted by JS_SetInterruptHandler
    {
        const auto dir = tmp_root / "safety_eval_hang";
        const auto drv = dir / "hang-eval";
        write_text(drv / "controller.json", R"({
            "api_version": 1,
            "id": "hang-eval",
            "name": "Hang Eval",
            "entry": "driver.js",
            "ports": { "ctrl": { "match": ["HangEval"] } }
        })");
        write_text(drv / "driver.js", "while (true) {}");

        ControllerHost host;
        std::vector<std::string> logs;
        host.set_log_sink([&](const std::string&, const std::string& msg) { logs.push_back(msg); });
        host.set_controllers_dir(dir.string());
        std::vector<PortInfo> ports = {{"hw:9,0,0", "HangEval", "HangEval MIDI", "usb", true, true, false}};
        host.update_ports(ports, 100);
        check(host.active_count() == 0, "eval infinite loop fails to attach");
        check(logs.size() == 1 && logs[0].find("timed out") != std::string::npos, "eval timeout logged once");

        // Re-running update_ports with identical ports must NOT retry the failed driver
        host.update_ports(ports, 600);
        check(host.active_count() == 0, "blacklisted eval-failed driver not retried");
        check(logs.size() == 1, "blacklisted driver produced no retry log spam");
    }

    // 2. Callback-time infinite loop faults driver, releases held controls, emits notice,
    //    keeps consume_ports claimed, and skips subsequent calls + onDisconnect
    {
        const auto dir = tmp_root / "safety_cb_hang";
        const auto drv = dir / "hang-cb";
        write_text(drv / "controller.json", R"({
            "api_version": 1,
            "id": "hang-cb",
            "name": "Hang Callback",
            "entry": "driver.js",
            "ports": { "ctrl": { "match": ["HangCb"] } },
            "consume_ports": ["ctrl"]
        })");
        write_text(drv / "driver.js", R"(
            host.onMidi("ctrl", function(bytes) {
                if (bytes[0] === 0xB0 && bytes[1] === 0x01) {
                    host.action("shift", { held: true });
                    host.action("press", { control: "minus", down: true });
                    return;
                }
                if (bytes[0] === 0xB0 && bytes[1] === 0x02) { while (true) {} }
                host.notice("AFTER_HANG");
            });
            host.onDisconnect(function() {
                host.notice("DISCONNECT_SHOULD_SKIP");
                while (true) {}
            });
        )");

        ControllerHost host;
        std::vector<std::string> logs;
        host.set_log_sink([&](const std::string&, const std::string& msg) { logs.push_back(msg); });
        host.set_controllers_dir(dir.string());
        std::vector<PortInfo> ports = {{"hw:9,1,0", "HangCb", "HangCb MIDI", "usb", true, true, false}};
        host.update_ports(ports, 100);
        check(host.active_count() == 1, "callback-hang driver attached");

        // Hold shift and minus before triggering timeout
        host.on_midi("hw:9,1,0", make_packet({0xB0, 0x01, 0x7F}));
        host.tick(105);
        auto held_actions = drain_actions(host);
        check(held_actions.size() == 2 && held_actions[0].kind == Action::Kind::Shift && held_actions[0].down &&
                  held_actions[1].kind == Action::Kind::Press && std::string_view(held_actions[1].control) == "minus" && held_actions[1].down,
              "driver held shift and minus prior to fault");

        // Trigger timeout in onMidi
        host.on_midi("hw:9,1,0", make_packet({0xB0, 0x02, 0x01}));
        host.tick(110);
        check(logs.size() == 1 && logs[0].find("timed out") != std::string::npos, "callback timeout logged once");
        check(host.active_count() == 0, "active_count excludes faulted instance");
        check(host.claims_input("hw:9,1,0"), "faulted driver keeps consume_ports claimed");

        auto fault_notices = drain_notices(host);
        check(fault_notices.size() == 1 && fault_notices[0] == "hang-cb: disabled after script timeout",
              "timeout emits disabled notice");

        auto released = drain_actions(host);
        bool shift_up = false, minus_up = false;
        for (const auto& a : released) {
            if (a.kind == Action::Kind::Shift && !a.down) shift_up = true;
            if (a.kind == Action::Kind::Press && std::string_view(a.control) == "minus" && !a.down) minus_up = true;
        }
        check(shift_up && minus_up, "timeout natively releases held shift and minus");

        // Subsequent MIDI must be skipped cleanly
        host.on_midi("hw:9,1,0", make_packet({0x90, 0x3C, 0x7F}));
        host.tick(120);
        check(drain_notices(host).empty(), "faulted driver skips subsequent onMidi");

        // Shutdown / disconnect must skip onDisconnect (which would otherwise hang)
        host.update_ports({}, 130);
        check(drain_notices(host).empty(), "faulted driver skips onDisconnect on teardown");
        check(drain_actions(host).empty(), "already-released controls are not double-released on teardown");
        check(logs.size() == 1, "faulted driver did not spam extra logs on teardown");
    }

    // 2b. Normal disconnect natively releases any held shift/press controls
    {
        const auto dir = tmp_root / "safety_disconnect_release";
        const auto drv = dir / "disc-rel";
        write_text(drv / "controller.json", R"({
            "api_version": 1,
            "id": "disc-rel",
            "name": "Disconnect Release",
            "entry": "driver.js",
            "ports": { "ctrl": { "match": ["DiscRel"] } }
        })");
        write_text(drv / "driver.js", R"(
            host.onConnect(function() {
                host.action("shift", { held: true });
                host.action("press", { control: "plus", down: true });
            });
        )");

        ControllerHost host;
        host.set_controllers_dir(dir.string());
        std::vector<PortInfo> ports = {{"hw:9,3,0", "DiscRel", "DiscRel MIDI", "usb", true, true, false}};
        host.update_ports(ports, 100);
        (void)drain_actions(host);

        host.update_ports({}, 200);
        auto released = drain_actions(host);
        bool shift_up = false, plus_up = false;
        for (const auto& a : released) {
            if (a.kind == Action::Kind::Shift && !a.down) shift_up = true;
            if (a.kind == Action::Kind::Press && std::string_view(a.control) == "plus" && !a.down) plus_up = true;
        }
        check(shift_up && plus_up, "disconnect natively releases held shift and plus");
    }

    // 4. Action ring coalescing, release-edge protection, role-filtered watching, and mixerLevels
    {
        const auto dir = tmp_root / "safety_ring_and_mixer";
        const auto drv = dir / "ring-drv";
        write_text(drv / "controller.json", R"({
            "api_version": 1,
            "id": "ring-drv",
            "name": "Ring & Mixer",
            "entry": "driver.js",
            "ports": {
                "midi": { "match": ["RingDev", "MIDI"] },
                "ctrl": { "match": ["RingDev", "CTRL"] }
            },
            "consume_ports": ["ctrl"]
        })");
        write_text(drv / "driver.js", R"(
            host.onMidi("ctrl", function(bytes) {
                if (bytes[0] === 0xB0 && bytes[1] === 0x01) {
                    for (var i = 0; i < 5; i++) {
                        host.action("knob_turn", { index: 2, delta: 1, fine: false, layer: "page" });
                    }
                } else if (bytes[0] === 0xB0 && bytes[1] === 0x02) {
                    host.action("shift", { held: false });
                    for (var j = 0; j < 300; j++) {
                        host.action("wheel", { delta: 1, shift: false });
                    }
                }
            });
            host.onState(function(st) {
                host.notice("MIX:" + st.mixerLevels.join(","));
            });
        )");

        ControllerHost host;
        host.set_controllers_dir(dir.string());
        std::vector<PortInfo> ports = {
            {"hw:8,0,0", "RingDev", "RingDev MIDI", "usb", true, true, false},
            {"hw:8,0,1", "RingDev", "RingDev CTRL", "usb", true, true, false},
        };
        host.update_ports(ports, 100);
        check(host.active_count() == 1, "ring-drv attached");

        // Flood 600 notes on unlistened non-consumed "midi" port after 1 ctrl message:
        // because "midi" has no onMidi listener, it must NOT evict the "ctrl" packet!
        host.on_midi("hw:8,0,1", make_packet({0xB0, 0x01, 0x01}));
        bool all_passed = true;
        for (int i = 0; i < 600; ++i) {
            if (host.on_midi("hw:8,0,0", make_packet({0x90, 60, 100}))) all_passed = false;
        }
        check(all_passed, "unlistened non-consumed midi passes through");

        HostState st;
        st.mixer_levels = {10, 20, 30, 40, 50, 60, 70, 127};
        host.tick(110, &st);

        auto coalesced = drain_actions(host);
        check(coalesced.size() == 1 && coalesced[0].kind == Action::Kind::KnobTurn &&
                  coalesced[0].index == 2 && coalesced[0].delta == 5,
              "consecutive KnobTurns coalesced & unlistened midi did not flood inbound ring");

        auto mix_notices = drain_notices(host);
        check(mix_notices.size() == 1 && mix_notices[0] == "MIX:10,20,30,40,50,60,70,127",
              "state.mixerLevels exposed accurately to JS");

        // Overflow action ring: Shift(false) release edge must survive 300 wheel actions
        host.on_midi("hw:8,0,1", make_packet({0xB0, 0x02, 0x01}));
        host.tick(120, &st);
        auto overflow_acts = drain_actions(host);
        bool release_survived = std::any_of(overflow_acts.begin(), overflow_acts.end(), [](const Action& a) {
            return a.kind == Action::Kind::Shift && !a.down;
        });
        check(overflow_acts.size() == 256 && release_survived,
              "down=false release edge survived action ring overflow");
    }

    // 5. Unknown press control rejection, direction-preserving KnobTurn coalescing,
    //    and getter-timeout fault preventing stuck held controls
    {
        const auto dir = tmp_root / "safety_press_and_dir";
        const auto drv = dir / "press-dir";
        write_text(drv / "controller.json", R"({
            "api_version": 1,
            "id": "press-dir",
            "name": "Press & Dir",
            "entry": "driver.js",
            "ports": { "ctrl": { "match": ["PressDir"] } },
            "consume_ports": ["ctrl"]
        })");
        write_text(drv / "driver.js", R"(
            host.onMidi("ctrl", function(bytes) {
                if (bytes[0] === 0xB0 && bytes[1] === 0x01) {
                    host.action("press", { control: "bogus_unknown", down: true });
                } else if (bytes[0] === 0xB0 && bytes[1] === 0x02) {
                    host.action("knob_turn", { index: 1, delta: 1, fine: false, layer: "page" });
                    host.action("knob_turn", { index: 1, delta: 2, fine: false, layer: "page" });
                    host.action("knob_turn", { index: 1, delta: -1, fine: false, layer: "page" });
                } else if (bytes[0] === 0xB0 && bytes[1] === 0x03) {
                    var evil = {
                        control: "play",
                        get down() { while (true) {} }
                    };
                    host.action("press", evil);
                }
            });
        )");

        ControllerHost host;
        std::vector<std::string> logs;
        host.set_log_sink([&](const std::string&, const std::string& msg) { logs.push_back(msg); });
        host.set_controllers_dir(dir.string());
        std::vector<PortInfo> ports = {{"hw:8,1,0", "PressDir", "PressDir CTRL", "usb", true, true, false}};
        host.update_ports(ports, 100);
        check(host.active_count() == 1, "press-dir driver attached");

        // Unknown control rejected cleanly without enqueuing or retaining held state
        host.on_midi("hw:8,1,0", make_packet({0xB0, 0x01, 0x01}));
        host.tick(110);
        check(drain_actions(host).empty(), "unknown press control rejected cleanly");
        check(!logs.empty() && logs.back().find("unknown press control") != std::string::npos,
              "unknown press control logged");

        // Same-direction KnobTurn (+1 + +2 -> +3) coalesces, opposite direction (-1) stays separate
        host.on_midi("hw:8,1,0", make_packet({0xB0, 0x02, 0x01}));
        host.tick(120);
        auto dir_acts = drain_actions(host);
        check(dir_acts.size() == 2 &&
                  dir_acts[0].kind == Action::Kind::KnobTurn && dir_acts[0].delta == 3 &&
                  dir_acts[1].kind == Action::Kind::KnobTurn && dir_acts[1].delta == -1,
              "same-direction KnobTurn coalesced while opposite direction preserved");

        // Getter timeout on `down` must fault without enqueuing or leaving `play` held
        host.on_midi("hw:8,1,0", make_packet({0xB0, 0x03, 0x01}));
        host.tick(130);
        check(host.active_count() == 0, "getter timeout faulted driver");
        check(drain_actions(host).empty(), "getter timeout did not enqueue or retain stuck press");
        host.update_ports({}, 140);
        check(drain_actions(host).empty(), "teardown after getter timeout emits no spurious release");
    }

    // 6. Dequeue-before-dispatch, hot-unplug mid-packet stability, and fair timer rotation
    {
        const auto dir = tmp_root / "safety_budget_and_rotation";
        const auto drv_a = dir / "a-first";
        const auto drv_b = dir / "b-second";
        write_text(drv_a / "controller.json", R"({
            "api_version": 1,
            "id": "a-first",
            "name": "First",
            "entry": "driver.js",
            "ports": { "ctrl": { "match": ["DevA"] } },
            "consume_ports": ["ctrl"]
        })");
        write_text(drv_a / "driver.js", R"(
            host.onMidi("ctrl", function(bytes) {
                host.notice("A:" + bytes[2]);
            });
        )");

        write_text(drv_b / "controller.json", R"({
            "api_version": 1,
            "id": "b-second",
            "name": "Second",
            "entry": "driver.js",
            "ports": { "ctrl": { "match": ["DevB"] } },
            "consume_ports": ["ctrl"]
        })");
        write_text(drv_b / "driver.js", R"(
            function burn(ms) {
                var end = Date.now() + ms;
                while (Date.now() < end) {}
            }
            host.onMidi("ctrl", function(bytes) {
                burn(15);
                host.notice("B1:" + bytes[2]);
            });
            host.onMidi("ctrl", function(bytes) {
                host.notice("B2:" + bytes[2]);
            });
            host.setInterval(10, function() { burn(15); host.notice("T1"); });
            host.setInterval(10, function() { burn(15); host.notice("T2"); });
        )");

        ControllerHost host;
        host.set_controllers_dir(dir.string());
        std::vector<PortInfo> both = {
            {"hw:7,0,0", "DevA", "DevA CTRL", "usb", true, true, false},
            {"hw:7,1,0", "DevB", "DevB CTRL", "usb", true, true, false},
        };
        host.update_ports(both, 100);
        check(host.active_count() == 2, "two controllers attached for hotplug/rotation test");

        // Send a packet to DevB whose first listener burns 15 ms (exceeding the 10 ms headroom
        // for a second 50 ms-budgeted callback in the same 60 ms tick), pausing before B2.
        host.on_midi("hw:7,1,0", make_packet({0xB0, 0x01, 42}));
        host.tick(105);
        auto n1 = drain_notices(host);
        check(n1.size() == 1 && n1[0] == "B1:42", "first listener ran and paused cleanly before second listener");

        // Hot-unplug DevA while DevB is mid-packet, then resume on next tick:
        // DevB must cleanly finish B2:42 without mis-targeting or dropping the packet!
        std::vector<PortInfo> only_b = {
            {"hw:7,1,0", "DevB", "DevB CTRL", "usb", true, true, false},
        };
        host.update_ports(only_b, 106);
        host.tick(107);
        auto n2 = drain_notices(host);
        check(n2.size() == 1 && n2[0] == "B2:42", "hot-unplugging earlier instance preserved mid-packet resumption on DevB");

        // Fair timer rotation: both T1 and T2 are due at t=200; T1 burns 15 ms so tick pauses,
        // and on the next tick T2 must run (rotating past T1 instead of always restarting at T1!).
        host.tick(200);
        auto t_first = drain_notices(host);
        host.tick(220);
        auto t_second = drain_notices(host);
        const bool saw_t1 = std::find(t_first.begin(), t_first.end(), "T1") != t_first.end();
        const bool saw_t2 = std::find(t_second.begin(), t_second.end(), "T2") != t_second.end();
        check(saw_t1 && saw_t2, "timer rotation advanced fairly from T1 to T2 across budgeted ticks");
    }

    // 7. Self-replenishing Promise microtask chain does not starve other controllers' MIDI/timers/state
    {
        const auto dir = tmp_root / "safety_promise_rotation";
        const auto drv_busy = dir / "a-busy";
        const auto drv_quiet = dir / "b-quiet";
        write_text(drv_busy / "controller.json", R"({
            "api_version": 1,
            "id": "a-busy",
            "name": "Busy",
            "entry": "driver.js",
            "ports": { "ctrl": { "match": ["BusyDev"] } },
            "consume_ports": ["ctrl"]
        })");
        write_text(drv_busy / "driver.js", R"(
            function burn(ms) {
                var end = Date.now() + ms;
                while (Date.now() < end) {}
            }
            var jobCount = 0;
            function step() {
                jobCount++;
                burn(15);
                if (jobCount < 6) Promise.resolve().then(step);
            }
            host.onMidi("ctrl", function() {
                Promise.resolve().then(step);
            });
            host.onState(function(st) {
                host.notice("BUSY_ST:" + st.trackIndex);
            });
        )");

        write_text(drv_quiet / "controller.json", R"({
            "api_version": 1,
            "id": "b-quiet",
            "name": "Quiet",
            "entry": "driver.js",
            "ports": { "ctrl": { "match": ["QuietDev"] } },
            "consume_ports": ["ctrl"]
        })");
        write_text(drv_quiet / "driver.js", R"(
            host.onMidi("ctrl", function(bytes) {
                host.notice("Q_MIDI:" + bytes[2]);
            });
            host.setInterval(10, function() {
                host.notice("Q_TMR");
            });
            host.onState(function(st) {
                host.notice("Q_ST:" + st.trackIndex);
            });
        )");

        ControllerHost host;
        host.set_controllers_dir(dir.string());
        std::vector<PortInfo> ports = {
            {"hw:6,0,0", "BusyDev", "BusyDev CTRL", "usb", true, true, false},
            {"hw:6,1,0", "QuietDev", "QuietDev CTRL", "usb", true, true, false},
        };
        host.update_ports(ports, 100);
        check(host.active_count() == 2, "promise-rotation controllers attached");

        // Kick off self-replenishing Promise chain first, then feed MIDI + Timer + State while it runs
        host.on_midi("hw:6,0,0", make_packet({0xB0, 0x01, 1}));
        host.tick(105);

        host.on_midi("hw:6,1,0", make_packet({0xB0, 0x01, 77}));

        HostState st;
        st.track_index = 4;

        bool saw_q_midi = false;
        bool saw_q_tmr = false;
        bool saw_q_st = false;
        bool saw_busy_st = false;
        // Run 2 ticks while the Promise chain is still churning to prove MIDI, Timers, and State are not starved.
        for (int t = 0; t < 2; ++t) {
            host.tick(uint64_t(120 + t * 20), &st);
            for (const auto& n : drain_notices(host)) {
                if (n == "Q_MIDI:77") saw_q_midi = true;
                if (n == "Q_TMR") saw_q_tmr = true;
                if (n == "Q_ST:4") saw_q_st = true;
                if (n == "BUSY_ST:4") saw_busy_st = true;
            }
        }
        check(saw_q_midi && saw_q_tmr && saw_q_st && saw_busy_st,
              "4-phase rotation prevented Promise chain from starving MIDI, timers, or state");
    }

    // 8. Inbound overflow held-control recovery, release deduplication, and staged startup cleanup
    {
        // (a) Startup failure staging: eval throw & onConnect timeout leak zero MIDI/actions/notices
        const auto dir_fail = tmp_root / "safety_startup_staging";
        const auto drv_throw = dir_fail / "eval-throw";
        write_text(drv_throw / "controller.json", R"({
            "api_version": 1,
            "id": "eval-throw",
            "name": "Eval Throw",
            "entry": "driver.js",
            "ports": { "ctrl": { "match": ["StageFail1"] } }
        })");
        write_text(drv_throw / "driver.js", R"(
            host.sendMidi("ctrl", [0xF0, 0x01, 0xF7]);
            host.action("press", { control: "play", down: true });
            host.notice("SHOULD_NOT_LEAK");
            throw new Error("init failed");
        )");

        const auto drv_hang = dir_fail / "connect-hang";
        write_text(drv_hang / "controller.json", R"({
            "api_version": 1,
            "id": "connect-hang",
            "name": "Connect Hang",
            "entry": "driver.js",
            "ports": { "ctrl": { "match": ["StageFail2"] } }
        })");
        write_text(drv_hang / "driver.js", R"(
            host.onConnect(function() {
                host.sendMidi("ctrl", [0xF0, 0x02, 0xF7]);
                host.action("shift", { held: true });
                host.notice("SHOULD_NOT_LEAK_CONNECT");
                while (true) {}
            });
        )");

        ControllerHost fail_host;
        std::vector<std::string> fail_logs;
        fail_host.set_log_sink([&](const std::string&, const std::string& msg) { fail_logs.push_back(msg); });
        fail_host.set_controllers_dir(dir_fail.string());
        std::vector<PortInfo> fail_ports = {
            {"hw:5,0,0", "StageFail1", "StageFail1 CTRL", "usb", true, true, false},
            {"hw:5,1,0", "StageFail2", "StageFail2 CTRL", "usb", true, true, false},
        };
        fail_host.update_ports(fail_ports, 100);
        check(fail_host.active_count() == 0, "failing startup drivers did not attach");
        check(drain_outbound(fail_host).empty(), "failed startup leaked zero outbound MIDI");
        check(drain_actions(fail_host).empty(), "failed startup leaked zero actions");
        auto fail_notices = drain_notices(fail_host);
        const bool leaked_script_notice = std::any_of(fail_notices.begin(), fail_notices.end(), [](const std::string& s) {
            return s.find("SHOULD_NOT_LEAK") != std::string::npos;
        });
        check(!leaked_script_notice, "failed startup leaked zero script notices");

        // (b) Inbound overflow recovery + duplicate release deduplication
        const auto dir_ovf = tmp_root / "safety_inbound_overflow";
        const auto drv_ovf = dir_ovf / "ovf-drv";
        write_text(drv_ovf / "controller.json", R"({
            "api_version": 1,
            "id": "ovf-drv",
            "name": "Overflow & Dedup",
            "entry": "driver.js",
            "ports": { "ctrl": { "match": ["OvfDev"] } },
            "consume_ports": ["ctrl"]
        })");
        write_text(drv_ovf / "driver.js", R"(
            host.onMidi("ctrl", function(bytes) {
                if (bytes[0] === 0xB0 && bytes[1] === 0x01) {
                    host.action("shift", { held: true });
                } else if (bytes[0] === 0xB0 && bytes[1] === 0x02) {
                    host.action("shift", { held: false });
                    for (var i = 0; i < 256; i++) {
                        host.action("press", { control: "minus", down: false });
                    }
                }
            });
        )");

        ControllerHost host;
        host.set_controllers_dir(dir_ovf.string());
        std::vector<PortInfo> ports = {{"hw:5,2,0", "OvfDev", "OvfDev CTRL", "usb", true, true, false}};
        host.update_ports(ports, 100);
        check(host.active_count() == 1, "ovf-drv attached");

        // 1) Dedup: shift=false followed by 256 duplicate minus releases -> only 2 actions queued
        host.on_midi("hw:5,2,0", make_packet({0xB0, 0x02, 0x01}));
        host.tick(110);
        auto dedup = drain_actions(host);
        check(dedup.size() == 2 &&
                  dedup[0].kind == Action::Kind::Shift && !dedup[0].down &&
                  dedup[1].kind == Action::Kind::Press && std::string_view(dedup[1].control) == "minus" && !dedup[1].down,
              "duplicate minus releases deduplicated while preserving shift=false");

        // 2) Hold shift, then overflow the 512-entry inbound ring before tick()
        host.on_midi("hw:5,2,0", make_packet({0xB0, 0x01, 0x7F}));
        host.tick(120);
        auto held = drain_actions(host);
        check(held.size() == 1 && held[0].kind == Action::Kind::Shift && held[0].down, "shift held before overflow");

        for (int i = 0; i < 520; ++i) {
            host.on_midi("hw:5,2,0", make_packet({0x90, 60, 0}));
        }
        host.tick(130);
        auto recovered = drain_actions(host);
        const bool shift_released = std::any_of(recovered.begin(), recovered.end(), [](const Action& a) {
            return a.kind == Action::Kind::Shift && !a.down;
        });
        check(shift_released, "inbound ring overflow automatically released held shift on tick");
    }

    // 9. Replacement controller instance must never see pre-connect queued or in-flight MIDI
    {
        const auto dir = tmp_root / "safety_replacement_pkt_seq";
        const auto drv_a = dir / "ctrl-a";
        write_text(drv_a / "controller.json", R"({
            "api_version": 1,
            "id": "ctrl-a",
            "name": "Initial",
            "entry": "driver.js",
            "ports": { "ctrl": { "match": ["ReplDev"] } },
            "consume_ports": ["ctrl"]
        })");
        write_text(drv_a / "driver.js", R"(
            function burn(ms) {
                var end = Date.now() + ms;
                while (Date.now() < end) {}
            }
            host.onMidi("ctrl", function(bytes) {
                burn(15);
                host.notice("OLD1:" + bytes[2]);
            });
            host.onMidi("ctrl", function(bytes) {
                host.notice("OLD2:" + bytes[2]);
            });
        )");

        ControllerHost host;
        host.set_controllers_dir(dir.string());
        std::vector<PortInfo> ports = {{"hw:5,3,0", "ReplDev", "ReplDev CTRL", "usb", true, true, false}};
        host.update_ports(ports, 100);
        check(host.active_count() == 1, "initial replacement-test driver attached");

        // Queue TWO packets while initial driver is attached:
        // packet 11 pauses mid-packet after OLD1:11, leaving packet 22 STILL queued in inbound_.
        host.on_midi("hw:5,3,0", make_packet({0xB0, 0x01, 11}));
        host.on_midi("hw:5,3,0", make_packet({0xB0, 0x01, 22}));
        host.tick(110);
        auto before_replace = drain_notices(host);
        check(before_replace.size() == 1 && before_replace[0] == "OLD1:11",
              "initial driver paused mid-packet with second pre-connect packet still queued");

        // Hot-unplug then re-plug on the same port WITHOUT rescan(): in-flight packet 11
        // and queued pre-connect packet 22 remain in flight / inbound_!
        host.update_ports({}, 120);
        host.update_ports(ports, 130);
        check(host.active_count() == 1, "replacement driver attached");

        // Send post-connect packet 55 and drain everything
        host.on_midi("hw:5,3,0", make_packet({0xB0, 0x01, 55}));
        host.tick(140);
        host.tick(150);
        auto repl_notices = drain_notices(host);
        const bool saw_pre_11 = std::find(repl_notices.begin(), repl_notices.end(), "OLD1:11") != repl_notices.end() ||
                                std::find(repl_notices.begin(), repl_notices.end(), "OLD2:11") != repl_notices.end();
        const bool saw_pre_22 = std::find(repl_notices.begin(), repl_notices.end(), "OLD1:22") != repl_notices.end() ||
                                std::find(repl_notices.begin(), repl_notices.end(), "OLD2:22") != repl_notices.end();
        const bool saw_post_55 = std::find(repl_notices.begin(), repl_notices.end(), "OLD1:55") != repl_notices.end() &&
                                 std::find(repl_notices.begin(), repl_notices.end(), "OLD2:55") != repl_notices.end();
        check(!saw_pre_11 && !saw_pre_22 && saw_post_55,
              "replacement instance skipped pre-connect in-flight & queued packets and received post-connect packet");
    }

    // 3. Listener & timer caps + clearInterval reuse + re-entrant onConnect
    {
        const auto dir = tmp_root / "safety_caps";
        const auto drv = dir / "caps-driver";
        write_text(drv / "controller.json", R"({
            "api_version": 1,
            "id": "caps-driver",
            "name": "Caps Driver",
            "entry": "driver.js",
            "ports": { "ctrl": { "match": ["CapsDev"] } }
        })");
        write_text(drv / "driver.js", R"(
            var connectOrder = [];
            host.onConnect(function() {
                connectOrder.push("first");
                host.onConnect(function() { connectOrder.push("reentrant"); });
            });
            host.onConnect(function() {
                connectOrder.push("second");
                host.notice("ORDER:" + connectOrder.join(","));

                var midiThrew = false;
                for (var i = 0; i < 65; i++) {
                    try { host.onMidi("ctrl", function() {}); }
                    catch (e) { if (i === 64) midiThrew = true; }
                }
                host.notice("MIDI_CAP:" + (midiThrew ? "OK" : "FAIL"));

                var timerIds = [];
                var timerThrew = false;
                for (var t = 0; t < 33; t++) {
                    try { timerIds.push(host.setInterval(1000, function() {})); }
                    catch (e) { if (t === 32) timerThrew = true; }
                }
                host.clearInterval(timerIds[0]);
                var reusedOk = false;
                try {
                    var id = host.setInterval(1000, function() {});
                    reusedOk = id > 0;
                } catch (e) { reusedOk = false; }
                host.notice("TIMER_CAP:" + (timerThrew && reusedOk ? "OK" : "FAIL"));
            });
        )");

        ControllerHost host;
        std::vector<std::string> logs;
        host.set_log_sink([&](const std::string&, const std::string& msg) { logs.push_back(msg); });
        host.set_controllers_dir(dir.string());
        std::vector<PortInfo> ports = {{"hw:9,2,0", "CapsDev", "CapsDev MIDI", "usb", true, true, false}};
        host.update_ports(ports, 100);
        check(host.active_count() == 1, "caps driver attached");

        auto notices = drain_notices(host);
        auto has_notice = [&](const std::string& s) {
            return std::find(notices.begin(), notices.end(), s) != notices.end();
        };
        check(has_notice("ORDER:first,second"), "re-entrant onConnect snapshot ran initial listeners safely");
        check(has_notice("MIDI_CAP:OK"), "onMidi listener cap rejected 65th listener with RangeError");
        check(has_notice("TIMER_CAP:OK"), "setInterval cap rejected 33rd timer and allowed reuse after clearInterval");
        check(logs.empty(), "caps & re-entrancy test had zero uncaught exceptions");
    }
}

} // namespace

int main() {
    const auto tmp = std::filesystem::temp_directory_path() / "melodee_controller_tests";
    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);
    std::filesystem::create_directories(tmp, ec);

    test_core_host(tmp);
    {
        // Verify plugin_card() resolves both active row (params[0..2]) and visible 2x3 window[0..5]
        melodee::PluginPanel panel;
        panel.entry = 2;
        panel.status = melodee::PluginStatus::Ready;
        panel.row = 0;
        panel.window_first = 0;
        panel.window_rows = 2;
        for (unsigned i = 0; i < 6; ++i) {
            panel.window[i].used = true;
            std::snprintf(panel.window[i].name, sizeof(panel.window[i].name), "Param%u", i + 1);
            panel.window[i].value = int16_t(100 * (i + 1));
            if (i < 3) panel.params[i] = panel.window[i];
        }
        const auto* c0 = melodee::plugin_card(panel, melodee::plugin_binding(2, 0));
        const auto* c3 = melodee::plugin_card(panel, melodee::plugin_binding(2, 3));
        const auto* c5 = melodee::plugin_card(panel, melodee::plugin_binding(2, 5));
        const auto* c6 = melodee::plugin_card(panel, melodee::plugin_binding(2, 6));
        check(c0 && std::string(c0->name) == "Param1" && c0->value == 100, "plugin_card resolves row 0 K1");
        check(c3 && std::string(c3->name) == "Param4" && c3->value == 400, "plugin_card resolves window row 1 K4");
        check(c5 && std::string(c5->name) == "Param6" && c5->value == 600, "plugin_card resolves window row 1 K6");
        check(c6 == nullptr, "plugin_card returns null past window_rows * 3");

        // Last row of a 2-row page: row = 1, window_first = 0 -> window[0..2] is row 0, params[0..2] is row 1
        panel.row = 1;
        for (unsigned i = 0; i < 3; ++i) panel.params[i] = panel.window[3 + i];
        const auto* top0 = melodee::plugin_card(panel, melodee::plugin_binding(2, 0));
        const auto* bot2 = melodee::plugin_card(panel, melodee::plugin_binding(2, 5));
        check(top0 && std::string(top0->name) == "Param1", "plugin_card resolves top window row when panel.row == 1");
        check(bot2 && std::string(bot2->name) == "Param6", "plugin_card resolves active row when panel.row == 1");
    }
    test_generic_control_surface(tmp);
    test_safety_guards(tmp);

    // 9. Bounded startup staging (MIDI & notices) rejects and blacklists without leaking
    {
        const auto dir = tmp / "staging_caps";
        write_text(dir / "midi-flood" / "controller.json", R"({
            "api_version": 1,
            "id": "midi-flood",
            "entry": "driver.js",
            "ports": { "ctrl": { "match": ["FloodMidi"] } }
        })");
        write_text(dir / "midi-flood" / "driver.js", R"(
            host.onConnect(function() {
                for (let i = 0; i < 600; i++) host.sendMidi("ctrl", [0xB0, 1, i & 127]);
            });
        )");
        write_text(dir / "notice-flood" / "controller.json", R"({
            "api_version": 1,
            "id": "notice-flood",
            "entry": "driver.js",
            "ports": { "ctrl": { "match": ["FloodNotice"] } }
        })");
        write_text(dir / "notice-flood" / "driver.js", R"(
            host.onConnect(function() {
                for (let i = 0; i < 40; i++) host.notice("SPAM_" + i);
            });
        )");
        ControllerHost h;
        std::vector<std::string> logs;
        h.set_log_sink([&](const std::string&, const std::string& m) { logs.push_back(m); });
        h.set_controllers_dir(dir.string());
        std::vector<PortInfo> ports = {
            {"hw:11,0,0", "FloodMidi", "FloodMidi Port", "usb", true, true, false},
            {"hw:11,1,0", "FloodNotice", "FloodNotice Port", "usb", true, true, false},
        };
        h.update_ports(ports, 100);
        check(h.active_count() == 0, "startup staging overflow rejected both drivers");
        check(drain_outbound(h).empty(), "startup MIDI flood leaked zero outbound packets");
        check(drain_notices(h).empty(), "startup notice flood leaked zero notices");
        check(logs.size() >= 2, "startup staging overflow logged rejection");
    }

    // 10. Inbound overflow invalidates stale deferred listener so it cannot re-assert held shift
    {
        const auto dir = tmp / "overflow_deferred";
        write_text(dir / "defer" / "controller.json", R"({
            "api_version": 1,
            "id": "defer-drv",
            "entry": "driver.js",
            "ports": { "ctrl": { "match": ["DeferDev"] } },
            "consume_ports": ["ctrl"]
        })");
        write_text(dir / "defer" / "driver.js", R"(
            host.onMidi("ctrl", function(bytes) {
                if (bytes[0] === 0xB0 && bytes[1] === 10 && bytes[2] === 127) {
                    const end = Date.now() + 20;
                    while (Date.now() < end) {}
                }
            });
            host.onMidi("ctrl", function(bytes) {
                if (bytes[0] === 0xB0 && bytes[1] === 10 && bytes[2] === 127) {
                    host.action("shift", { held: true });
                } else if (bytes[0] === 0xB0 && bytes[1] === 10 && bytes[2] === 0) {
                    host.action("shift", { held: false });
                }
            });
        )");
        ControllerHost h;
        h.set_controllers_dir(dir.string());
        h.update_ports({{"hw:12,0,0", "DeferDev", "DeferDev CTRL", "usb", true, true, false}}, 100);
        check(h.active_count() == 1, "deferred-overflow driver attached");
        // First packet takes 20 ms in listener 1, deferring listener 2 to the next tick.
        h.on_midi("hw:12,0,0", make_packet({0xB0, 10, 127}));
        h.tick(110);
        check(drain_actions(h).empty(), "listener 2 deferred before asserting shift");
        // Queue shift-up, then 512 unrelated packets to overflow and evict shift-up.
        h.on_midi("hw:12,0,0", make_packet({0xB0, 10, 0}));
        for (int i = 0; i < 512; ++i) h.on_midi("hw:12,0,0", make_packet({0xB0, 20, uint8_t(i & 127)}));
        h.tick(180);
        auto acts = drain_actions(h);
        const bool shift_asserted = std::any_of(acts.begin(), acts.end(), [](const Action& a) {
            return a.kind == Action::Kind::Shift && a.down;
        });
        check(!shift_asserted, "deferred pre-overflow listener invalidated and did not assert held shift");
    }

    // 11. Role-mapping fallback exclusion & explicit shared-port arbitration
    {
        const auto dir = tmp / "role_arb";
        write_text(dir / "fb" / "controller.json", R"({
            "api_version": 1,
            "id": "fb-drv",
            "entry": "driver.js",
            "ports": {
                "midi": { "match": ["SinglePort", "MIDI"] },
                "daw":  { "match": ["SinglePort", "DAW"], "fallback_index": 0 }
            },
            "consume_ports": ["daw"]
        })");
        write_text(dir / "fb" / "driver.js", R"(
            host.onMidi("midi", function() { host.notice("MIDI_ROLE"); });
            host.onMidi("daw", function() { host.notice("DAW_ROLE"); });
        )");
        ControllerHost h;
        h.set_controllers_dir(dir.string());
        h.update_ports({{"hw:13,0,0", "SinglePort", "SinglePort MIDI", "usb", true, true, false}}, 100);
        check(h.active_count() == 1, "fallback-exclusion driver attached");
        check(!h.claims_input("hw:13,0,0"), "consumed daw fallback did not hijack matched midi port");
        check(!h.on_midi("hw:13,0,0", make_packet({0x90, 60, 100})), "midi port remains unconsumed");
        h.tick(110);
        auto notes = drain_notices(h);
        check(notes.size() == 1 && notes[0] == "MIDI_ROLE", "only midi role received packet");

        // Two explicit roles matching the same input: both receive onMidi, and unconsumed role blocks exclusive claim.
        const auto dir2 = tmp / "role_shared";
        write_text(dir2 / "shared" / "controller.json", R"({
            "api_version": 1,
            "id": "shared-drv",
            "entry": "driver.js",
            "ports": {
                "midi": { "match": ["ComboPort"] },
                "daw":  { "match": ["ComboPort"] }
            },
            "consume_ports": ["daw"]
        })");
        write_text(dir2 / "shared" / "driver.js", R"(
            host.onMidi("midi", function(b, r) { host.notice("R:" + r); });
            host.onMidi("daw", function(b, r) { host.notice("R:" + r); });
        )");
        ControllerHost h2;
        h2.set_controllers_dir(dir2.string());
        h2.update_ports({{"hw:14,0,0", "ComboPort", "ComboPort In", "usb", true, true, false}}, 100);
        check(h2.active_count() == 1, "shared-role driver attached");
        check(!h2.claims_input("hw:14,0,0"), "shared port with unconsumed role stays unconsumed");
        h2.on_midi("hw:14,0,0", make_packet({0x90, 60, 100}));
        h2.tick(110);
        auto notes2 = drain_notices(h2);
        const bool got_midi = std::find(notes2.begin(), notes2.end(), "R:midi") != notes2.end();
        const bool got_daw = std::find(notes2.begin(), notes2.end(), "R:daw") != notes2.end();
        check(got_midi && got_daw, "both explicit roles on shared input received onMidi");
    }

    // 12. Symlink escape rejection & duplicate manifest id deduplication
    {
        const auto dir = tmp / "fs_guards";
        const auto outside = tmp / "outside_secret.js";
        write_text(outside, "host.notice('ESCAPED');");
        write_text(dir / "a-escape" / "controller.json", R"({
            "api_version": 1,
            "id": "escape-drv",
            "entry": "driver.js",
            "ports": { "ctrl": { "match": ["Esc"] } }
        })");
        std::filesystem::remove(dir / "a-escape" / "driver.js", ec);
        std::filesystem::create_symlink(outside, dir / "a-escape" / "driver.js", ec);
        write_text(dir / "b-dup1" / "controller.json", R"({
            "api_version": 1,
            "id": "dup-id",
            "entry": "driver.js",
            "ports": { "ctrl": { "match": ["Dup"] } }
        })");
        write_text(dir / "b-dup1" / "driver.js", "");
        write_text(dir / "c-dup2" / "controller.json", R"({
            "api_version": 1,
            "id": "dup-id",
            "entry": "driver.js",
            "ports": { "ctrl": { "match": ["Dup"] } }
        })");
        write_text(dir / "c-dup2" / "driver.js", "");
        auto found = discover_controllers(dir.string());
        check(found.size() == 1 && found[0].id == "dup-id",
              "symlink escape rejected and duplicate manifest id deduplicated");
    }

    // 13. ClaimedPortLedger: Thru handoff, channel-scoped AllNotesOff + echo bit, port isolation, slot reclamation
    {
        melodee::ClaimedPortLedger ledger;
        ledger.record_thru_note_on("hw:1,0,0", 1, 60);
        ledger.record_local_note_on("hw:1,0,0", 0, 60, 1, false);
        ledger.record_local_note_on("hw:1,0,0", 1, 64, 2, true);
        ledger.record_local_note_on("hw:2,0,0", 2, 60, 1, false);

        // Claimed NoteOff on hw:1,0,0 ch 1 note 60 releases Thru + track 0, never hw:2,0,0 track 2
        bool had_thru = false;
        std::array<uint8_t, melodee::track_count> rel {};
        check(ledger.take_claimed_note_off("hw:1,0,0", 1, 60, had_thru, rel), "claimed NoteOff found obligation");
        check(had_thru && rel[0] == 1 && rel[1] == 0 && rel[2] == 0,
              "claimed NoteOff released only hw:1,0,0 ch1 track 0 and Thru");

        // Claimed AllNotesOff on hw:1,0,0 ch 1 must NOT clear ch 2 track 1
        bool ano_thru = false;
        std::vector<std::tuple<unsigned, int, bool>> ano_rel;
        ledger.take_claimed_all_notes_off("hw:1,0,0", 1, ano_thru, [&](unsigned t, int k, bool echoed) {
            ano_rel.emplace_back(t, k, echoed);
        });
        check(!ano_thru && ano_rel.empty(), "ch 1 AllNotesOff left ch 2 note untouched");

        // Claimed AllNotesOff on hw:1,0,0 ch 2 releases track 1 note 64 with echo bit preserved
        ledger.take_claimed_all_notes_off("hw:1,0,0", 2, ano_thru, [&](unsigned t, int k, bool echoed) {
            ano_rel.emplace_back(t, k, echoed);
        });
        check(ano_rel.size() == 1 && std::get<0>(ano_rel[0]) == 1 && std::get<1>(ano_rel[0]) == 64 &&
              std::get<2>(ano_rel[0]), "ch 2 AllNotesOff released track 1 note 64 with echo bit");

        // Slot reclamation across 40 distinct port addresses
        ledger.clear();
        for (int i = 0; i < 40; ++i) {
            const std::string addr = "hw:99,0," + std::to_string(i);
            ledger.record_thru_note_on(addr, 1, 60);
            ledger.clear_thru_note(addr, 1, 60);
        }
        check(ledger.used_slot_count() == 0, "empty ledger slots reclaimed across 40 ports");
    }

    std::filesystem::remove_all(tmp, ec);

    std::printf("controllers: %d of %d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
