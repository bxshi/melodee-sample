// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MELODEE_CONTROLLER_ABI_VERSION 1u

typedef struct MelodeeControllerKnobV1 {
    int32_t index;
    const char* label;
    const char* short_label;
    const char* value;
    float fill;
    uint8_t bipolar;
    uint8_t active;
} MelodeeControllerKnobV1;

typedef struct MelodeeControllerPadV1 {
    int32_t index;
    uint8_t populated;
    uint8_t muted;
    uint8_t active;
    uint32_t color;
} MelodeeControllerPadV1;

typedef struct MelodeeControllerStateV1 {
    uint32_t struct_size;
    int32_t track_index;
    const char* track_name;
    uint32_t track_color;
    const char* page_name;
    const char* stage_name;
    double bpm;
    uint8_t playing;
    uint8_t recording;
    uint8_t shift;
    int32_t pad_bank;
    const char* knob_mode;
    MelodeeControllerKnobV1 knobs[8];
    int32_t touched_knob;
    uint32_t touched_age_ms;
    uint8_t mixer_levels[8];
    MelodeeControllerPadV1 pads[16];
} MelodeeControllerStateV1;

// Threading contract: all MelodeeControllerDriverV1 callbacks run on Melodee's
// single non-RT service thread. Drivers MUST only invoke MelodeeControllerHostV1
// functions synchronously from inside driver callbacks (never from driver-spawned
// background threads).
typedef struct MelodeeControllerHostV1 {
    uint32_t abi_version;
    void* ctx;
    int (*send_midi)(void* ctx, const char* role, const uint8_t* bytes, uint32_t size);
    int (*knob_turn)(void* ctx, int32_t index, int32_t delta, int32_t fine, const char* layer);
    int (*knob_set)(void* ctx, int32_t index, int32_t value, const char* layer);
    int (*wheel)(void* ctx, int32_t delta, int32_t shift);
    int (*shift)(void* ctx, int32_t down);
    int (*press)(void* ctx, const char* control, int32_t down);
    void (*notice)(void* ctx, const char* text);
    uint64_t (*now_ms)(void* ctx);
} MelodeeControllerHostV1;

typedef struct MelodeeControllerDriverV1 {
    uint32_t abi_version;
    const char* name;
    void* (*create)(const MelodeeControllerHostV1* host);
    void (*destroy)(void* instance);
    void (*on_connect)(void* instance);
    void (*on_disconnect)(void* instance);
    void (*on_midi)(void* instance, const char* role, const uint8_t* bytes, uint32_t size);
    void (*on_state)(void* instance, const MelodeeControllerStateV1* state);
    void (*on_tick)(void* instance, uint64_t now_ms);
} MelodeeControllerDriverV1;

typedef const MelodeeControllerDriverV1* (*MelodeeControllerEntryFn)(void);

#ifdef __cplusplus
}
#endif
