/*
 * frank-xcom — OpenXcom for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The console (frank-sdk's protocol, on the probe's UART): ~BOOT~, ~RST~,
 * ~C help~ and frank-sdk's built-ins, and the port's own commands below.
 * The harness (key, type, mouse, click) takes the lines it knows.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "SDL.h"
#include "SDL_mixer.h"
#include "frank/audio.h"
#include "frank/platform.h"
#include "frank/video.h"
#include "pico/stdlib.h"
#include "port.h"

static void cmd_stat(const char *a) {
    (void)a;
    printf("video %s frame %lu, game flips %lu; audio %s, %lu frames, %d channels playing; %d palettes\n",
           frank_video_backend(), (unsigned long)frank_video_frame_count(), (unsigned long)port_flips(),
           port_audio_name(), (unsigned long)port_audio_frames(), FMix_Active(), FSDL_PaletteCount());
    frank_heap_report();
}

static void cmd_audio(const char *a) {
    if (!strcmp(a, "i2s"))
        port_audio_switch(FRANK_AUDIO_I2S);
    else if (!strcmp(a, "hdmi"))
        port_audio_switch(FRANK_AUDIO_HDMI);
    printf("audio: %s\n", port_audio_name());
}

/* "fps SECS": frames shown over SECS seconds, and how busy the game was;
 * the answer comes when the time is up (the console stays live) */
static uint32_t fps_until_ms;
uint32_t port_globe_draws;   /* Globe::draw() calls */
uint32_t port_map_draws;     /* the battlescape map drawn again */
uint32_t port_shadow_rows[2], port_shadow_us[2];  /* Globe.cpp: the shading's rows and time, core 0 and core 1 */
static uint32_t shadow_rows_at[2], shadow_us_at[2];
extern uint32_t port_audio_render_us, port_audio_render_max_us; /* plat.c */
static uint32_t audio_us_at;
uint32_t port_shade_blits, port_shade_pixels; /* Surface.cpp's frankBlitNShade: sprites, pixels in their spans */
static uint32_t map_draws_at, shade_blits_at, shade_pixels_at;
static uint32_t globe_draws_at;

/* time spent in tagged pieces of code (Globe::draw's steps), for "fps" */
#define TALLIES 16
static uint32_t tally_us[TALLIES];
uint32_t port_now_us(void) { return (uint32_t)time_us_64(); }
void port_tally(int slot, uint32_t since_us) {
    if (slot >= 0 && slot < TALLIES) tally_us[slot] += port_now_us() - since_us;
}

extern int port_fs_trace; /* fs.c */
static void cmd_fstrace(const char *a) {
    port_fs_trace = a && *a ? atoi(a) : !port_fs_trace;
    printf("fstrace %d\n", port_fs_trace);
}

static void cmd_fps(const char *a) {
    int secs = atoi(a);
    if (secs <= 0) secs = 5;
    port_perf_reset();
    globe_draws_at = port_globe_draws;
    map_draws_at = port_map_draws;
    shade_blits_at = port_shade_blits;
    shadow_rows_at[0] = port_shadow_rows[0];
    shadow_rows_at[1] = port_shadow_rows[1];
    shadow_us_at[0] = port_shadow_us[0];
    shadow_us_at[1] = port_shadow_us[1];
    audio_us_at = port_audio_render_us;
    port_audio_render_max_us = 0;
    shade_pixels_at = port_shade_pixels;
    memset(tally_us, 0, sizeof(tally_us));
    fps_until_ms = SDL_GetTicks() + (uint32_t)secs * 1000u;
    if (!fps_until_ms) fps_until_ms = 1;
    printf("fps: measuring %d s\n", secs);
}

static void fps_poll(void) {
    if (!fps_until_ms || (int32_t)(SDL_GetTicks() - fps_until_ms) < 0) return;
    fps_until_ms = 0;
    port_perf_t p;
    port_perf_get(&p);
    unsigned fps10 = p.elapsed_us ? (unsigned)((uint64_t)p.frames * 10000000u / p.elapsed_us) : 0;
    unsigned busy = p.frames ? p.busy_us / p.frames : 0;
    /* what the game could draw if nothing waited for the 60 Hz blank */
    unsigned cap10 = busy ? (unsigned)(10000000u / busy) : 0;
    printf("FPS %u.%u frames %lu in %lu ms, work %u us/frame (%u%% busy, could do %u.%u), worst %lu us\n",
           fps10 / 10, fps10 % 10, (unsigned long)p.frames, (unsigned long)(p.elapsed_us / 1000), busy,
           p.elapsed_us ? (unsigned)((uint64_t)p.busy_us * 100u / p.elapsed_us) : 0, cap10 / 10, cap10 % 10,
           (unsigned long)p.worst_busy_us);
    uint32_t draws = port_globe_draws - globe_draws_at;
    printf("fps: globe redrawn %lu times", (unsigned long)draws);
    if (draws) {
        static const char *const what[] = {"cache", "clear", "ocean", "land", "radars", "flights", "shadow", "markers", "detail"};
        printf(", us each:");
        for (int i = 0; i < 9; i++) printf(" %s %lu", what[i], (unsigned long)(tally_us[i] / draws));
        printf("; shading rows: core 0 %lu in %lu us, core 1 %lu in %lu us", (unsigned long)(port_shadow_rows[0] - shadow_rows_at[0]),
               (unsigned long)(port_shadow_us[0] - shadow_us_at[0]), (unsigned long)(port_shadow_rows[1] - shadow_rows_at[1]),
               (unsigned long)(port_shadow_us[1] - shadow_us_at[1]));
    }
    printf("\n");
    uint32_t maps = port_map_draws - map_draws_at;
    if (maps) printf("fps: map drawn %lu times, %lu us each; per drawing %lu sprites, %lu pixels, %lu us in them\n",
                     (unsigned long)maps, (unsigned long)(tally_us[13] / maps),
                     (unsigned long)((port_shade_blits - shade_blits_at) / maps),
                     (unsigned long)((port_shade_pixels - shade_pixels_at) / maps), (unsigned long)(tally_us[14] / maps));
    printf("fps: sound made on core 1: %lu us a second, the longest 64 frames %lu us\n",
           (unsigned long)((uint64_t)(port_audio_render_us - audio_us_at) * 1000000u / (p.elapsed_us ? p.elapsed_us : 1)),
           (unsigned long)port_audio_render_max_us);
    if (p.frames)
        printf("fps: per frame, us: clear %lu, states %lu (the globe's layers %lu), to the screen %lu\n",
               (unsigned long)(tally_us[9] / p.frames), (unsigned long)(tally_us[10] / p.frames),
               (unsigned long)(tally_us[12] / p.frames), (unsigned long)(tally_us[11] / p.frames));
}

static void cmd_heaplog(const char *a) {
    extern int port_heap_trace;
    port_heap_trace = strcmp(a, "off") != 0;
    printf("heaplog %s\n", port_heap_trace ? "on" : "off");
}

/* "membench": the CPU's read speed from flash (XIP), PSRAM and SRAM, the
 * way sprites are read (32-byte rows, 1.25 KB frames) */
static uint32_t __attribute__((noinline)) sum_words(const uint32_t *p, uint32_t n) {
    uint32_t s = 0;
    for (uint32_t i = 0; i < n; i++) s += p[i];
    return s;
}
static void bench(const char *what, const uint8_t *base, uint32_t bytes) {
    uint32_t t0 = port_now_us(), s = 0;
    for (int rep = 0; rep < 2; rep++) s += sum_words((const uint32_t *)base, bytes / 4);
    uint32_t us = port_now_us() - t0;
    printf("membench %s: %lu KB in %lu us, %lu MB/s (%lx)\n", what, (unsigned long)(2 * bytes / 1024),
           (unsigned long)us, (unsigned long)(2ull * bytes / (us ? us : 1)), (unsigned long)s);
}
static void cmd_membench(const char *a) {
    (void)a;
    bench("flash", (const uint8_t *)0x10600000, 512 * 1024);     /* the flash store's region */
    uint8_t *p = (uint8_t *)frank_psram_malloc(512 * 1024);
    if (p) {
        memset(p, 1, 512 * 1024);
        bench("psram", p, 512 * 1024);
        free(p);
    }
    uint8_t *q = (uint8_t *)frank_sram_malloc(32 * 1024);
    if (q) {
        memset(q, 1, 32 * 1024);
        bench("sram", q, 32 * 1024);
        free(q);
    }
}

static void on_cmd(const char *line) {
    if (port_harness_command(line)) return;
    printf("? %s\n", line);
}

void port_console_init(void) {
    frank_console_add("stat", cmd_stat, "frames, flips, sound, palettes, heap");
    frank_console_add("fstrace", cmd_fstrace, "[0|1]: every file opened or stat'd, on the console");
    frank_console_add("audio", cmd_audio, "[hdmi|i2s]: the sound output");
    frank_console_add("fps", cmd_fps, "SECS: frames shown and the game's work per frame (answers after SECS)");
    frank_console_add("heaplog", cmd_heaplog, "on|off: the heap every second");
    frank_console_add("membench", cmd_membench, "read speed of the flash, PSRAM and SRAM");
#ifdef FRANK_XCOM_TRACE
    extern void port_allocs_report(const char *);
    frank_console_add("allocs", port_allocs_report, "the callers of new that asked for most (trace builds)");
    extern void FSDL_BlitReport(const char *);
    frank_console_add("blits", FSDL_BlitReport, "[reset]: who blits big surfaces (trace builds)");
#endif
}

void port_console_poll(void) {
    frank_console_poll(NULL, on_cmd);
    fps_poll();
    frank_prof_dump_if_done();
}
