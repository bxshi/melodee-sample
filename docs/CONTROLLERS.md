# External MIDI controller plug-ins

Melodee can load user-installed JavaScript drivers for external USB MIDI
controllers from the SD card, using the QuickJS runtime already built into the
binary. A driver claims a controller's DAW or control ports, translates its
knobs, encoders, wheel and transport buttons into Melodee actions, and sends
MIDI or SysEx back for displays and LEDs.

## Where Melodee looks

Melodee scans the SD card at:

```text
<SD>/Melodee/Controllers/<folder>/
    controller.json
    driver.js
```

Folders are read in name order when the card is mounted (adding or editing a
driver on the card takes effect after remounting the card or restarting
Melodee). Because everything
lives under `Melodee/`, controller drivers survive Melodee updates untouched.
Direct USB controllers on the MPC Sample require **Settings > SYSTEM > USB
host** (`On`) with a powered USB hub.

## Manifest (`controller.json`)

```json
{
  "api_version": 1,
  "id": "my-controller",
  "name": "My Controller",
  "entry": "driver.js",
  "ports": {
    "midi":    { "match": ["My Controller", "MIDI"], "fallback_index": 0 },
    "daw":     { "match": ["My Controller", "DAW"],  "fallback_index": 1 }
  },
  "consume_ports": ["daw"],
  "config": {}
}
```

- `api_version`: integer, must be `1`.
- `id`: unique controller identifier.
- `name`: human-readable name (defaults to `id`).
- `entry`: relative script path inside the folder (defaults to `"driver.js"`;
  paths containing `..` or a leading `/` are rejected).
- `ports`: maps role names to ALSA port match rules. A rule matches the first
  non-surface port whose name (or `card + " " + name`) contains all `match`
  substrings case-insensitively (pass 1). Roles still unmatched after pass 1
  may use `fallback_index >= 0` to pick the Nth port matching `match[0]`,
  skipping addresses already matched in the same direction by another role.
- `consume_ports`: role names whose inbound MIDI packets are routed only to
  the controller driver and dropped from `MidiIo::receive()`. Leave musical
  input roles (such as `"midi"`) out of `consume_ports` so notes and pads reach
  Melodee directly with zero added latency while mirrored control ports never
  double-trigger notes. If a shared input address belongs to both a consumed
  role and an unconsumed role, it stays unconsumed so direct input is never
  silenced.
- `config`: arbitrary JSON object exposed to the script as `host.config`.

## Threading and real-time safety

QuickJS never runs on the audio thread or the real-time MIDI thread:

- The MIDI thread only checks whether an inbound port address is claimed
  (`consume_ports`) or listened to via `onMidi`, copies watched packets into a
  fixed-capacity ring buffer with zero heap allocations, and drains outbound
  MIDI packets, shell actions (capped per pass with `KnobTurn` coalescing and
  protected `down: false` release edges) and header notices produced by scripts.
- The service thread scans `Melodee/Controllers/`, reconciles hotplugged ports,
  drains inbound MIDI into `onMidi`, runs interval timers, and pushes state
  diffs to `onState`. Each driver runs in an isolated QuickJS runtime with an
  8 MB memory cap, a 50 ms per-call execution deadline, a shared 100 ms startup
  budget (with bounded staging matching the output rings), and a 60 ms per-tick
  total budget (deferring excess inbound packets to the next tick). Uncaught JS
  exceptions are logged without crashing Melodee.
- If a driver exceeds the 50 ms per-call deadline, it is marked faulted: held
  `shift` and `press` controls are released natively, a timeout notice is
  flashed, `onDisconnect` is skipped so a hung script cannot block shutdown,
  and its `consume_ports` remain claimed until unplugged or remounted so
  mirrored control ports do not double-trigger notes. Drivers that fail during
  startup are blacklisted for their current port set instead of being retried
  on every port scan, and their staged startup emissions are discarded.

## Script API (`host`)

- `host.config`: parsed `config` object from `controller.json`.
- `host.onConnect(fn)`: called with `{ ports: { <role>: true|false, ... } }`
  when matching ports attach.
- `host.onDisconnect(fn)`: called on unplug or shutdown.
- `host.onMidi(role, fn)`: `role` is a declared port role or `"*"`; calls
  `fn(bytes, role)` where `bytes` is a `Uint8Array`.
- `host.onState(fn)`: called whenever Melodee UI state changes with:
  ```js
  {
    trackIndex, trackName, trackColor, pageName, stageName,
    bpm, playing, recording, shift, padBank, knobMode,
    knobs: [{ index, label, shortLabel, value, fill, bipolar, active }],
    mixerLevels: [0..127, ...], // 8 track levels for the active bank of 8 tracks
    touchedKnob, touchedAgeMs,
    pads: [{ index, active, populated, muted, color }]
  }
  ```
- `host.sendMidi(role, bytes)`: accepts a `Uint8Array` or `Array` of bytes
  (up to 256 bytes per `MidiPacket`) and queues it to the matched output port
  for `role`. Returns `true` when queued.
- `host.action(name, arg)`: queues a shell action:
  - `"knob_turn"`: `{ index: 0..7, delta: int, fine: bool, layer: "page"|"mixer" }`
  - `"knob_set"`: `{ index: 0..7, value: 0..127, layer: "page"|"mixer" }` (`fine` is ignored for absolute `knob_set`)
  - `"wheel"`: `{ delta: int, shift: bool }`
  - `"shift"`: `{ held: bool }`
  - `"press"`: `{ control, down: bool }` where `control` is one of:
    `wheel_push`, `minus`, `plus`, `play`, `stop`, `play_continue`, `record`,
    `sample_record`, `overdub`, `loop`, `undo`, `redo`, `quantize`,
    `rec_quantize`, `capture`, `tap_tempo`, `metronome`, `panic`, `bank_next`,
    `back`. Presses of `minus`, `plus`, and `wheel_push` are ignored while
    **Settings > SYSTEM** is open so controller scripts cannot alter USB host,
    sharing, or reset settings without local input.
- `host.setInterval(ms, fn)` -> timer id; `host.clearInterval(id)`.
- `host.notice(text)`: flashes a Melodee header notice.
- `host.nowMs()`: monotonic milliseconds.
- `host.log(msg)`: writes a diagnostic line to stderr.

## Knobs and on-screen feedback

- On standard pages, `"page"` layer maps **K1**–**K3** to the page's three
  cards, **K4**–**K6** to their Shift cards (skipped when a card has no
  distinct Shift parameter so **K4**–**K6** never duplicate **K1**–**K3**),
  **K7** to the fader job, and **K8** to selected track volume. On a kit pad's
  PLAY page (`pad_play_knobs`), all 8 knobs map directly.
- On the Plugin Edit screen, **K1**–**K6** map to the up to 6 currently
  visible parameters on the Plugin Edit screen (the active 2x3 window, which
  updates as you scroll rows/pages), while **K7** stays on the fader job and
  **K8** controls track volume.
- Turning any knob from an external controller flashes `[K#] PARAM VALUE` with
  a fill/bipolar bar in the 320x240 header for 1500 ms
  (`draw_controller_knob_header`), without altering standalone MPC behaviour.
