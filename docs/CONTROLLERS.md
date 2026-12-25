# External MIDI Controllers (`Melodee/Controllers/`)

Melodee supports external USB and BLE MIDI controllers via drop-in folders under `<SD>/Melodee/Controllers/<name>/` that survive `sd-update.sh` upgrades.

Two layers are supported (no JavaScript):
1. **Declarative INI maps (`controller.ini`)** — zero code; maps CCs, notes, and relative/absolute encoders to safe Melodee actions.
2. **Optional native C ABI drivers (`driver = <name>.so`)** — for controllers that need bidirectional OLED displays, SysEx handshakes, or custom pad LED feedback.

## Folder Layout

```text
<SD>/Melodee/Controllers/
  my-controller/
    controller.ini
    driver.so          # optional (ARM64 Linux shared library)
```

## `controller.ini` Schema

```ini
[controller]
api_version = 1
id = my-controller
name = My Controller
# Optional native driver filename (must stay inside this folder, no path separators):
# driver = driver.so

[port.daw]
match = My Controller DAW, DAW
fallback_index = 1
consume = 1

[port.midi]
match = My Controller MIDI
fallback_index = 0
consume = 0

[cc.daw.any.70]
action = knob_turn
index = 0
mode = rel_twos

[cc.daw.any.74]
action = knob_set
index = 1
mode = abs

[note.daw.1.94]
action = press
control = play
```

### Sections & Keys
- `[controller]`: `api_version = 1` (required), `id` (`[A-Za-z0-9_-]`, 1–64 chars), `name`, optional `driver = <file>.so`.
- `[port.<role>]`:
  - `match`: comma-separated case-insensitive substrings matched against ALSA port name, card, or driver (excluding the internal surface).
  - `fallback_index`: optional 0-based fallback index among non-surface ports (applies only when `match` is empty or within the same USB card matched by another role).
  - `consume`: `1` claims inbound packets exclusively for the controller (never double-triggering `MidiIo`, while preserving per-port/per-channel Note-Off, All-Notes-Off, and Thru cleanup); `0` observes packets without blocking normal performance input.
- `[cc.<role>.<channel|any>.<0..127>]` and `[note.<role>.<channel|any>.<0..127>]`:
  - `action`: `knob_turn`, `knob_set`, `wheel`, `shift`, `press` (`knob_turn` requires a relative `mode`).
  - `index`: 0-based encoder index (`K1..KN`; indices past the visible slot count stay unmapped).
  - `mode`: `abs`, `rel_twos` (1..63 = +v, 65..127 = v-128), `rel_signbit` (bit 6 sign, bits 0..5 magnitude), `rel_bin_offset` (v - 64).
  - `layer`: `default` or `mixer`.
  - `fine`: `0|1` (fine edit for `knob_turn`).
  - `shift`: `0|1` (for `wheel`).
  - `control`: allowlisted non-privileged control (`play`, `play_continue`, `stop`, `record`, `sample_record`, `overdub`, `quantize`, `rec_quantize`, `capture`, `metronome`, `loop`, `tap_tempo`, `bank_next`, `undo`, `redo`, `panic`, `back`, `wheel_push`, `minus`, `plus`).

## UI Feedback & Safety Boundary
- **Off-strip header feedback (matching Melodee's fader):** Adjusting a parameter currently shown on `K1–K3` highlights its K card directly. Adjusting an off-strip parameter (e.g., Shift-row without holding Shift, `K4..KN` on Plugin Edit, or Track Volume) flashes `[K#] PARAM  VALUE` + a 2 px gauge in the header for 1500 ms.
- **Privileged pages blocked:** External controllers cannot mutate `Settings`, `System`, `MidiConfig`, `CardAccess`, `UsbDevice`, `Network`, `Name`, `Exit`, or confirmation dialogs.
- **Low-overhead MIDI path:** All INI parsing, `.so` loading, and callbacks run strictly on the non-RT service thread. The MIDI thread only touches fixed-capacity POD ring buffers with zero heap allocation and short bounded locks.

## Native C ABI (`src/melodee/controllers/controller_abi.h`)

Because the MPC Sample SD card is mounted `noexec`, Melodee copies `<driver>.so` into a private `0700` directory (`/run/melodee-controllers-<uid>/`, falling back to `/tmp/melodee-controllers-<uid>/`) before calling `dlopen(..., RTLD_NOW | RTLD_LOCAL)`. All `MelodeeControllerDriverV1` callbacks run on the service thread; drivers must invoke `MelodeeControllerHostV1` functions synchronously from inside those callbacks (never from background threads).

Export a single C symbol:

```c
#include "melodee/controllers/controller_abi.h"

static void* my_create(const MelodeeControllerHostV1* host) { return (void*)host; }
static void my_destroy(void* inst) { (void)inst; }
static void my_connect(void* inst) {
    const MelodeeControllerHostV1* host = (const MelodeeControllerHostV1*)inst;
    const uint8_t sysex[] = {0xf0, 0x7e, 0x7f, 0x06, 0x01, 0xf7};
    host->send_midi(host->ctx, "daw", sysex, sizeof(sysex));
}

static const MelodeeControllerDriverV1 kDriver = {
    MELODEE_CONTROLLER_ABI_VERSION, "my-driver",
    my_create, my_destroy, my_connect, NULL, NULL, NULL, NULL
};

const MelodeeControllerDriverV1* melodee_controller_driver_v1(void) { return &kDriver; }
```

Cross-compile for MPC Sample (ARM64 Debian Bookworm):

```bash
aarch64-linux-gnu-gcc -O2 -shared -fPIC -Isrc driver.c -o driver.so
```
