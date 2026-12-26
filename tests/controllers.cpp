// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#include "melodee/controllers/controller_host.h"
#include "melodee/controllers/controller_yaml.h"
#include "melodee/shell/midi_claim_ledger.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace melodee;
using namespace melodee::controllers;

static int g_checks = 0;
#define CHECK(cond)                                                                                   \
    do {                                                                                              \
        ++g_checks;                                                                                   \
        if (!(cond)) {                                                                                \
            std::cerr << "FAIL at " << __FILE__ << ":" << __LINE__ << ": " #cond << "\n";             \
            std::exit(1);                                                                             \
        }                                                                                             \
    } while (0)

static MidiPacket make_cc(uint8_t ch_1based, uint8_t cc, uint8_t val) {
    MidiPacket p;
    p.size = 3;
    p.bytes[0] = uint8_t(0xb0u | ((ch_1based - 1u) & 0x0fu));
    p.bytes[1] = cc & 0x7fu;
    p.bytes[2] = val & 0x7fu;
    return p;
}

static MidiPacket make_note(uint8_t ch_1based, uint8_t note, uint8_t vel, bool on = true) {
    MidiPacket p;
    p.size = 3;
    p.bytes[0] = uint8_t((on ? 0x90u : 0x80u) | ((ch_1based - 1u) & 0x0fu));
    p.bytes[1] = note & 0x7fu;
    p.bytes[2] = vel & 0x7fu;
    return p;
}

static void test_claim_ledger() {
    ClaimedPortLedger ledger;
    // Record local note on port A, track 0, ch 1, key 60 (echoed), and track 1, ch 2, key 60 (not echoed).
    ledger.record_local_note_on("hw:1,0,0", 0, 60, 1, true);
    ledger.record_local_note_on("hw:1,0,0", 1, 60, 2, false);
    ledger.record_thru_note_on("hw:1,0,0", 0, 1, 60);
    CHECK(ledger.used_slot_count() == 1);

    // Claimed NoteOff on ch 1 must release ONLY track 0 (ch 1) and queue Thru ch 1 release to dest 0.
    bool had_thru = false;
    std::array<uint8_t, track_count> released {};
    CHECK(ledger.take_claimed_note_off("hw:1,0,0", 1, 60, had_thru, released));
    CHECK(had_thru);
    CHECK(released[0] == 2u); // owned + echoed
    CHECK(released[1] == 0u); // ch 2 untouched!

    // Failed output send must retain pending Thru NoteOff until a subsequent pump succeeds.
    int drain_calls = 0;
    ledger.drain_pending_thru_offs([&](unsigned dest_idx, unsigned ch, int k) {
        CHECK(dest_idx == 0 && ch == 1 && k == 60);
        ++drain_calls;
        return false;
    });
    CHECK(drain_calls == 1);
    ledger.drain_pending_thru_offs([&](unsigned dest_idx, unsigned ch, int k) {
        CHECK(dest_idx == 0 && ch == 1 && k == 60);
        ++drain_calls;
        return true;
    });
    CHECK(drain_calls == 2);
    ledger.drain_pending_thru_offs([&](unsigned, unsigned, int) {
        ++drain_calls;
        return true;
    });
    CHECK(drain_calls == 2);

    // Claimed AllNotesOff on ch 2 releases track 1 and reclaims the empty slot; Thru releases stay scoped to owning port.
    ledger.record_thru_note_on("hw:1,0,0", 1, 2, 62);
    ledger.record_thru_note_on("hw:2,0,0", 1, 2, 64);
    int count = 0;
    ledger.take_claimed_all_notes_off("hw:1,0,0", 2, had_thru, [&](unsigned t, int k, bool echoed) {
        CHECK(t == 1 && k == 60 && !echoed);
        ++count;
    });
    CHECK(count == 1 && had_thru && ledger.used_slot_count() == 1); // hw:2,0,0 remains!
    int off_62 = 0, off_64 = 0;
    ledger.drain_pending_thru_offs([&](unsigned dest_idx, unsigned ch, int k) {
        CHECK(dest_idx == 1 && ch == 2);
        if (k == 62) ++off_62;
        if (k == 64) ++off_64;
        return true;
    });
    CHECK(off_62 == 1 && off_64 == 0);
    ledger.clear();

    // Invalid channel 0 must be ignored (no underflow to channel 16).
    ledger.record_thru_note_on("hw:1,0,0", 0, 0, 60);
    CHECK(ledger.used_slot_count() == 0);

    // Long (>63 char) port addresses must normalize consistently without leaking slots.
    const std::string long_addr(80, 'x');
    ledger.record_local_note_on(long_addr, 0, 64, 1, false);
    CHECK(ledger.used_slot_count() == 1);
    CHECK(ledger.take_claimed_note_off(long_addr, 1, 64, had_thru, released));
    CHECK(released[0] == 1u && ledger.used_slot_count() == 0);
}

static void test_yaml_parser_and_decoders() {
    CHECK(decode_relative_encoder(EncoderMode::RelTwos, 1) == 1);
    CHECK(decode_relative_encoder(EncoderMode::RelTwos, 127) == -1);
    CHECK(decode_relative_encoder(EncoderMode::RelTwos, 125) == -3);
    CHECK(decode_relative_encoder(EncoderMode::RelSignBit, 2) == 2);
    CHECK(decode_relative_encoder(EncoderMode::RelSignBit, 66) == -2);
    CHECK(decode_relative_encoder(EncoderMode::RelBinOffset, 67) == 3);
    CHECK(decode_relative_encoder(EncoderMode::RelBinOffset, 60) == -4);

    CHECK(is_safe_driver_filename("driver.so"));
    CHECK(!is_safe_driver_filename("../evil.so"));
    CHECK(!is_safe_driver_filename("sub/driver.so"));
    CHECK(!is_safe_driver_filename(".hidden.so"));
    CHECK(!is_safe_driver_filename("driver.js"));

    CHECK(is_allowed_control("play"));
    CHECK(is_allowed_control("undo"));
    CHECK(!is_allowed_control("power_off"));
    CHECK(!is_allowed_control("system_reset"));

    const char* good_yaml = R"(
# Example controller
api_version: 1
id: test-ctrl
name: "Test #1: Controller"

ports:
  daw:
    match: [Test DAW, "DAW, Alt"] # flow list with quoted comma
    fallback_index: 1
    consume: true
  midi:
    match:
      - 'Test MIDI'
      - MIDI Port
    fallback_index: 0
    consume: false

mappings:
  - trigger: cc
    role: daw
    channel: any
    number: 70
    action: knob_turn
    index: 0
    mode: rel_twos
  - trigger: cc
    role: daw
    channel: 1
    number: 74
    action: knob_set
    index: 10
    mode: abs
    layer: mixer
  - trigger: note
    role: daw
    channel: any
    number: 94
    action: press
    control: play
)";
    ControllerConfig cfg;
    std::string err;
    CHECK(parse_controller_yaml(good_yaml, "/tmp", "fallback", cfg, err));
    CHECK(cfg.api_version == 1 && cfg.id == "test-ctrl" && cfg.name == "Test #1: Controller");
    CHECK(cfg.ports.size() == 2 && cfg.mappings.size() == 3);
    CHECK(cfg.ports[0].consume && !cfg.ports[1].consume);
    CHECK(cfg.ports[0].match.size() == 2 && cfg.ports[0].match[1] == "DAW, Alt");
    CHECK(cfg.ports[1].match.size() == 2 && cfg.ports[1].match[0] == "Test MIDI");
    CHECK(cfg.mappings[1].index == 10 && cfg.mappings[1].layer == "mixer");

    // Disallowed control must fail parse.
    const char* bad_ctl =
        "api_version: 1\nports:\n  daw:\n    match: [X]\nmappings:\n"
        "  - trigger: note\n    role: daw\n    number: 1\n    action: press\n    control: settings\n";
    CHECK(!parse_controller_yaml(bad_ctl, "/tmp", "bad", cfg, err));

    // Unsafe driver path must fail parse.
    const char* bad_drv = "api_version: 1\ndriver: ../escape.so\nports:\n  daw:\n    match: [X]\n";
    CHECK(!parse_controller_yaml(bad_drv, "/tmp", "bad", cfg, err));

    // Unsafe controller id must fail parse.
    const char* bad_id = "api_version: 1\nid: ../escape\nports:\n  daw:\n    match: [X]\n";
    CHECK(!parse_controller_yaml(bad_id, "/tmp", "bad", cfg, err));

    // Unknown key, unknown port role, knob_turn with abs mode, and tab indentation must fail parse.
    const char* bad_key = "api_version: 1\ntypo: 1\nports:\n  daw:\n    match: [X]\n";
    CHECK(!parse_controller_yaml(bad_key, "/tmp", "bad", cfg, err));
    const char* bad_role =
        "api_version: 1\nports:\n  daw:\n    match: [X]\nmappings:\n"
        "  - trigger: note\n    role: missing\n    number: 1\n    action: press\n    control: play\n";
    CHECK(!parse_controller_yaml(bad_role, "/tmp", "bad", cfg, err));
    const char* bad_turn =
        "api_version: 1\nports:\n  daw:\n    match: [X]\nmappings:\n"
        "  - trigger: cc\n    role: daw\n    number: 70\n    action: knob_turn\n    index: 0\n    mode: abs\n";
    CHECK(!parse_controller_yaml(bad_turn, "/tmp", "bad", cfg, err));
    const char* bad_tab = "api_version: 1\nports:\n\tdaw:\n\t\tmatch: [X]\n";
    CHECK(!parse_controller_yaml(bad_tab, "/tmp", "bad", cfg, err));

    // Plain scalars with apostrophes and trailing comments must parse cleanly; unsupported layers must fail.
    const char* apostrophe_yaml =
        "api_version: 1\n"
        "name: Bob's Controller # inline comment\n"
        "ports:\n"
        "  daw:\n"
        "    match: [Bob's DAW, Other]\n";
    CHECK(parse_controller_yaml(apostrophe_yaml, "/tmp", "bob", cfg, err));
    CHECK(cfg.name == "Bob's Controller");
    CHECK(cfg.ports[0].match.size() == 2 && cfg.ports[0].match[0] == "Bob's DAW");
    const char* hyphen_apostrophe_yaml =
        "api_version: 1\n"
        "name: Rock-'n-Roll # input\n"
        "ports:\n"
        "  daw:\n"
        "    match: [Rock-'n-Roll] # input\n";
    CHECK(parse_controller_yaml(hyphen_apostrophe_yaml, "/tmp", "rock", cfg, err));
    CHECK(cfg.name == "Rock-'n-Roll");
    CHECK(cfg.ports[0].match.size() == 1 && cfg.ports[0].match[0] == "Rock-'n-Roll");
    const char* bad_layer =
        "api_version: 1\nports:\n  daw:\n    match: [X]\nmappings:\n"
        "  - trigger: cc\n    role: daw\n    number: 70\n    action: knob_turn\n    index: 0\n    mode: rel_twos\n    layer: mixre\n";
    CHECK(!parse_controller_yaml(bad_layer, "/tmp", "bad", cfg, err));
}

static void test_declarative_host(const fs::path& tmp) {
    const fs::path cdir = tmp / "controllers_yaml";
    const fs::path one = cdir / "box";
    fs::create_directories(one);
    {
        std::ofstream f(one / "controller.yaml");
        f << "api_version: 1\n"
             "id: box\n"
             "ports:\n"
             "  midi:\n"
             "    match: [Box MIDI]\n"
             "    fallback_index: 0\n"
             "    consume: false\n"
             "  daw:\n"
             "    match: [Box DAW]\n"
             "    fallback_index: 1\n"
             "    consume: true\n"
             "mappings:\n"
             "  - trigger: cc\n"
             "    role: daw\n"
             "    number: 70\n"
             "    action: knob_turn\n"
             "    index: 0\n"
             "    mode: rel_twos\n"
             "  - trigger: cc\n"
             "    role: daw\n"
             "    number: 64\n"
             "    action: press\n"
             "    control: metronome\n"
             "  - trigger: note\n"
             "    role: daw\n"
             "    number: 10\n"
             "    action: shift\n"
             "  - trigger: note\n"
             "    role: daw\n"
             "    number: 11\n"
             "    action: press\n"
             "    control: play\n";
    }

    ControllerHost host;
    host.set_controllers_dir(cdir.string());
    CHECK(host.config_count() == 1);

    // Unrelated USB keyboard must NOT be hijacked via fallback_index.
    std::vector<PortInfo> unrelated = {
        {"hw:9,0,0", "OtherKey", "OtherKey MIDI", "usb", true, true, false},
        {"hw:9,0,1", "OtherKey", "OtherKey Port 2", "usb", true, true, false},
    };
    host.update_ports(unrelated, 50);
    CHECK(host.active_count() == 0);

    std::vector<PortInfo> ports = {
        {"hw:1,0,0", "Box", "Box MIDI", "usb", true, true, false},
        {"hw:1,0,1", "Box", "Box DAW", "usb", true, true, false},
    };
    host.update_ports(ports, 100);
    CHECK(host.active_count() == 1);

    // consume=false port must NOT be consumed (returns false), consume=true MUST be consumed (returns true).
    CHECK(!host.on_midi("hw:1,0,0", make_note(1, 60, 100, true)));
    CHECK(host.on_midi("hw:1,0,1", make_cc(1, 70, 2)));
    CHECK(host.on_midi("hw:1,0,1", make_cc(1, 70, 3))); // should coalesce to +5!
    // Repeated CC>=64 on a Press mapping must edge-detect and fire only once.
    CHECK(host.on_midi("hw:1,0,1", make_cc(1, 64, 100)));
    CHECK(host.on_midi("hw:1,0,1", make_cc(1, 64, 127)));
    CHECK(host.on_midi("hw:1,0,1", make_cc(1, 64, 0)));
    CHECK(host.on_midi("hw:1,0,1", make_cc(1, 64, 10)));
    CHECK(host.on_midi("hw:1,0,1", make_note(1, 10, 127, true))); // Shift down
    CHECK(host.on_midi("hw:1,0,1", make_note(1, 11, 127, true))); // Play down
    host.tick(120, nullptr);

    Action a;
    CHECK(host.pop_action(a) && a.kind == Action::Kind::KnobTurn && a.index == 0 && a.delta == 5);
    CHECK(host.pop_action(a) && a.kind == Action::Kind::Press && std::strcmp(a.control, "metronome") == 0 && a.down);
    CHECK(host.pop_action(a) && a.kind == Action::Kind::Press && std::strcmp(a.control, "metronome") == 0 && !a.down);
    CHECK(host.pop_action(a) && a.kind == Action::Kind::Shift && a.down);
    CHECK(host.pop_action(a) && a.kind == Action::Kind::Press && std::strcmp(a.control, "play") == 0 && a.down);
    CHECK(!host.pop_action(a));

    // Opposite-direction encoder deltas (+2 then -2) must stay separate so consumer clamping isn't bypassed.
    CHECK(host.on_midi("hw:1,0,1", make_cc(1, 70, 2)));
    CHECK(host.on_midi("hw:1,0,1", make_cc(1, 70, 126)));
    host.tick(130, nullptr);
    CHECK(host.pop_action(a) && a.kind == Action::Kind::KnobTurn && a.delta == 2);
    CHECK(host.pop_action(a) && a.kind == Action::Kind::KnobTurn && a.delta == -2);
    CHECK(!host.pop_action(a));

    // Inbound queue overflow must preserve release edges (Shift is already down from above; release + >256 turns).
    CHECK(host.on_midi("hw:1,0,1", make_note(1, 10, 0, false))); // release
    for (int i = 0; i < 270; ++i) CHECK(host.on_midi("hw:1,0,1", make_cc(1, 70, 1)));
    host.tick(140, nullptr);
    bool saw_shift_release = false;
    while (host.pop_action(a)) {
        if (a.kind == Action::Kind::Shift && !a.down) saw_shift_release = true;
    }
    CHECK(saw_shift_release);
    // Re-press Shift so the directory-unmount check below tests held-control release on shutdown.
    CHECK(host.on_midi("hw:1,0,1", make_note(1, 10, 127, true)));
    host.tick(145, nullptr);
    CHECK(host.pop_action(a) && a.kind == Action::Kind::Shift && a.down);

    // Card Access unmount (dir -> "") must tear down active controllers & release held controls.
    host.set_controllers_dir("");
    CHECK(host.active_count() == 0);
    bool got_shift_up = false, got_play_up = false;
    while (host.pop_action(a)) {
        if (a.kind == Action::Kind::Shift && !a.down) got_shift_up = true;
        if (a.kind == Action::Kind::Press && std::strcmp(a.control, "play") == 0 && !a.down) got_play_up = true;
    }
    CHECK(got_shift_up && got_play_up);

    // Returning from Card Access must cleanly reload and reactivate.
    host.set_controllers_dir(cdir.string());
    host.update_ports(ports, 200);
    CHECK(host.active_count() == 1);

    // Queued packets from before a directory switch must be discarded cleanly.
    CHECK(host.on_midi("hw:1,0,1", make_cc(1, 70, 3)));
    host.set_controllers_dir("");
    host.set_controllers_dir(cdir.string());
    host.update_ports(ports, 210);
    host.tick(215, nullptr);
    CHECK(!host.pop_action(a));

    // Unplugging must deactivate cleanly.
    host.update_ports({}, 250);
    CHECK(host.active_count() == 0);
}

static void test_native_so_driver(const fs::path& tmp, const fs::path& good_so, const fs::path& bad_so) {
    const fs::path cdir = tmp / "controllers_native";
    const fs::path stage = tmp / "staging";
    const fs::path good_dir = cdir / "good";
    const fs::path bad_dir = cdir / "bad";
    fs::create_directories(good_dir);
    fs::create_directories(bad_dir);
    fs::copy_file(good_so, good_dir / "driver.so", fs::copy_options::overwrite_existing);
    fs::copy_file(bad_so, bad_dir / "bad.so", fs::copy_options::overwrite_existing);

    {
        std::ofstream f(good_dir / "controller.yaml");
        f << "api_version: 1\nid: good-drv\ndriver: driver.so\n"
             "ports:\n  daw:\n    match: [Good DAW]\n    consume: true\n";
    }
    {
        std::ofstream f(bad_dir / "controller.yaml");
        f << "api_version: 1\nid: bad-drv\ndriver: bad.so\n"
             "ports:\n  daw:\n    match: [Bad DAW]\n    consume: true\n";
    }

    ControllerHost host;
    host.set_staging_dir(stage.string());
    host.set_controllers_dir(cdir.string());
    CHECK(host.config_count() == 2);

    std::vector<PortInfo> ports = {
        {"hw:2,0,0", "Good", "Good DAW", "usb", true, true, false},
        {"hw:3,0,0", "Bad", "Bad DAW", "usb", true, true, false},
    };
    host.update_ports(ports, 1000);
    // Good driver loads; bad-ABI driver is rejected & blacklisted.
    CHECK(host.active_count() == 1);

    // Verify on_connect SysEx (f0 7d 01 f7) arrived in outbound queue.
    OutboundMidi out;
    CHECK(host.pop_outbound(out));
    CHECK(std::string(out.address) == "hw:2,0,0" && out.packet.size == 4 && out.packet.bytes[2] == 0x01);

    // Verify bad-ABI fault notice was posted.
    Notice note;
    CHECK(host.pop_notice(note) && std::strstr(note.text, "bad-drv") != nullptr);

    // Send CC 20 (+4) and Note 60 (Shift down) on Good DAW; push state update.
    CHECK(host.on_midi("hw:2,0,0", make_cc(1, 20, 4)));
    CHECK(host.on_midi("hw:2,0,0", make_note(1, 60, 127, true)));
    HostState st;
    st.track_index = 3;
    st.track_name = "Bass";
    host.tick(1050, &st);

    // Verify driver emitted KnobTurn(index=3, delta=4) and Shift(down=true).
    Action a;
    CHECK(host.pop_action(a) && a.kind == Action::Kind::KnobTurn && a.index == 3 && a.delta == 4);
    CHECK(host.pop_action(a) && a.kind == Action::Kind::Shift && a.down);

    // Verify driver emitted ACK SysEx (f0 7d 02 04 f7) and state LED CC (b0 50 03).
    CHECK(host.pop_outbound(out) && out.packet.size == 5 && out.packet.bytes[2] == 0x02 && out.packet.bytes[3] == 4);
    CHECK(host.pop_outbound(out) && out.packet.size == 3 && out.packet.bytes[1] == 0x50 && out.packet.bytes[2] == 3);

    // Shutdown must call on_disconnect (f0 7d 00 f7), release held Shift, and clean up staged .so.
    host.shutdown();
    CHECK(host.active_count() == 0);
    CHECK(host.pop_outbound(out) && out.packet.size == 4 && out.packet.bytes[2] == 0x00);
    CHECK(host.pop_action(a) && a.kind == Action::Kind::Shift && !a.down);
    CHECK(fs::is_empty(stage));
}

static void test_host_resilience_and_staging_cleanup(const char* tmp_dir) {
    const fs::path root(tmp_dir);
    const fs::path cdir = root / "resilience_controllers";
    const fs::path stage = root / "resilience_stage";
    fs::remove_all(cdir);
    fs::remove_all(stage);
    fs::create_directories(cdir / "fallback-first");
    fs::create_directories(cdir / "ctrl-b");
    fs::create_directories(cdir / "bad-stage");
    fs::create_directories(stage);

    // 1. Two-pass match_ports(): fallback_index role listed before explicit match role still resolves same card.
    {
        std::ofstream f(cdir / "fallback-first" / "controller.yaml");
        f << "api_version: 1\nid: fallback-first\n"
             "ports:\n"
             "  daw:\n    match: [MissingSub]\n    fallback_index: 1\n    consume: true\n"
             "  keys:\n    match: [CardA Keys]\n"
             "mappings:\n"
             "  - trigger: cc\n    role: daw\n    number: 64\n    action: shift\n";
    }
    {
        std::ofstream f(cdir / "ctrl-b" / "controller.yaml");
        f << "api_version: 1\nid: ctrl-b\n"
             "ports:\n"
             "  keys:\n    match: [Ctrl B]\n    consume: true\n"
             "mappings:\n"
             "  - trigger: cc\n    role: keys\n    number: 20\n    action: knob_set\n    index: 0\n";
    }
    {
        std::ofstream f(cdir / "bad-stage" / "controller.yaml");
        f << "api_version: 1\nid: bad-stage\ndriver: broken.so\n"
             "ports:\n"
             "  daw:\n    match: [Broken]\n";
    }
    {
        std::ofstream f(cdir / "bad-stage" / "broken.so", std::ios::binary);
        f << "not-an-elf";
    }

    ControllerHost host;
    host.set_staging_dir(stage.string());
    host.set_controllers_dir(cdir.string());
    CHECK(host.config_count() == 3);

    const PortInfo card_a_keys {"hw:1,0,0", "CardA", "CardA Keys", "usb", true, true, false};
    const PortInfo card_a_daw  {"hw:1,0,1", "CardA", "CardA MIDI 2", "usb", true, true, false};
    const PortInfo card_b_keys {"hw:2,0,0", "CardB", "Ctrl B", "usb", true, true, false};
    const PortInfo broken_port {"hw:4,0,0", "BrokenCard", "Broken", "usb", true, true, false};

    // Pass 1 matches CardA Keys -> matched_card="CardA", then Pass 2 accepts fallback_index=1 (CardA MIDI 2).
    host.update_ports({card_a_keys, card_a_daw}, 100);
    CHECK(host.active_count() == 1);

    // Per-controller port_gen preservation: connecting & disconnecting Ctrl B preserves queued Ctrl A MIDI.
    CHECK(host.on_midi("hw:1,0,1", make_cc(1, 64, 127)));
    host.update_ports({card_a_keys, card_a_daw, card_b_keys}, 110);
    CHECK(host.active_count() == 2);
    host.update_ports({card_a_keys, card_a_daw}, 120);
    CHECK(host.active_count() == 1);
    host.tick(130, nullptr);
    Action a;
    CHECK(host.pop_action(a) && a.kind == Action::Kind::Shift && a.down);

    // CC < 64 release-edge preservation when inbound_ (256 slots) overflows on mapped button CC 64.
    for (int i = 0; i < 256; ++i) {
        CHECK(host.on_midi("hw:1,0,1", make_cc(1, 64, 100)));
    }
    CHECK(host.on_midi("hw:1,0,1", make_cc(1, 64, 1)));
    host.tick(140, nullptr);
    bool saw_shift_release = false;
    while (host.pop_action(a)) {
        if (a.kind == Action::Kind::Shift && !a.down) saw_shift_release = true;
    }
    CHECK(saw_shift_release);

    // Always-on action release dedup: 1 Shift + 127 duplicate Play + 1 Metronome all survive intact.
    {
        Action rel_shift;
        rel_shift.kind = Action::Kind::Shift;
        rel_shift.down = false;
        rel_shift.source_id = 42;
        CHECK(host.enqueue_action(rel_shift));
        for (int i = 0; i < 127; ++i) {
            Action rel_play;
            rel_play.kind = Action::Kind::Press;
            rel_play.down = false;
            rel_play.source_id = 42;
            std::snprintf(rel_play.control, sizeof(rel_play.control), "play");
            CHECK(host.enqueue_action(rel_play));
        }
        Action rel_metro;
        rel_metro.kind = Action::Kind::Press;
        rel_metro.down = false;
        rel_metro.source_id = 42;
        std::snprintf(rel_metro.control, sizeof(rel_metro.control), "metronome");
        CHECK(host.enqueue_action(rel_metro));

        bool got_shift = false, got_play = false, got_metro = false;
        while (host.pop_action(a)) {
            if (a.kind == Action::Kind::Shift && !a.down) got_shift = true;
            if (a.kind == Action::Kind::Press && !a.down && std::string(a.control) == "play") got_play = true;
            if (a.kind == Action::Kind::Press && !a.down && std::string(a.control) == "metronome") got_metro = true;
        }
        CHECK(got_shift && got_play && got_metro);

        // Intervening press stops dedup: Shift-up -> Shift-down -> Shift-up preserves all 3 edges in order.
        Action su; su.kind = Action::Kind::Shift; su.down = false; su.source_id = 42;
        Action sd; sd.kind = Action::Kind::Shift; sd.down = true; sd.source_id = 42;
        CHECK(host.enqueue_action(su));
        CHECK(host.enqueue_action(sd));
        CHECK(host.enqueue_action(su));
        CHECK(host.pop_action(a) && a.kind == Action::Kind::Shift && !a.down);
        CHECK(host.pop_action(a) && a.kind == Action::Kind::Shift && a.down);
        CHECK(host.pop_action(a) && a.kind == Action::Kind::Shift && !a.down);
        CHECK(!host.pop_action(a));
    }

    // actions_ overflow with 128 genuinely distinct releases preserves slot 0 and schedules ReleaseAll recovery.
    {
        Action rel_shift;
        rel_shift.kind = Action::Kind::Shift;
        rel_shift.down = false;
        rel_shift.source_id = 42;
        CHECK(host.enqueue_action(rel_shift));
        for (int i = 1; i < 128; ++i) {
            Action rel_press;
            rel_press.kind = Action::Kind::Press;
            rel_press.down = false;
            rel_press.source_id = uint32_t(100 + i);
            std::snprintf(rel_press.control, sizeof(rel_press.control), "play");
            CHECK(host.enqueue_action(rel_press));
        }
        // Non-release action cannot displace a queue full of distinct releases.
        Action wheel;
        wheel.kind = Action::Kind::Wheel;
        wheel.delta = 1;
        CHECK(!host.enqueue_action(wheel));
        // 129th distinct release must NOT evict slot 0; it arms ReleaseAll recovery after draining.
        Action rel_extra;
        rel_extra.kind = Action::Kind::Press;
        rel_extra.down = false;
        rel_extra.source_id = 999;
        std::snprintf(rel_extra.control, sizeof(rel_extra.control), "metronome");
        CHECK(host.enqueue_action(rel_extra));

        int popped = 0;
        bool first_was_shift = false;
        bool saw_release_all = false;
        while (host.pop_action(a)) {
            if (popped == 0 && a.kind == Action::Kind::Shift && !a.down && a.source_id == 42) first_was_shift = true;
            if (a.kind == Action::Kind::ReleaseAll) saw_release_all = true;
            ++popped;
        }
        CHECK(first_was_shift && saw_release_all && popped == 129);
    }

    // Always-on inbound release dedup + 256-distinct inbound overflow recovery while Shift is held.
    {
        // Hold Shift via inbound MIDI first.
        CHECK(host.on_midi("hw:1,0,1", make_cc(1, 64, 127)));
        host.tick(142, nullptr);
        CHECK(host.pop_action(a) && a.kind == Action::Kind::Shift && a.down);

        // 1 button-CC release + 255 duplicates + 1 distinct Note-Off must fit cleanly via dedup on push.
        CHECK(host.on_midi("hw:1,0,1", make_cc(1, 64, 0)));
        for (int i = 0; i < 255; ++i) {
            CHECK(host.on_midi("hw:1,0,1", make_cc(1, 64, 1)));
        }
        CHECK(host.on_midi("hw:1,0,1", make_note(1, 60, 0, false)));
        host.tick(143, nullptr);
        bool saw_cc_rel = false;
        while (host.pop_action(a)) {
            if (a.kind == Action::Kind::Shift && !a.down) saw_cc_rel = true;
        }
        CHECK(saw_cc_rel);

        // Intervening press stops inbound release dedup: CC64=0 -> CC64=127 -> CC64=0 preserves all 3 edges.
        CHECK(host.on_midi("hw:1,0,1", make_cc(1, 64, 127)));
        host.tick(143, nullptr);
        CHECK(host.pop_action(a) && a.kind == Action::Kind::Shift && a.down);
        CHECK(host.on_midi("hw:1,0,1", make_cc(1, 64, 0)));
        CHECK(host.on_midi("hw:1,0,1", make_cc(1, 64, 127)));
        CHECK(host.on_midi("hw:1,0,1", make_cc(1, 64, 0)));
        host.tick(144, nullptr);
        CHECK(host.pop_action(a) && a.kind == Action::Kind::Shift && !a.down);
        CHECK(host.pop_action(a) && a.kind == Action::Kind::Shift && a.down);
        CHECK(host.pop_action(a) && a.kind == Action::Kind::Shift && !a.down);
        CHECK(!host.pop_action(a));

        // Hold Shift again, then fill all 256 inbound slots with distinct Note-Off releases + 257th distinct release.
        CHECK(host.on_midi("hw:1,0,1", make_cc(1, 64, 127)));
        host.tick(144, nullptr);
        CHECK(host.pop_action(a) && a.kind == Action::Kind::Shift && a.down);
        for (int i = 0; i < 256; ++i) {
            CHECK(host.on_midi("hw:1,0,1", make_note(uint8_t(1 + (i / 128)), uint8_t(i % 128), 0, false)));
        }
        CHECK(host.on_midi("hw:1,0,1", make_note(3, 10, 0, false)));
        host.tick(145, nullptr);
        bool recovered_shift = false;
        while (host.pop_action(a)) {
            if (a.kind == Action::Kind::Shift && !a.down && a.cleanup_only) recovered_shift = true;
        }
        CHECK(recovered_shift);
    }

    // Shared-port regression: activating a second controller on the SAME input port preserves active holds & releases.
    {
        const fs::path cdir_shared = root / "shared_port_aux";
        fs::remove_all(cdir_shared);
        fs::create_directories(cdir_shared / "shared-a");
        fs::create_directories(cdir_shared / "shared-b");
        {
            std::ofstream f(cdir_shared / "shared-a" / "controller.yaml");
            f << "api_version: 1\nid: shared-a\n"
                 "ports:\n  daw:\n    match: [SharedPort]\n    consume: true\n"
                 "mappings:\n  - trigger: cc\n    role: daw\n    number: 64\n    action: shift\n";
        }
        {
            std::ofstream f(cdir_shared / "shared-b" / "controller.yaml");
            f << "api_version: 1\nid: shared-b\n"
                 "ports:\n  daw:\n    match: [SharedPort]\n    consume: true\n"
                 "  aux:\n    match: [AuxPort]\n"
                 "mappings:\n  - trigger: cc\n    role: daw\n    number: 20\n    action: knob_set\n    index: 0\n";
        }
        const PortInfo shared_port {"hw:9,0,0", "SharedCard", "SharedPort", "usb", true, true, false};
        const PortInfo aux_port    {"hw:9,0,1", "SharedCard", "AuxPort", "usb", true, true, false};

        ControllerHost shost;
        shost.set_controllers_dir(cdir_shared.string());
        // Step 1: only shared-a is active on hw:9,0,0.
        shost.update_ports({shared_port}, 1000);
        CHECK(shost.active_count() == 1);
        CHECK(shost.on_midi("hw:9,0,0", make_cc(1, 64, 127)));
        shost.tick(1010, nullptr);
        Action sa;
        CHECK(shost.pop_action(sa) && sa.kind == Action::Kind::Shift && sa.down);
        const uint32_t a_source = sa.source_id;

        // Pre-B packet queued before shared-b activates (B must ignore it).
        CHECK(shost.on_midi("hw:9,0,0", make_cc(1, 20, 77)));

        // Step 2: AuxPort appears so shared-b activates on the SAME hw:9,0,0 port.
        shost.update_ports({shared_port, aux_port}, 1020);
        CHECK(shost.active_count() == 2);

        // Step 3: Shift-up arrives with B's bumped generation -> A must still receive Shift-up!
        CHECK(shost.on_midi("hw:9,0,0", make_cc(1, 64, 0)));
        shost.tick(1030, nullptr);
        bool a_released = false;
        bool b_saw_pre_activation_cc = false;
        while (shost.pop_action(sa)) {
            if (sa.kind == Action::Kind::Shift && !sa.down && sa.source_id == a_source) a_released = true;
            if (sa.kind == Action::Kind::KnobSet) b_saw_pre_activation_cc = true;
        }
        CHECK(a_released && !b_saw_pre_activation_cc);
        shost.shutdown();
    }

    // Shared-port regression + rel_bin_offset val=0 encoder preservation + failed create() leak guard.
    {
        const fs::path cdir_enc = root / "encoder_wheel_ctrl";
        fs::remove_all(cdir_enc);
        fs::create_directories(cdir_enc / "wheel-enc");
        {
            std::ofstream f(cdir_enc / "wheel-enc" / "controller.yaml");
            f << "api_version: 1\nid: wheel-enc\n"
                 "ports:\n  daw:\n    match: [WheelDev]\n    consume: true\n"
                 "mappings:\n"
                 "  - trigger: cc\n    role: daw\n    number: 21\n    action: wheel\n    mode: rel_bin_offset\n";
        }
        ControllerHost ehost;
        ehost.set_controllers_dir(cdir_enc.string());
        const PortInfo wport {"hw:10,0,0", "WheelCard", "WheelDev", "usb", true, true, false};
        ehost.update_ports({wport}, 2000);
        CHECK(ehost.active_count() == 1);
        // Two consecutive CC 21 val=0 (-64 in rel_bin_offset) packets must NOT be deduplicated as button releases.
        CHECK(ehost.on_midi("hw:10,0,0", make_cc(1, 21, 0)));
        CHECK(ehost.on_midi("hw:10,0,0", make_cc(1, 21, 0)));
        ehost.tick(2010, nullptr);
        Action wa;
        CHECK(ehost.pop_action(wa) && wa.kind == Action::Kind::Wheel && wa.delta == -64);
        CHECK(ehost.pop_action(wa) && wa.kind == Action::Kind::Wheel && wa.delta == -64);
        CHECK(!ehost.pop_action(wa));
        ehost.shutdown();
    }

    // Staging failure / bad ELF cleanup leaves staging directory empty (and chmod 000 copy failure for non-root).
    host.update_ports({card_a_keys, card_a_daw, broken_port}, 150);
    CHECK(fs::is_empty(stage));
    if (geteuid() != 0) {
        host.update_ports({card_a_keys, card_a_daw}, 160);
        const fs::path broken_so = cdir / "bad-stage" / "broken.so";
        fs::permissions(broken_so, fs::perms::none);
        host.update_ports({card_a_keys, card_a_daw, broken_port}, 170);
        CHECK(fs::is_empty(stage));
        fs::permissions(broken_so, fs::perms::owner_read | fs::perms::owner_write);
    }

    host.shutdown();
}

static void test_failed_create_does_not_leak_midi(const char* tmp_dir, const char* null_create_so) {
    const fs::path root(tmp_dir);
    const fs::path cdir = root / "null_create_controllers";
    const fs::path stage = root / "null_create_stage";
    fs::remove_all(cdir);
    fs::remove_all(stage);
    fs::create_directories(cdir / "null-drv");
    fs::create_directories(stage);
    fs::copy_file(null_create_so, cdir / "null-drv" / "null.so", fs::copy_options::overwrite_existing);
    {
        std::ofstream f(cdir / "null-drv" / "controller.yaml");
        f << "api_version: 1\nid: null-drv\ndriver: null.so\n"
             "ports:\n  daw:\n    match: [NullCreate]\n    consume: true\n";
    }

    int wakes = 0;
    ControllerHost host;
    host.set_wake_callback([&]() { ++wakes; });
    host.set_staging_dir(stage.string());
    host.set_controllers_dir(cdir.string());
    const PortInfo port {"hw:11,0,0", "NullCard", "NullCreate", "usb", true, true, false};
    host.update_ports({port}, 3000);
    CHECK(host.active_count() == 0);
    // Only the failure notice may wake the host; zero outbound MIDI or actions from failed create() may appear.
    OutboundMidi out;
    Action a;
    CHECK(!host.pop_outbound(out));
    CHECK(!host.pop_action(a));
    Notice note;
    CHECK(host.pop_notice(note) && std::strstr(note.text, "null-drv") != nullptr);
    CHECK(wakes == 1);
    CHECK(fs::is_empty(stage));
    host.shutdown();
}

int main(int argc, char** argv) {
    if (argc < 4) {
        std::cerr << "usage: controllers <tmp_dir> <good_fixture.so> <bad_fixture.so> [null_create_fixture.so]\n";
        return 2;
    }
    test_claim_ledger();
    test_yaml_parser_and_decoders();
    test_declarative_host(argv[1]);
    test_native_so_driver(argv[1], argv[2], argv[3]);
    test_host_resilience_and_staging_cleanup(argv[1]);
    if (argc >= 5) test_failed_create_does_not_leak_midi(argv[1], argv[4]);
    std::cout << "controllers ok (" << g_checks << " checks)\n";
    return 0;
}
