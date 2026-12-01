/*
 * frank-xcom — OpenXcom for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The port's own pieces, shared by the board and the host build.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* where the card's files are: "/xcom/" on the board, <-sd dir>/xcom/ on the host */
const char *port_root(void);

/* plat.c */
void port_video_setup(void);              /* before core 1 starts the output */
int port_audio_start(int out);            /* frank_audio_out_t; returns the one in use, -1: none */
int port_audio_switch(int out);
const char *port_audio_name(void);
uint32_t port_audio_frames(void);
void port_service(void);                  /* watchdog, console: call often */
void port_audio_pump(void);               /* core 1: the mix into the output ring */

/* Work for core 1, which otherwise only shows the picture and mixes the
 * sound: fn(arg) runs there (from SRAM, interrupts on: it must not mask
 * them, nor allocate), and port_core1_wait() returns when it is done. One
 * job at a time; without core 1 (none started) it runs at once. */
void port_core1_run(void (*fn)(void *), void *arg);
void port_core1_wait(void);
void port_core1_poll(void);               /* core 1's loop: runs the job */
/* Core 1 parked in SRAM (on) and let go again (off), around flash writes:
 * the flash and the PSRAM cannot be read meanwhile. Its video IRQ goes on. */
void port_core1_hold(int on);

/* Rows 0..n-1 shared out between the cores: each takes the next one from
 * its end (core 1 from the top, core 0 from the bottom) until they meet.
 * Returns -1 when none is left. */
void port_rows_begin(int n);
int port_row_take(int from_top);
const uint8_t *port_screen(void);         /* the 320x200 frame */
const uint8_t *port_palette(void);        /* 256 x r, g, b */
uint32_t port_flips(void);

/* frame timing (plat.c): frames shown, and the game's work between them
 * (what is not the vertical-blank wait or SDL_Delay) */
typedef struct {
    uint32_t frames, elapsed_us, busy_us, worst_busy_us;
} port_perf_t;
void port_perf_reset(void);
void port_perf_get(port_perf_t *p);

/* console.c: frank_console_poll with the port's commands */
void port_console_init(void);
void port_console_poll(void);

/* harness.c: keys and mouse injected from the console */
void port_harness_poll(void);
int port_harness_command(const char *line);

/* fs.c (board): the newlib file syscalls on FatFs */
void port_fs_init(void);

#ifdef __cplusplus
}
#endif
