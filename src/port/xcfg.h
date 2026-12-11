/*
 * frank-xcom — OpenXcom for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The board's own settings, outside OpenXcom's options.cfg because they apply
 * before a game is chosen or below the game: CPU and PSRAM clocks, the
 * picture shift, the keyboard layout, the mouse speed, the sound output and
 * its volume, and the game started at boot. key=value lines in
 * frank-xcom.ini at the root of the card (as frank-idtech1's).
 */
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { XCFG_KB_US, XCFG_KB_UK, XCFG_KB_DE, XCFG_KB_FR, XCFG_KB_COUNT };
enum { XCFG_STEREO, XCFG_SWAPPED, XCFG_MONO };
enum { XCFG_AUDIO_HDMI, XCFG_AUDIO_I2S };

typedef struct {
    int cpu_mhz;          /* 0: the build's */
    int psram_mhz;        /* 0: the build's */
    int shift_x, shift_y; /* the picture's shift, pixels */
    int keyboard;         /* XCFG_KB_* */
    int mouse_speed;      /* 1..8, 4: as the mouse reports */
    int mouse_invert_y;   /* the mouse's up and down the other way round */
    int load_files[2];    /* files the last load of UFO, TFTD opened: the loading bar's end */
    int volume;           /* 0..16: everything the board plays */
    int stereo;           /* XCFG_STEREO, _SWAPPED, _MONO */
    int audio;            /* XCFG_AUDIO_*: the output */
    char autostart[8];    /* "xcom1", "xcom2": started at boot; "" the selection */
} xcfg_t;

extern xcfg_t xcfg;
extern bool xcfg_clocks_reverted;  /* the last boot with custom clocks failed */

/* read the file; apply the clocks (true: they moved, mount the card again) */
bool xcfg_boot(void);
/* the selection screen is up: these clocks work (frank-idtech1's guard) */
void xcfg_boot_ok(void);
bool xcfg_save(void);
/* From the input poll: after DEL at power-on (DVI), the sound off HDMI */
void xcfg_dvi_check(void);
/* the shift, the volume: now */
void xcfg_apply(void);

/* the next boot shows the game selection whatever autostart says (the
 * settings window's "Quit to games"), kept in a watchdog scratch register */
void xcfg_skip_autostart_once(void);
bool xcfg_take_skip_autostart(void);

#ifdef __cplusplus
}
#endif
