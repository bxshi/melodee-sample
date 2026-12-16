/* SPDX-License-Identifier: AGPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 *
 * A stand-in Schwung audio effect built against audio_fx_api_v2.h as it was
 * before on_midi: its table has six fields (48 bytes), as CloudSeed's,
 * Clap's, Filter's and others' in Schwung's catalog, and what the library
 * keeps next to it is not a function a host can call. Built (by
 * tests/test_schwung_host.py) three ways, with -fno-toplevel-reorder so the
 * word after the table is the next thing defined here:
 *   OLD_TABLE_CODE  with its symbols; the word after the table the address of
 *                   a function of its own (the worst a host can meet): called,
 *                   get_param("wrong") counts it
 *   (none)          stripped (-s); the word after the table what Clap keeps
 *                   there, a count, here never 0
 *   FULL_TABLE      stripped; the seventh field there, a real on_midi:
 *                   get_param("notes") counts the messages it was given
 * get_param("after") gives the word after the six fields, as the host reads
 * it, so the test knows the stand-in is laid out as it means to be.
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
} old_table_t;

static long wrong, notes;

static void *create(const char *dir, const char *config) {
    (void)dir; (void)config;
    return calloc(1, 1);
}
static void destroy(void *instance) { free(instance); }
static void process(void *instance, int16_t *audio, int frames) { (void)instance; (void)audio; (void)frames; }
static void set_param(void *instance, const char *key, const char *val) { (void)instance; (void)key; (void)val; }
static int get_param(void *instance, const char *key, char *buf, int len);
static void wrongly_called(void *instance, const uint8_t *msg, int len, int source) {
    (void)instance; (void)msg; (void)len; (void)source;
    wrong++;
}
static void on_midi(void *instance, const uint8_t *msg, int len, int source) {
    (void)instance; (void)msg; (void)len; (void)source;
    notes++;
}

/* The table, then the word after it: defined in this order, emitted in this order, in one section. */
#define TOGETHER __attribute__((section(".data.old_table"), aligned(8)))
static old_table_t api TOGETHER = {2, create, destroy, process, set_param, get_param};
#if defined(OLD_TABLE_CODE)
static void (*after)(void *, const uint8_t *, int, int) TOGETHER = wrongly_called;
#elif defined(FULL_TABLE)
static void (*after)(void *, const uint8_t *, int, int) TOGETHER = on_midi;
#else
static uintptr_t after TOGETHER = (uintptr_t)0xc0000000000ull;
#endif

static int get_param(void *instance, const char *key, char *buf, int len) {
    (void)instance;
    if (!strcmp(key, "wrong")) return snprintf(buf, (size_t)len, "%ld", wrong);
    if (!strcmp(key, "notes")) return snprintf(buf, (size_t)len, "%ld", notes);
    if (!strcmp(key, "after")) {
        uintptr_t word;
        memcpy(&word, (const char *)((uintptr_t)&api + sizeof api), sizeof word);
        return snprintf(buf, (size_t)len, "%d", word == (uintptr_t)after);
    }
    return -1;
}

old_table_t *move_audio_fx_init_v2(const host_api_v1_t *host) {
    (void)host;
    (void)wrongly_called;
    (void)on_midi;
    return &api;
}
