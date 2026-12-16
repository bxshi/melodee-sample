/* SPDX-License-Identifier: AGPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 *
 * A stand-in Schwung MIDI effect for the tests: Schwung's midi_fx v1 API as a
 * module built against its midi_fx_api_v1.h presents it, and an arpeggiator
 * just big enough to see the host's calls arrive. It holds the keys it is
 * given; the first one with nothing sounding plays at once, then a step each
 * sixteenth plays the next key held (ascending, round again), ending the one
 * before. The steps follow the clock it is sent (0xf8, 24 a quarter: a step
 * on every sixth pulse from Start, the first one too) while the transport
 * runs; while it is stopped tick() counts them out at get_bpm(), at the rate
 * tick() is given. Stop ends the note sounding, and so does tick() once no
 * key is held. It knows nothing of All Notes Off: its keys are let go of only
 * by their own offs. "octave" (0-2) plays them that many octaves up. With
 * "stubborn" set, it sends no off at Stop, nor once no key is held: it lets
 * go of its note there and leaves it sounding, for the host to end. With "tell"
 * set, each pulse is answered with a key pressure, the pulses' count its key.
 * With "flood" set, a key answers sixteen key pressures and says it sent
 * forty, more than a call may. get_param: "held" (keys held), "clocks"
 * (pulses taken), "starts", "continues", "stops", "short" (channel messages
 * that came with fewer than three bytes), what tick() was told last ("rate",
 * "frames") and what the host said then ("clock": get_clock_status(), "bpm":
 * get_bpm()). With FAKE_MIDI_FX_BARE in the environment when it is loaded,
 * its API has neither process_midi nor tick, as a module may leave them out.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint32_t api_version;
    int sample_rate;
    int frames_per_block;
    uint8_t *mapped_memory;
    int audio_out_offset;
    int audio_in_offset;
    void (*log)(const char *msg);
    int (*midi_send_internal)(const uint8_t *msg, int len);
    int (*midi_send_external)(const uint8_t *msg, int len);
    int (*get_clock_status)(void);
    void *mod_emit_value;
    void *mod_clear_source;
    void *mod_host_ctx;
    float (*get_bpm)(void);
    int (*midi_inject_to_move)(const uint8_t *msg, int len);
    int (*slot_recv_channel)(void *instance);
    double (*get_beat_position)(void);
    void *reserved[8];
} host_api_v1_t;

typedef struct {
    uint32_t api_version;
    void *(*create_instance)(const char *module_dir, const char *config_json);
    void (*destroy_instance)(void *instance);
    int (*process_midi)(void *instance, const uint8_t *in_msg, int in_len, uint8_t out_msgs[][3], int out_lens[], int max_out);
    int (*tick)(void *instance, int frames, int sample_rate, uint8_t out_msgs[][3], int out_lens[], int max_out);
    void (*set_param)(void *instance, const char *key, const char *val);
    int (*get_param)(void *instance, const char *key, char *buf, int buf_len);
} midi_fx_api_v1_t;

static const host_api_v1_t *host;

typedef struct {
    uint8_t held[16];
    int held_count, next, sounding, sounding_channel, channel, octave, flood, stubborn, tell;
    int running, pulses, clocks, starts, continues, stops, shorter;
    double samples;
    int rate, frames, clock;
    float bpm;
} arp_t;

static void *create(const char *dir, const char *config) {
    (void)dir; (void)config;
    arp_t *arp = calloc(1, sizeof *arp);
    if (arp) arp->sounding = -1;
    return arp;
}
static void destroy(void *instance) { free(instance); }

static int put(uint8_t out[][3], int lens[], int n, int max, uint8_t status, int key, int velocity) {
    if (n >= max) return n;
    out[n][0] = status; out[n][1] = (uint8_t)key; out[n][2] = (uint8_t)velocity;
    lens[n] = 3;
    return n + 1;
}
static int end_sounding(arp_t *arp, uint8_t out[][3], int lens[], int n, int max) {
    if (arp->sounding < 0) return n;
    n = put(out, lens, n, max, (uint8_t)(0x80 | arp->sounding_channel), arp->sounding, 0);
    arp->sounding = -1;
    return n;
}
/* Stop, or no key held: its note ended, or with "stubborn" left sounding. */
static int let_go(arp_t *arp, uint8_t out[][3], int lens[], int max) {
    if (!arp->stubborn) return end_sounding(arp, out, lens, 0, max);
    arp->sounding = -1;
    return 0;
}
static int play(arp_t *arp, int index, uint8_t out[][3], int lens[], int n, int max) {
    arp->sounding = arp->held[index] + 12 * arp->octave;
    arp->sounding_channel = arp->channel;
    arp->next = index + 1;
    return put(out, lens, n, max, (uint8_t)(0x90 | arp->channel), arp->sounding, 100);
}
static int step(arp_t *arp, uint8_t out[][3], int lens[], int max) {
    int n = end_sounding(arp, out, lens, 0, max);
    if (arp->held_count) n = play(arp, arp->next % arp->held_count, out, lens, n, max);
    return n;
}

static int process_midi(void *instance, const uint8_t *in, int len, uint8_t out[][3], int lens[], int max) {
    arp_t *arp = instance;
    if (len < 1) return 0;
    switch (in[0]) {
    case 0xf8: {
        const int told = arp->tell ? put(out, lens, 0, max, 0xa0, arp->clocks & 127, 0) : 0;
        arp->clocks++;
        if (!arp->running || arp->pulses++ % 6) return told;
        return told + step(arp, out + told, lens + told, max - told);
    }
    case 0xfa: arp->running = 1; arp->pulses = 0; arp->starts++; return 0;
    case 0xfb: arp->running = 1; arp->continues++; return 0;
    case 0xfc: arp->running = 0; arp->stops++; return let_go(arp, out, lens, max);
    }
    if (in[0] >= 0x80 && in[0] < 0xf0 && len < 3) arp->shorter++;
    const int kind = in[0] & 0xf0;
    if (len < 3 || (kind != 0x80 && kind != 0x90)) return 0;
    const int key = in[1];
    int at = 0;
    while (at < arp->held_count && arp->held[at] < key) at++;
    const int there = at < arp->held_count && arp->held[at] == key;
    if (kind == 0x90 && in[2]) {
        if (!there && arp->held_count < 16) {
            memmove(arp->held + at + 1, arp->held + at, (size_t)(arp->held_count - at));
            arp->held[at] = (uint8_t)key;
            arp->held_count++;
        }
        arp->channel = in[0] & 0x0f;
        if (arp->flood) {
            for (int n = 0; n < max; ++n) put(out, lens, n, max, (uint8_t)(0xa0 | arp->channel), key, n);
            return 40;
        }
        if (arp->sounding >= 0) return 0;
        arp->samples = 0;
        return play(arp, at, out, lens, 0, max);
    }
    if (there) {
        memmove(arp->held + at, arp->held + at + 1, (size_t)(arp->held_count - at - 1));
        arp->held_count--;
    }
    return 0;
}

static int tick(void *instance, int frames, int sample_rate, uint8_t out[][3], int lens[], int max) {
    arp_t *arp = instance;
    arp->frames = frames;
    arp->rate = sample_rate;
    arp->clock = host && host->get_clock_status ? host->get_clock_status() : -1;
    arp->bpm = host && host->get_bpm ? host->get_bpm() : -1.0f;
    if (!arp->held_count) return let_go(arp, out, lens, max);
    if (arp->running || arp->bpm <= 0) return 0;
    arp->samples += frames;
    const double sixteenth = sample_rate * 60.0 / arp->bpm / 4;
    if (arp->samples < sixteenth) return 0;
    arp->samples -= sixteenth;
    return step(arp, out, lens, max);
}

static void set_param(void *instance, const char *key, const char *val) {
    arp_t *arp = instance;
    if (!strcmp(key, "octave")) arp->octave = atoi(val) < 0 ? 0 : atoi(val) > 2 ? 2 : atoi(val);
    if (!strcmp(key, "flood")) arp->flood = atoi(val);
    if (!strcmp(key, "stubborn")) arp->stubborn = atoi(val) != 0;
    if (!strcmp(key, "tell")) arp->tell = atoi(val) != 0;
}
static int get_param(void *instance, const char *key, char *buf, int len) {
    arp_t *arp = instance;
    const struct { const char *key; int value; } numbers[] = {
        {"octave", arp->octave}, {"flood", arp->flood}, {"stubborn", arp->stubborn}, {"tell", arp->tell},
        {"held", arp->held_count}, {"clocks", arp->clocks}, {"starts", arp->starts}, {"continues", arp->continues},
        {"stops", arp->stops}, {"short", arp->shorter}, {"rate", arp->rate}, {"frames", arp->frames}, {"clock", arp->clock},
    };
    for (size_t n = 0; n < sizeof numbers / sizeof numbers[0]; ++n)
        if (!strcmp(key, numbers[n].key)) return snprintf(buf, (size_t)len, "%d", numbers[n].value);
    if (!strcmp(key, "bpm")) return snprintf(buf, (size_t)len, "%g", arp->bpm);
    return -1;
}

static midi_fx_api_v1_t api = {1, create, destroy, process_midi, tick, set_param, get_param};

midi_fx_api_v1_t *move_midi_fx_init(const host_api_v1_t *given) {
    const int bare = getenv("FAKE_MIDI_FX_BARE") != NULL;
    host = given;
    api.process_midi = bare ? NULL : process_midi;
    api.tick = bare ? NULL : tick;
    return &api;
}
