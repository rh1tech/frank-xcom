/*
 * frank-xcom — OpenXcom for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * src/sdl/plat.h on frank-sdk: the same code on the board and in the host
 * build (frank-sdk/host gives the same API on SDL2).
 *  - video: OpenXcom's 320x200 frame in SRAM, shown in the middle of
 *    frank-sdk's 320x240 (20 black lines above and below), 2x2 on HDMI;
 *  - input: the USB keyboard and mouse (HID usages) as SDL 1.2 events,
 *    plus what the console harness injects (src/port/harness.c);
 *  - sound: src/mixer rendered into the output ring by core 1, between its
 *    video interrupts (port_audio_pump).
 */

#include "plat.h"
#include "port.h"

#include <stdio.h>
#include <string.h>

#include "SDL.h"
#include "SDL_mixer.h"
#include "xcfg.h"
#include "frank/audio.h"
#include "frank/input.h"
#include "frank/platform.h"
#include "frank/video.h"
#include "hardware/sync.h"
#include "pico/stdlib.h"

#define TOP ((FRANK_VIDEO_H - FSDL_SCREEN_H) / 2)

/* ---- time ----------------------------------------------------------- */

uint32_t plat_ticks_ms(void) { return (uint32_t)(time_us_64() / 1000u); }

/* ---- frame timing: what the game spends on a frame and what it waits --- */

static struct {
    uint32_t frames;
    uint64_t start, waited;      /* us: since the reset, and of it spent waiting */
    uint32_t worst_busy;         /* us: the longest frame's work */
    uint64_t last_flip;          /* when the last frame was handed over */
    uint64_t waited_at_flip;     /* `waited` then */
} perf;

void port_perf_reset(void) {
    memset(&perf, 0, sizeof(perf));
    perf.start = perf.last_flip = time_us_64();
}

void port_perf_get(port_perf_t *p) {
    uint64_t now = time_us_64();
    p->frames = perf.frames;
    p->elapsed_us = (uint32_t)(now - perf.start);
    p->busy_us = (uint32_t)(now - perf.start - perf.waited);
    p->worst_busy_us = perf.worst_busy;
}

void plat_delay_ms(uint32_t ms) {
    uint64_t t0 = time_us_64();
    uint64_t end = t0 + (uint64_t)ms * 1000u;
    do {
        port_service();
        uint64_t now = time_us_64();
        if (now >= end) break;
        uint64_t left = end - now;
        sleep_us(left > 1000 ? 1000 : left);
    } while (1);
    perf.waited += time_us_64() - t0;
}

/* ---- video ---------------------------------------------------------- */

/* Two frames in SRAM: the game clears and redraws its screen every frame
 * (Game::run, Screen::clear), so it draws into one while core 1 shows the
 * other; they change places at the vertical blank. */
static uint8_t screen_buf[2][FSDL_SCREEN_H][FSDL_SCREEN_W] __attribute__((aligned(4)));
static volatile int shown;          /* the frame core 1 scans out */
static volatile int pending = -1;   /* the frame to show from the next blank */
/* in SRAM, never const: the scan-out DMA reads it, and flash stalls behind core 0 */
static uint8_t black_row[FRANK_VIDEO_W] __attribute__((aligned(4)));
static uint8_t pal_rgb[256][3];
static uint32_t flips;

/* the picture shifted by xcfg.shift_x, _y (a TV that cuts the edges off): a
 * row moved sideways goes through a line of its own, black where it left */
static uint8_t shift_row[FRANK_VIDEO_W] __attribute__((aligned(4)));

static const uint8_t *__not_in_flash_func(row_fn)(uint32_t y) {
    uint32_t r = y - TOP - (uint32_t)xcfg.shift_y;
    if (r >= FSDL_SCREEN_H) return black_row;
    const int sx = xcfg.shift_x;
    if (!sx) return screen_buf[shown][r];
    const uint8_t *src = screen_buf[shown][r];
    if (sx > 0) {
        memset(shift_row, 0, (size_t)sx);
        memcpy(shift_row + sx, src, (size_t)(FRANK_VIDEO_W - sx));
    } else {
        memcpy(shift_row, src - sx, (size_t)(FRANK_VIDEO_W + sx));
        memset(shift_row + FRANK_VIDEO_W + sx, 0, (size_t)-sx);
    }
    return shift_row;
}

static void __not_in_flash_func(on_vsync)(void) {
    if (pending >= 0) {
        shown = pending;
        pending = -1;
    }
}

void port_video_setup(void) {
    frank_video_init();
    frank_video_set_palette(&pal_rgb[0][0], 3);
    frank_video_set_row_callback(row_fn);
    frank_video_set_vsync_callback(on_vsync);
}

uint8_t *plat_video_init(int w, int h) {
    if (w != FSDL_SCREEN_W || h != FSDL_SCREEN_H) return NULL;
    return &screen_buf[1][0][0];   /* the game draws into 1, 0 is shown */
}

/* The finished frame is shown from the next blank; the game then gets the
 * other one back, once it is off the screen (at most a frame's wait: the
 * game runs in step with the 60 Hz picture). */
uint8_t *plat_video_flip(void) {
    int drawn = shown ^ 1;
    flips++;
    uint64_t now = time_us_64();
    uint32_t busy = (uint32_t)(now - perf.last_flip - (perf.waited - perf.waited_at_flip));
    if (busy > perf.worst_busy && perf.frames) perf.worst_busy = busy;
    perf.frames++;
    pending = drawn;
    uint32_t t0 = time_us_32();
    while (pending >= 0 && time_us_32() - t0 < 40000) {
        port_service();
        tight_loop_contents();
    }
    if (pending >= 0) {   /* no blank came (no picture?): show it anyway */
        shown = drawn;
        pending = -1;
    }
    perf.last_flip = time_us_64();
    perf.waited += perf.last_flip - now;
    perf.waited_at_flip = perf.waited;
    return &screen_buf[shown ^ 1][0][0];
}

void plat_video_set_palette(const uint8_t *colors, int first, int n) {
    for (int i = 0; i < n && first + i < 256; i++) {
        pal_rgb[first + i][0] = colors[i * 4];
        pal_rgb[first + i][1] = colors[i * 4 + 1];
        pal_rgb[first + i][2] = colors[i * 4 + 2];
    }
    frank_video_set_palette(&pal_rgb[0][0], 3);
}

const uint8_t *port_screen(void) { return &screen_buf[shown][0][0]; }
const uint8_t *port_palette(void) { return &pal_rgb[0][0]; }
uint32_t port_flips(void) { return flips; }

/* ---- sound ---------------------------------------------------------- */

static volatile int audio_out = -1;
static unsigned audio_rate = 44100;
static uint32_t audio_frames;

int port_audio_start(int out) {
    audio_out = frank_audio_init((frank_audio_out_t)out, audio_rate);
    printf("audio: %s at %u Hz\n", audio_out < 0 ? "none" : frank_audio_name(), audio_rate);
    return audio_out;
}

int port_audio_switch(int out) {
    audio_out = -1;      /* core 1 stops feeding the old output */
    sleep_ms(5);
    audio_out = frank_audio_switch((frank_audio_out_t)out, audio_rate);
    printf("audio: %s at %u Hz\n", audio_out < 0 ? "none" : frank_audio_name(), audio_rate);
    return audio_out;
}

const char *port_audio_name(void) { return audio_out < 0 ? "none" : frank_audio_name(); }
uint32_t port_audio_frames(void) { return audio_frames; }

/* Core 1, between its video interrupts: the Adlib synthesis alone took a
 * quarter of core 0. */

/* ---- work for core 1 ------------------------------------------------ */

static void (*volatile job_fn)(void *);
static void *volatile job_arg;
static volatile int job_done = 1;
static volatile int core1_alive;

static volatile int hold_req, hold_ack;

/* core 1 waits here, in SRAM, while core 0 writes the flash */
static void __no_inline_not_in_flash_func(core1_park)(void) {
    hold_ack = 1;
    __dmb();
    while (hold_req) __asm volatile("nop");
    hold_ack = 0;
    __dmb();
}

void port_core1_hold(int on) {
    if (!core1_alive) return;
    hold_req = on;
    __dmb();
    while (hold_ack != on) tight_loop_contents();
}

uint32_t port_audio_render_us, port_audio_render_max_us; /* for "fps": core 1's time making sound */

/* Core 1, between its jobs: the ring filled 64 frames at a time (1.5 ms of
 * sound; with the Adlib a fraction of a millisecond to make), and left as
 * soon as a job is waiting: a job of the globe's or the map's was kept
 * waiting while 256 frames at a time were made */
void port_audio_pump(void) {
    if (audio_out < 0) return;
    uint32_t buf[64];
    unsigned room;
    while (!job_fn && !hold_req && (room = frank_audio_free()) >= 64) {
        const uint32_t t0 = time_us_32();
        FMix_Render(buf, 64, audio_rate);
        if (xcfg.stereo != XCFG_STEREO)
            for (int i = 0; i < 64; i++) {
                const uint32_t v = buf[i];
                const int16_t l = (int16_t)(v & 0xffff), r = (int16_t)(v >> 16);
                if (xcfg.stereo == XCFG_SWAPPED) {
                    buf[i] = (uint32_t)(uint16_t)r | (uint32_t)(uint16_t)l << 16;
                } else {
                    const uint16_t m = (uint16_t)(int16_t)(((int)l + r) / 2);
                    buf[i] = (uint32_t)m | (uint32_t)m << 16;
                }
            }
        const uint32_t dt = time_us_32() - t0;
        port_audio_render_us += dt;
        if (dt > port_audio_render_max_us) port_audio_render_max_us = dt;
        frank_audio_write(buf, 64);
        audio_frames += 64;
    }
}

void port_core1_poll(void) {
    core1_alive = 1;
    if (hold_req) core1_park();
    void (*fn)(void *) = job_fn;
    if (fn) {
        __dmb();
        fn(job_arg);
        job_fn = NULL;
        __dmb();
        job_done = 1;
    }
}

void port_core1_run(void (*fn)(void *), void *arg) {
    port_core1_wait();
    if (!core1_alive) {
        fn(arg);
        return;
    }
    job_done = 0;
    job_arg = arg;
    __dmb();
    job_fn = fn;
}

void port_core1_wait(void) {
    while (!job_done) tight_loop_contents();
    __dmb();
}

static volatile int rows_top, rows_bottom;

#if PICO_ON_DEVICE
static spin_lock_t *rows_lock;
#define ROWS_LOCK() spin_lock_unsafe_blocking(rows_lock)
#define ROWS_UNLOCK() spin_unlock_unsafe(rows_lock)
#else
#include <pthread.h>
static pthread_mutex_t rows_mutex = PTHREAD_MUTEX_INITIALIZER;
#define ROWS_LOCK() pthread_mutex_lock(&rows_mutex)
#define ROWS_UNLOCK() pthread_mutex_unlock(&rows_mutex)
#endif

void port_rows_begin(int n) {
#if PICO_ON_DEVICE
    if (!rows_lock) rows_lock = spin_lock_init((uint)spin_lock_claim_unused(true));
#endif
    ROWS_LOCK();
    rows_top = 0;
    rows_bottom = n;
    ROWS_UNLOCK();
}

int __not_in_flash_func(port_row_take)(int from_top) {
    int y = -1;
    ROWS_LOCK();
    if (rows_top < rows_bottom) y = from_top ? rows_top++ : --rows_bottom;
    ROWS_UNLOCK();
    return y;
}

/* ---- input ---------------------------------------------------------- */

/* the keyboard's layout (xcfg.keyboard): the keys that move letters, by
 * usage, before the US table below. UK and US differ only in punctuation. */
static uint8_t layout_usage(uint8_t u) {
    switch (xcfg.keyboard) {
    case XCFG_KB_DE:   /* QWERTZ */
        if (u == 0x1c) return 0x1d;   /* y -> z */
        if (u == 0x1d) return 0x1c;   /* z -> y */
        break;
    case XCFG_KB_FR:   /* AZERTY */
        if (u == 0x04) return 0x14;   /* a <-> q */
        if (u == 0x14) return 0x04;
        if (u == 0x1a) return 0x1d;   /* w <-> z */
        if (u == 0x1d) return 0x1a;
        if (u == 0x33) return 0x10;   /* ; -> m */
        if (u == 0x10) return 0x36;   /* m -> , */
        break;
    }
    return u;
}

/* HID usage -> SDL 1.2 key (frank-diablo's table) */
static SDLKey hid_key(uint8_t u) {
    if (u >= 0x04 && u <= 0x1d) return (SDLKey)(SDLK_a + (u - 0x04));
    if (u >= 0x1e && u <= 0x26) return (SDLKey)(SDLK_1 + (u - 0x1e));
    if (u == 0x27) return SDLK_0;
    if (u >= 0x3a && u <= 0x45) return (SDLKey)(SDLK_F1 + (u - 0x3a));
    switch (u) {
    case 0x28: return SDLK_RETURN;
    case 0x29: return SDLK_ESCAPE;
    case 0x2a: return SDLK_BACKSPACE;
    case 0x2b: return SDLK_TAB;
    case 0x2c: return SDLK_SPACE;
    case 0x2d: return SDLK_MINUS;
    case 0x2e: return SDLK_EQUALS;
    case 0x2f: return SDLK_LEFTBRACKET;
    case 0x30: return SDLK_RIGHTBRACKET;
    case 0x31: return SDLK_BACKSLASH;
    case 0x33: return SDLK_SEMICOLON;
    case 0x34: return SDLK_QUOTE;
    case 0x35: return SDLK_BACKQUOTE;
    case 0x36: return SDLK_COMMA;
    case 0x37: return SDLK_PERIOD;
    case 0x38: return SDLK_SLASH;
    case 0x39: return SDLK_CAPSLOCK;
    case 0x46: return SDLK_PRINT;
    case 0x47: return SDLK_SCROLLOCK;
    case 0x48: return SDLK_PAUSE;
    case 0x49: return SDLK_INSERT;
    case 0x4a: return SDLK_HOME;
    case 0x4b: return SDLK_PAGEUP;
    case 0x4c: return SDLK_DELETE;
    case 0x4d: return SDLK_END;
    case 0x4e: return SDLK_PAGEDOWN;
    case 0x4f: return SDLK_RIGHT;
    case 0x50: return SDLK_LEFT;
    case 0x51: return SDLK_DOWN;
    case 0x52: return SDLK_UP;
    case 0x53: return SDLK_NUMLOCK;
    case 0x54: return SDLK_KP_DIVIDE;
    case 0x55: return SDLK_KP_MULTIPLY;
    case 0x56: return SDLK_KP_MINUS;
    case 0x57: return SDLK_KP_PLUS;
    case 0x58: return SDLK_KP_ENTER;
    case 0x59: return SDLK_KP1;
    case 0x5a: return SDLK_KP2;
    case 0x5b: return SDLK_KP3;
    case 0x5c: return SDLK_KP4;
    case 0x5d: return SDLK_KP5;
    case 0x5e: return SDLK_KP6;
    case 0x5f: return SDLK_KP7;
    case 0x60: return SDLK_KP8;
    case 0x61: return SDLK_KP9;
    case 0x62: return SDLK_KP0;
    case 0x63: return SDLK_KP_PERIOD;
    case 0xe0: return SDLK_LCTRL;
    case 0xe1: return SDLK_LSHIFT;
    case 0xe2: return SDLK_LALT;
    case 0xe3: return SDLK_LSUPER;
    case 0xe4: return SDLK_RCTRL;
    case 0xe5: return SDLK_RSHIFT;
    case 0xe6: return SDLK_RALT;
    case 0xe7: return SDLK_RSUPER;
    default: return SDLK_UNKNOWN;
    }
}

/* the character a key types (US layout), for the game's text fields */
Uint16 port_key_char(SDLKey k, int shift) {
    static const char shifted_digits[] = ")!@#$%^&*(";
    if (k >= SDLK_a && k <= SDLK_z) return (Uint16)(shift ? k - 32 : k);
    if (k >= SDLK_0 && k <= SDLK_9) return (Uint16)(shift ? shifted_digits[k - SDLK_0] : k);
    if (k == SDLK_SPACE) return ' ';
    if (k < 128 && k >= 32) {
        if (!shift) return (Uint16)k;
        switch (k) {
        case SDLK_MINUS: return '_';
        case SDLK_EQUALS: return '+';
        case SDLK_LEFTBRACKET: return '{';
        case SDLK_RIGHTBRACKET: return '}';
        case SDLK_BACKSLASH: return '|';
        case SDLK_SEMICOLON: return ':';
        case SDLK_QUOTE: return '"';
        case SDLK_BACKQUOTE: return '~';
        case SDLK_COMMA: return '<';
        case SDLK_PERIOD: return '>';
        case SDLK_SLASH: return '?';
        default: return (Uint16)k;
        }
    }
    if (k == SDLK_RETURN || k == SDLK_KP_ENTER) return '\r';
    if (k == SDLK_BACKSPACE) return 8;
    if (k == SDLK_ESCAPE) return 27;
    if (k == SDLK_TAB) return 9;
    return 0;
}

static void input_pump(void) {
    frank_input_poll();
    xcfg_dvi_check();   /* DEL at power-on: the sound off HDMI */
    frank_key_t ev;
    while (frank_input_key(&ev)) {
        SDLKey k = hid_key(layout_usage(ev.key));
        if (k == SDLK_UNKNOWN) continue;
        int shift = (SDL_GetModState() & KMOD_SHIFT) != 0;
        int caps = (SDL_GetModState() & KMOD_CAPS) != 0;
        if (k >= SDLK_a && k <= SDLK_z && caps) shift = !shift;
        FSDL_KeyEvent(k, ev.down, ev.down ? port_key_char(k, shift) : 0);
    }
    int dx, dy, wheel;
    uint8_t buttons;
    static uint8_t held;
    if (frank_input_mouse(&dx, &dy, &wheel, &buttons)) {
        /* frank_input's dy points the other way from the screen's (a plain USB
         * mouse moved up went down): turned round, unless xcfg.mouse_invert_y */
        if (!xcfg.mouse_invert_y) dy = -dy;
        /* xcfg.mouse_speed: 4 as the mouse reports, the rest carried */
        static int rx, ry;
        rx += dx * xcfg.mouse_speed;
        ry += dy * xcfg.mouse_speed;
        dx = rx / 4;
        dy = ry / 4;
        rx -= dx * 4;
        ry -= dy * 4;
        if (dx || dy) FSDL_MouseMotionRel(dx, dy);
        static const int map[3] = {SDL_BUTTON_LEFT, SDL_BUTTON_RIGHT, SDL_BUTTON_MIDDLE};
        for (int b = 0; b < 3; b++) {
            int now = (buttons >> b) & 1, was = (held >> b) & 1;
            if (now != was) FSDL_MouseButton(map[b], now);
        }
        held = buttons;
        for (; wheel > 0; wheel--) {
            FSDL_MouseButton(SDL_BUTTON_WHEELUP, 1);
            FSDL_MouseButton(SDL_BUTTON_WHEELUP, 0);
        }
        for (; wheel < 0; wheel++) {
            FSDL_MouseButton(SDL_BUTTON_WHEELDOWN, 1);
            FSDL_MouseButton(SDL_BUTTON_WHEELDOWN, 0);
        }
    }
}

/* ---- the game thread passing by ------------------------------------- */

/* Everything that must keep running while the game works: the watchdog,
 * the console, the sound. Cheap enough to call from every file read. */
int port_heap_trace; /* "heaplog on": the heap every second */

void port_service(void) {
    static uint32_t last_us;
    uint32_t now = time_us_32();
    if (now - last_us < 2000) return;   /* at most every 2 ms */
    last_us = now;
    frank_watchdog_feed();
    frank_crumb_tick();
    static uint32_t last_heap;
    if (port_heap_trace && now - last_heap > 1000000) {
        last_heap = now;
        frank_heap_report();
    }
    port_console_poll();
}

void plat_pump_events(void) {
    port_service();
    input_pump();
    port_harness_poll();
}
