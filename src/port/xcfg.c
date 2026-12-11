/*
 * frank-xcom — OpenXcom for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * frank-xcom.ini (see xcfg.h), frank-idtech1's fui_cfg.c made for this port.
 *
 * A clock that does not work must not lock the board out: before booting
 * with clocks other than the build's, the file is marked "clock_try=1" and
 * the watchdog is set short; the game selection clears both once it is up.
 * A boot that crashes or hangs before then comes back with the mark still
 * set, and the clocks go back to the build's.
 */

#include "xcfg.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ff.h"
#include "frank/audio.h"
#include "frank/video.h"
#include "port.h"
#include "frank/clocks.h"
#include "frank/platform.h"
#include "frank/psram.h"
#include "hardware/clocks.h"
#include "hardware/structs/watchdog.h"
#include "hardware/vreg.h"

#define INI_PATH "frank-xcom.ini"
#define SKIP_MAGIC 0x5E1EC7EDu   /* watchdog scratch[3]: show the selection once */

xcfg_t xcfg;
bool xcfg_clocks_reverted;

static bool clock_try, guard_armed, ini_found;

static const char *const audio_names[] = {"hdmi", "i2s"};
static const char *const stereo_names[] = {"stereo", "swapped", "mono"};

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void defaults(void) {
    memset(&xcfg, 0, sizeof(xcfg));
    xcfg.mouse_speed = 4;
    xcfg.volume = 16;
#ifdef XCOM_AUDIO
    xcfg.audio = XCOM_AUDIO == FRANK_AUDIO_I2S && frank_audio_available(FRANK_AUDIO_I2S) ? XCFG_AUDIO_I2S
                                                                                        : XCFG_AUDIO_HDMI;
#endif
}

static void load(void) {
    defaults();
    clock_try = false;
    FIL f;
    ini_found = f_open(&f, INI_PATH, FA_READ) == FR_OK;
    if (!ini_found) return;
    char line[64];
    while (f_gets(line, sizeof(line), &f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *v = eq + 1;
        v[strcspn(v, "\r\n")] = 0;
        const int n = atoi(v);
        if (!strcmp(line, "cpu_mhz")) xcfg.cpu_mhz = n;
        else if (!strcmp(line, "psram_mhz")) xcfg.psram_mhz = n;
        else if (!strcmp(line, "shift_x")) xcfg.shift_x = clampi(n, -16, 16);
        else if (!strcmp(line, "shift_y")) xcfg.shift_y = clampi(n, -20, 20);
        else if (!strcmp(line, "keyboard")) xcfg.keyboard = clampi(n, 0, XCFG_KB_COUNT - 1);
        else if (!strcmp(line, "mouse_speed")) xcfg.mouse_speed = clampi(n, 1, 8);
        else if (!strcmp(line, "mouse_invert_y")) xcfg.mouse_invert_y = n != 0;
        else if (!strcmp(line, "load_files_xcom1")) xcfg.load_files[0] = n;
        else if (!strcmp(line, "load_files_xcom2")) xcfg.load_files[1] = n;
        else if (!strcmp(line, "volume")) xcfg.volume = clampi(n, 0, 16);
        else if (!strcmp(line, "stereo")) {
            for (int k = 0; k < 3; k++)
                if (!strcmp(v, stereo_names[k])) xcfg.stereo = k;
        } else if (!strcmp(line, "audio")) {
            for (int k = 0; k < 2; k++)
                if (!strcmp(v, audio_names[k])) xcfg.audio = k;
        } else if (!strcmp(line, "autostart")) {
            if (!strcmp(v, "xcom1") || !strcmp(v, "xcom2")) snprintf(xcfg.autostart, sizeof(xcfg.autostart), "%s", v);
        } else if (!strcmp(line, "clock_try")) clock_try = n != 0;
    }
    f_close(&f);
}

static bool write(bool try_mark) {
    FIL f;
    if (f_open(&f, INI_PATH, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return false;
    f_printf(&f,
             "cpu_mhz=%d\npsram_mhz=%d\nshift_x=%d\nshift_y=%d\nkeyboard=%d\nmouse_speed=%d\nmouse_invert_y=%d\n"
             "volume=%d\nstereo=%s\naudio=%s\nautostart=%s\nload_files_xcom1=%d\nload_files_xcom2=%d\nclock_try=%d\n",
             xcfg.cpu_mhz, xcfg.psram_mhz, xcfg.shift_x, xcfg.shift_y, xcfg.keyboard, xcfg.mouse_speed,
             xcfg.mouse_invert_y, xcfg.volume, stereo_names[clampi(xcfg.stereo, 0, 2)],
             audio_names[clampi(xcfg.audio, 0, 1)], xcfg.autostart, xcfg.load_files[0], xcfg.load_files[1],
             try_mark ? 1 : 0);
    return f_close(&f) == FR_OK;
}

bool xcfg_save(void) { return write(false); }

/* frank-sdk sets voltage, flash timing and the clock in a safe order; the
 * board file's flash values are for its own clock, 66 MHz at any other */
static void set_cpu(int mhz) {
    const unsigned v = mhz >= 504 ? VREG_VOLTAGE_1_65 : mhz >= 378 ? VREG_VOLTAGE_1_50 : VREG_VOLTAGE_1_10;
#ifdef FRANK_FLASH_RXDELAY
    const int rx = mhz == FRANK_BOARD_CPU_MHZ ? FRANK_FLASH_RXDELAY : -1;
#else
    const int rx = -1;
#endif
    frank_clocks_apply((unsigned)mhz, v, mhz == FRANK_BOARD_CPU_MHZ ? FRANK_FLASH_MHZ : 66, rx);
    frank_console_reclock();
}

/* the clocks HDMI's 640x480 can take: multiples of 126 MHz */
static int fit_cpu(int mhz) { return mhz == 252 || mhz == 378 || mhz == 504 ? mhz : 0; }

/* "~C xcfg [autostart xcom1|xcom2|off]~": the settings, and one set (saved): the bench */
static void cmd_xcfg(const char *a) {
    char key[16] = "", val[16] = "";
    if (sscanf(a, "%15s %15s", key, val) == 2 && !strcmp(key, "autostart")) {
        snprintf(xcfg.autostart, sizeof(xcfg.autostart), "%s", strcmp(val, "off") ? val : "");
        printf("xcfg: autostart '%s', %s\n", xcfg.autostart, write(false) ? "saved" : "NOT saved");
        return;
    }
    printf("xcfg: autostart '%s', cpu %d, psram %d, shift %d %d, keyboard %d, mouse %d, volume %d, stereo %d, audio %d\n",
           xcfg.autostart, xcfg.cpu_mhz, xcfg.psram_mhz, xcfg.shift_x, xcfg.shift_y, xcfg.keyboard, xcfg.mouse_speed,
           xcfg.volume, xcfg.stereo, xcfg.audio);
}

bool xcfg_boot(void) {
    frank_console_add("xcfg", cmd_xcfg, "[autostart xcom1|xcom2|off]: frank-xcom.ini's settings");
    load();
    printf("xcfg: %s, autostart '%s', cpu %d, psram %d, keyboard %d, mouse %d, volume %d\n",
           ini_found ? INI_PATH : "no " INI_PATH, xcfg.autostart, xcfg.cpu_mhz, xcfg.psram_mhz, xcfg.keyboard,
           xcfg.mouse_speed, xcfg.volume);
    xcfg.cpu_mhz = xcfg.cpu_mhz ? fit_cpu(xcfg.cpu_mhz) : 0;
    const bool custom = (xcfg.cpu_mhz && xcfg.cpu_mhz != FRANK_CPU_MHZ) ||
                        (xcfg.psram_mhz && xcfg.psram_mhz != FRANK_PSRAM_MHZ);
    if (custom && clock_try) {
        /* the last boot with these clocks did not reach the game selection */
        xcfg.cpu_mhz = xcfg.psram_mhz = 0;
        xcfg_clocks_reverted = true;
        write(false);
        return false;
    }
    if (!custom) {
        if (clock_try) write(false);
        return false;
    }
    write(true);
    frank_watchdog_start(8000);
    guard_armed = true;
    bool moved = false;
    if (xcfg.cpu_mhz && xcfg.cpu_mhz != (int)(clock_get_hz(clk_sys) / 1000000)) {
        set_cpu(xcfg.cpu_mhz);
        moved = true;   /* the card's SPI clock moved with it */
    }
    if (moved || xcfg.psram_mhz) {
        const int sys = (int)(clock_get_hz(clk_sys) / 1000000);
        frank_psram_retime(xcfg.psram_mhz ? (unsigned)xcfg.psram_mhz
                           : sys == FRANK_BOARD_CPU_MHZ ? FRANK_PSRAM_MHZ : 133);
    }
    return moved;
}

void xcfg_boot_ok(void) {
    if (!guard_armed) return;
    guard_armed = false;
    write(false);
}

/* plat.c reads xcfg.shift_* on every line and xcfg.stereo on every block */
void xcfg_apply(void) {
    frank_audio_set_volume((unsigned)(16 - clampi(xcfg.volume, 0, 16)));
}

void xcfg_skip_autostart_once(void) { watchdog_hw->scratch[3] = SKIP_MAGIC; }

bool xcfg_take_skip_autostart(void) {
    const bool skip = watchdog_hw->scratch[3] == SKIP_MAGIC;
    watchdog_hw->scratch[3] = 0;
    return skip;
}

/* DEL held at power-on (frank-sdk: plain DVI this boot, no HDMI sound): the
 * sound to the I2S DAC, saved, so the next boots start in DVI too */
void xcfg_dvi_check(void) {
    static bool done;
    if (done || !frank_video_dvi_forced()) return;
    done = true;
    if (xcfg.audio != XCFG_AUDIO_HDMI || !frank_audio_available(FRANK_AUDIO_I2S)) return;
    xcfg.audio = XCFG_AUDIO_I2S;
    port_audio_switch(FRANK_AUDIO_I2S);
    xcfg_save();
    printf("xcfg: DEL at power-on: the sound on I2S, saved\n");
}
