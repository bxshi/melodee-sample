/* SPDX-License-Identifier: AGPL-3.0-only
 * Copyright (C) 2026 Kerem Kilic (Ellic Studio)
 *
 * A stand-in Schwung sound generator for the tests: Schwung's v2 plug-in
 * API as a module built against Schwung's plugin_api_v1.h presents it, and
 * just enough of a synth to see the host's calls arrive. A square (or a
 * flat "sine" of half its height) while a note is held, its height the
 * level, the velocity and the pressure; ten presets, each setting the
 * level; get_param("note") the note held, "tempo" what the host's
 * schwung_move_info() says, "bpm" what get_bpm() says, "clock" what
 * get_clock_status() says. With FAKE_MODULE_ECHO set in its environment,
 * each note on and off it takes goes out again on midi_send_external (a
 * USB-MIDI packet, cable 0), as a module's MIDI out, and each clock pulse,
 * Start, Continue and Stop. Built with
 * FAKE_SOURCE it is a source instead (tests/fake_source, as Webstream): it
 * takes no MIDI and sounds a held note on its own. set_param("stall",
 * milliseconds) holds the caller up that long. "table" is chosen from
 * "table_list", an items list. Its page (page.js) sets "searched" to what
 * is typed into it. set_param("midi_out", hex) sends those bytes, USB-MIDI
 * packets as they are, on midi_send_external, get_param("midi_out") what
 * it answered; get_param("dir") is the folder it was created with;
 * set_param("pipe") writes to a pipe whose reader is gone, get_param("pipe")
 * the errno it got. With FAKE_MODULE_THRU set in its environment, or in a
 * folder whose name ends in "-thru", it plays the audio input instead, as a
 * module that takes the line in reads it (the host's mapped page, at
 * audio_in_offset), each frame as it is.
 * set_param("fork", "exec") starts a program as Webstream does (fork(),
 * then execl() of a shell that exits 7), "stay" forks a child that runs on
 * without one (as Osirus's emulator) and ends with 3; each child first
 * writes over a buffer on the stack it was forked from, the "stay" one a
 * global too. get_param("fork"): the child's exit status, then 1 if the
 * parent's buffer and global were as before, else 0. Its
 * square's period is 100 frames (441 Hz at 44.1 kHz), or FAKE_PERIOD's when
 * built with it: a new build of it copied onto the card sounds as one.
 * Built with FAKE_LATE_BLOCKS as well as FAKE_SOURCE, the source is silent
 * for that many blocks of its own rendering, as a stream that is late to
 * sound (Radio Garden connecting). In a folder whose name ends in "-slow",
 * setting its preset holds the caller up for a second, as a module whose call
 * does not return at once, and so does a note of velocity 1 (the thread that
 * plays it). While the file FAKE_PAGE_STALL names is there, the next read of
 * a value other than its state removes it and takes a second and a half, as
 * a page that waits on the network (Radio Garden's). A state set with
 * "size":N is read back N bytes long (one over Schwung's 64 KB). On preset 9
 * it has no state of its own: asked for it, it answers none (0 bytes).
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef FAKE_PERIOD
#define FAKE_PERIOD 100
#endif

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
    void *(*create_instance)(const char *module_dir, const char *json_defaults);
    void (*destroy_instance)(void *instance);
    void (*on_midi)(void *instance, const uint8_t *msg, int len, int source);
    void (*set_param)(void *instance, const char *key, const char *val);
    int (*get_param)(void *instance, const char *key, char *buf, int buf_len);
    int (*get_error)(void *instance, char *buf, int buf_len);
    void (*render_block)(void *instance, int16_t *out_interleaved_lr, int frames);
} plugin_api_v2_t;

typedef struct {
    float level, attack;
    int wave, voices, preset, table;
    int note, velocity, pressure;
    int phase;
    char searched[256];
    int searched_sets; /* how many times "searched" was set: a file loaded once is one */
    int echo;
    int thru;
    int midi_out;
    int pipe_error;
    long rendered; /* blocks rendered */
    int slow;      /* its folder's name ends in "-slow" */
    int state_size; /* its state read back this long, 0 as it is */
    int no_state;   /* on preset 9: none */
    char dir[256];
} fake_t;

static const host_api_v1_t *host;

/* set_param("fork"): what the last child ended with, and whether the parent's memory was its own. */
static int fork_status = -1, fork_kept = -1;
static volatile int fork_written = 0;
static void fork_child(int execs) {
    volatile unsigned char kept[4096];
    for (int n = 0; n < (int)sizeof kept; ++n) kept[n] = (unsigned char)(n * 7);
    pid_t pid = fork();
    if (pid == 0) {
        for (int n = 0; n < (int)sizeof kept; ++n) kept[n] = 0xee;
        if (execs) {
            execl("/bin/sh", "sh", "-c", "exit 7", (char *)NULL);
            _exit(127);
        }
        fork_written = 1;
        _exit(fork_written == 1 ? 3 : 4);
    }
    int status = 0;
    fork_status = pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    fork_kept = !fork_written; /* read once the child has ended */
    for (int n = 0; n < (int)sizeof kept; ++n)
        if (kept[n] != (unsigned char)(n * 7)) fork_kept = 0;
}

/* Its library opened: FAKE_MODULE_LOADED names a file made then, so a test can tell that none was. */
__attribute__((constructor)) static void opened(void) {
    const char *mark = getenv("FAKE_MODULE_LOADED");
    FILE *file = mark && *mark ? fopen(mark, "w") : NULL;
    if (file) fclose(file);
}

static void *create(const char *module_dir, const char *json_defaults) {
    (void)json_defaults;
    fake_t *fake = calloc(1, sizeof *fake);
    if (!fake) return NULL;
    snprintf(fake->dir, sizeof fake->dir, "%s", module_dir ? module_dir : "");
    fake->level = 0.5f;
    fake->attack = 0.1f;
    fake->wave = 1;
    fake->voices = 4;
    fake->note = -1;
    fake->echo = getenv("FAKE_MODULE_ECHO") != NULL;
    const size_t dir_length = strlen(fake->dir);
    fake->thru = getenv("FAKE_MODULE_THRU") != NULL || (dir_length >= 5 && strcmp(fake->dir + dir_length - 5, "-thru") == 0);
    fake->slow = dir_length >= 5 && strcmp(fake->dir + dir_length - 5, "-slow") == 0;
#ifdef FAKE_SOURCE
    fake->note = 60; /* a source: it sounds by itself */
    fake->velocity = 100;
#endif
    if (host && host->log) host->log("fake: created");
    return fake;
}

static void destroy(void *instance) { free(instance); }

static void on_midi(void *instance, const uint8_t *msg, int len, int source) {
    (void)source;
    fake_t *fake = instance;
#ifdef FAKE_SOURCE
    (void)fake;
    (void)msg;
    (void)len;
    return; /* a source takes no MIDI */
#endif
    /* The clock and transport (pulse, Start, Continue, Stop), as a module played by them takes them: echoed too. */
    if (len >= 1 && msg[0] >= 0xf8) {
        if (fake->echo && host && host->midi_send_external) {
            const uint8_t packet[4] = {0x0f, msg[0], 0, 0};
            host->midi_send_external(packet, 4);
        }
        return;
    }
    if (len < 3) return;
    uint8_t kind = msg[0] & 0xf0;
    if (fake->echo && (kind == 0x90 || kind == 0x80) && host && host->midi_send_external) {
        const uint8_t packet[4] = {(uint8_t)(kind >> 4), msg[0], msg[1], msg[2]};
        host->midi_send_external(packet, 4);
    }
    if (kind == 0x90 && msg[2] == 1 && fake->slow) usleep(1000 * 1000); /* the thread that plays it held up */
    if (kind == 0x90 && msg[2]) { fake->note = msg[1]; fake->velocity = msg[2]; fake->pressure = 0; }
    else if ((kind == 0x80 || kind == 0x90) && msg[1] == fake->note) fake->note = -1;
    else if (kind == 0xa0 && msg[1] == fake->note) fake->pressure = msg[2];
}

static void set_param(void *instance, const char *key, const char *val) {
    fake_t *fake = instance;
    if (!strcmp(key, "level")) fake->level = (float)atof(val);
    else if (!strcmp(key, "attack")) fake->attack = (float)atof(val);
    else if (!strcmp(key, "wave")) fake->wave = atoi(val);
    else if (!strcmp(key, "voices")) fake->voices = atoi(val);
    else if (!strcmp(key, "preset")) {
        fake->preset = atoi(val);
        fake->level = (float)fake->preset / 10.0f;
        fake->no_state = fake->preset == 9;
        if (fake->slow) usleep(1000 * 1000); /* a call that does not return at once */
    }
    else if (!strcmp(key, "table")) fake->table = atoi(val);
    else if (!strcmp(key, "searched")) { snprintf(fake->searched, sizeof fake->searched, "%s", val); ++fake->searched_sets; }
    else if (!strcmp(key, "stall")) usleep((useconds_t)atoi(val) * 1000); /* a module slow to set: milliseconds */
    else if (!strcmp(key, "midi_out")) { /* packets in hex, sent as they are */
        uint8_t packets[64];
        int n = 0;
        unsigned byte;
        for (const char *at = val; n < (int)sizeof packets && at[0] && at[1] && sscanf(at, "%2x", &byte) == 1; at += 2) packets[n++] = (uint8_t)byte;
        fake->midi_out = host && host->midi_send_external ? host->midi_send_external(packets, n) : -1;
    }
    else if (!strcmp(key, "fork")) fork_child(!strcmp(val, "exec"));
    else if (!strcmp(key, "pipe")) { /* a write to a pipe whose reader is gone, as to a helper program that ended */
        int ends[2];
        fake->pipe_error = -1;
        if (pipe(ends) == 0) {
            close(ends[0]);
            fake->pipe_error = write(ends[1], "x", 1) < 0 ? errno : 0;
            close(ends[1]);
        }
    }
    else if (!strcmp(key, "state")) { /* its whole state, as a user preset keeps it: {"level":..,"wave":..,"table":..} */
        const char *at;
        if ((at = strstr(val, "\"level\":"))) fake->level = (float)atof(at + 8);
        if ((at = strstr(val, "\"wave\":"))) fake->wave = atoi(at + 7);
        if ((at = strstr(val, "\"table\":"))) fake->table = atoi(at + 8);
        fake->state_size = (at = strstr(val, "\"size\":")) ? atoi(at + 7) : 0;
    }
}

typedef int (*move_info_fn)(void *out, size_t cap);

static int get_param(void *instance, const char *key, char *buf, int buf_len) {
    fake_t *fake = instance;
    const char *stall = getenv("FAKE_PAGE_STALL");
    if (stall && strcmp(key, "state") && unlink(stall) == 0) usleep(1500 * 1000); /* once a file put there */
    if (!strcmp(key, "level")) return snprintf(buf, (size_t)buf_len, "%g", fake->level);
    if (!strcmp(key, "attack")) return snprintf(buf, (size_t)buf_len, "%g", fake->attack);
    if (!strcmp(key, "wave")) return snprintf(buf, (size_t)buf_len, "%d", fake->wave);
    if (!strcmp(key, "voices")) return snprintf(buf, (size_t)buf_len, "%d", fake->voices);
    if (!strcmp(key, "preset")) return snprintf(buf, (size_t)buf_len, "%d", fake->preset);
    if (!strcmp(key, "table")) return snprintf(buf, (size_t)buf_len, "%d", fake->table);
    if (!strcmp(key, "searched")) return snprintf(buf, (size_t)buf_len, "%s", fake->searched);
    if (!strcmp(key, "midi_out")) return snprintf(buf, (size_t)buf_len, "%d", fake->midi_out);
    if (!strcmp(key, "dir")) return snprintf(buf, (size_t)buf_len, "%s", fake->dir);
    if (!strcmp(key, "pipe")) return snprintf(buf, (size_t)buf_len, "%d", fake->pipe_error);
    if (!strcmp(key, "fork")) return snprintf(buf, (size_t)buf_len, "%d %d", fork_status, fork_kept);
    if (!strcmp(key, "state")) { /* "searched" as a JSON string: any text a page was answered */
        if (fake->no_state) return 0;
        char text[2 * sizeof fake->searched];
        size_t n = 0;
        for (const char *c = fake->searched; *c && n + 2 < sizeof text; ++c) {
            if (*c == '"' || *c == '\\') text[n++] = '\\';
            text[n++] = *c;
        }
        text[n] = 0;
        const int length = snprintf(buf, (size_t)buf_len, "{\"level\":%g,\"wave\":%d,\"table\":%d,\"searched\":\"%s\",\"sets\":%d}",
                                    fake->level, fake->wave, fake->table, text, fake->searched_sets);
        if (fake->state_size <= length) return length;
        /* As long as asked: what fits, padded, and its whole length, as snprintf() says it */
        for (int at = length; at < buf_len - 1 && at < fake->state_size; ++at) buf[at] = ' ';
        if (buf_len > 0) buf[fake->state_size < buf_len ? fake->state_size : buf_len - 1] = 0;
        return fake->state_size;
    }
    if (!strcmp(key, "table_list")) return snprintf(buf, (size_t)buf_len, "[{\"index\":0,\"label\":\"Sine\"},{\"index\":1,\"label\":\"Saw\"},{\"index\":2,\"label\":\"Organ\"}]");
    if (!strcmp(key, "preset_count")) return snprintf(buf, (size_t)buf_len, "10");
    if (!strcmp(key, "preset_name")) return snprintf(buf, (size_t)buf_len, "Fake %d", fake->preset);
    if (!strcmp(key, "note")) return snprintf(buf, (size_t)buf_len, "%d", fake->note);
    if (!strcmp(key, "pressure")) return snprintf(buf, (size_t)buf_len, "%d", fake->pressure);
    if (!strcmp(key, "clock")) return snprintf(buf, (size_t)buf_len, "%d", host && host->get_clock_status ? host->get_clock_status() : -1);
    if (!strcmp(key, "bpm")) return snprintf(buf, (size_t)buf_len, "%g", host && host->get_bpm ? host->get_bpm() : -1.0f);
    if (!strcmp(key, "tempo")) {
        /* As Schwung's move_info_read(): the host's own answer, found in the process. */
        move_info_fn info = (move_info_fn)dlsym(RTLD_DEFAULT, "schwung_move_info");
        uint8_t out[256];
        if (!info || info(out, sizeof out) != 1) return snprintf(buf, (size_t)buf_len, "none");
        float tempo;
        memcpy(&tempo, out + 24, sizeof tempo); /* after size, version, changes and the eight bytes of flags and two of signature */
        return snprintf(buf, (size_t)buf_len, "%g", tempo);
    }
    return -1; /* chain_params, ui_hierarchy: module.json has them */
}

static int get_error(void *instance, char *buf, int buf_len) {
    (void)instance;
    (void)buf;
    (void)buf_len;
    return 0;
}

static void render(void *instance, int16_t *out, int frames) {
    fake_t *fake = instance;
#ifdef FAKE_LATE_BLOCKS
    if (fake->rendered++ < FAKE_LATE_BLOCKS) { /* late to sound */
        memset(out, 0, sizeof *out * 2 * (size_t)frames);
        return;
    }
#endif
    if (fake->thru) { /* the input, little-endian as the device page holds it */
        const uint8_t *in = host && host->mapped_memory ? host->mapped_memory + host->audio_in_offset : NULL;
        for (int n = 0; n < 2 * frames; ++n) out[n] = in ? (int16_t)(uint16_t)(in[2 * n] | in[2 * n + 1] << 8) : 0;
        return;
    }
    for (int n = 0; n < frames; ++n) {
        int16_t value = 0;
        if (fake->note >= 0) {
            float height = fake->level * (float)fake->velocity / 127.0f * (1.0f + (float)fake->pressure / 127.0f) * 12000.0f;
            if (fake->wave == 0) height /= 2;
            value = (int16_t)(((fake->phase++ / (FAKE_PERIOD / 2)) % 2) ? height : -height);
        }
        out[2 * n] = out[2 * n + 1] = value;
    }
}

static plugin_api_v2_t api = {2, create, destroy, on_midi, set_param, get_param, get_error, render};

plugin_api_v2_t *move_plugin_init_v2(const host_api_v1_t *given) {
    host = given;
    return &api;
}
