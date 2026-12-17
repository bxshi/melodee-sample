/* SPDX-License-Identifier: AGPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 *
 * A stand-in Schwung audio effect for the tests: Schwung's audio_fx v2 API
 * as a module built against its audio_fx_api_v2.h presents it, and just
 * enough of an effect to see the host's calls arrive. "gain" (0..2) scales
 * the block in place; get_param("blocks") counts the blocks processed and
 * get_param("frames") the frames of the last one. Built with
 * FAKE_ECHO_FRAMES, it adds one echo of what came in, that many frames later
 * (no feedback): a delay longer than the half second an effect was once
 * given to ring.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct host_api_v1 host_api_v1_t; /* not looked into */

typedef struct {
    uint32_t api_version;
    void *(*create_instance)(const char *module_dir, const char *config_json);
    void (*destroy_instance)(void *instance);
    void (*process_block)(void *instance, int16_t *audio_inout, int frames);
    void (*set_param)(void *instance, const char *key, const char *val);
    int (*get_param)(void *instance, const char *key, char *buf, int buf_len);
    void (*on_midi)(void *instance, const uint8_t *msg, int len, int source);
} audio_fx_api_v2_t;

typedef struct {
    float gain;
    long blocks;
    int frames;
#ifdef FAKE_ECHO_FRAMES
    int16_t line[2 * FAKE_ECHO_FRAMES]; /* what came in, FAKE_ECHO_FRAMES ago */
    long at;
#endif
} fake_fx_t;

static void *create(const char *dir, const char *config) {
    (void)dir; (void)config;
    fake_fx_t *fx = calloc(1, sizeof *fx);
    if (fx) fx->gain = 0.5f;
    return fx;
}
static void destroy(void *instance) { free(instance); }
static void process(void *instance, int16_t *audio, int frames) {
    fake_fx_t *fx = instance;
    for (int n = 0; n < 2 * frames; ++n) {
        float v = audio[n] * fx->gain;
#ifdef FAKE_ECHO_FRAMES
        int16_t *was = &fx->line[(fx->at + n) % (2 * FAKE_ECHO_FRAMES)];
        const int16_t in = audio[n];
        v += *was; /* the echo, as loud as it came */
        *was = in;
#endif
        audio[n] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
#ifdef FAKE_ECHO_FRAMES
    fx->at = (fx->at + 2 * frames) % (2 * FAKE_ECHO_FRAMES);
#endif
    fx->blocks++;
    fx->frames = frames;
}
static void set_param(void *instance, const char *key, const char *val) {
    fake_fx_t *fx = instance;
    if (!strcmp(key, "gain")) fx->gain = (float)atof(val);
}
static int get_param(void *instance, const char *key, char *buf, int len) {
    fake_fx_t *fx = instance;
    if (!strcmp(key, "gain")) return snprintf(buf, (size_t)len, "%g", fx->gain);
    if (!strcmp(key, "blocks")) return snprintf(buf, (size_t)len, "%ld", fx->blocks);
    if (!strcmp(key, "frames")) return snprintf(buf, (size_t)len, "%d", fx->frames);
    return -1;
}

static audio_fx_api_v2_t api = {2, create, destroy, process, set_param, get_param, NULL};

audio_fx_api_v2_t *move_audio_fx_init_v2(const host_api_v1_t *host) {
    (void)host;
    return &api;
}
