/*
 * frank-xcom — OpenXcom for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * xui's screens on the board (xui.h): the welcome screen and the game
 * selection before OpenXcom loads anything, and the F12 settings window over
 * any of its screens. Each draws into the frame buffer the game draws into
 * (SDL's screen) and flips it at the blank; the mouse and the keys come as
 * SDL events, so the console's harness drives them as it drives the game.
 *
 * The settings window is frank-idtech1's: groups on the left, the group's
 * settings on the right, a help line; Up/Down move, Enter or Right opens a
 * group, Left/Right change a value, Esc goes back and closes; the mouse
 * clicks a group, a row, a value's either side, the wheel changes a value.
 */

#include "xui.h"

#include <cstdio>
#include <cstring>
#include <string>

#include "SDL.h"
#include "port.h"
#include "xcfg.h"

#include "font6x8.h"
#include "frank/audio.h"
#include "frank/platform.h"
#include "frank/storage.h"
#include "hardware/clocks.h"
#include "hardware/structs/qmi.h"
#include "pico/stdlib.h"

#include "../../openxcom/src/Engine/Game.h"
#include "../../openxcom/src/Engine/Options.h"
#include "../../openxcom/src/Interface/FpsCounter.h"

extern "C" int port_audio_switch(int out);

namespace xui {

static Art art[2];
static bool art_tried[2];
static Font big, small;
static const char *screen_name;   /* for the console's "state" */

static const Art &game_art(int g) {
    if (!art_tried[g]) {
        art_tried[g] = true;
        load_art(art[g], std::string(port_root()) + (g ? "TFTD/" : "UFO/"), g == 1);
    }
    return art[g];
}

static bool load_fonts(void) {
    if (big.ok && small.ok) return true;
    const std::string dir = std::string(port_root()) + "common/Language/";
    load_font(big, dir + "FontBig.png", 16, 16, 0);
    load_font(small, dir + "FontSmall.png", 8, 9, -1);
    return big.ok && small.ok;
}

static void set_palette(const Art &a) {
    SDL_Color c[256];
    for (int i = 0; i < 256; i++) c[i] = SDL_Color{a.rgb[i][0], a.rgb[i][1], a.rgb[i][2], 255};
    SDL_SetColors(SDL_GetVideoSurface(), c, 0, 256);
}

static uint32_t now_ms(void) { return to_ms_since_boot(get_absolute_time()); }

/* the frame drawn into the back buffer: shown at the next blank */
static void present(SDL_Surface *s) {
    SDL_Flip(s);
    frank_watchdog_feed();
}

static void board_info(Info &info) {
    info.version = FW_VERSION;
    info.board = FRANK_BOARD_ID;
    const uint32_t sys = clock_get_hz(clk_sys);
    info.cpu = (int)(sys / 1000000);
    const uint32_t m0 = qmi_hw->m[0].timing, m1 = qmi_hw->m[1].timing;
    const uint32_t d0 = (m0 & QMI_M0_TIMING_CLKDIV_BITS) >> QMI_M0_TIMING_CLKDIV_LSB;
    const uint32_t d1 = (m1 & QMI_M1_TIMING_CLKDIV_BITS) >> QMI_M1_TIMING_CLKDIV_LSB;
    info.flash = d0 ? (int)(sys / d0 / 1000000) : 0;
    info.psram = d1 ? (int)(sys / d1 / 1000000) : 0;
    info.video = "HDMI";
}

/* ------------------------------------------------------------- loading */

/* OpenXcom loads in one go (StartState's thread runs to its end here): the
 * file opens drive a bar, in the chosen game's window, a few times a second.
 * Its end: the files the last load of this game opened (xcfg.load_files). */
static int loading_game = -1, loading_files;
static uint32_t loading_drawn;

static void draw_loading(const char *file) {
    SDL_Surface *s = SDL_GetVideoSurface();
    const Art &a = game_art(loading_game);
    if (!s || !a.ok) return;
    const int total = xcfg.load_files[loading_game] > 50 ? xcfg.load_files[loading_game] : 400;
    int permille = loading_files * 1000 / total;
    if (permille > 990) permille = 990;
    Canvas c{(uint8_t *)s->pixels};
    c.fill(0, 0, W, H, 0);
    c.window(32, 52, 256, 96, a.window, a.back);
    c.text_in(big, 32, 62, 256, CENTER, "LOADING", a.title);
    c.text_in(small, 32, 82, 256, CENTER, loading_game ? "Terror From the Deep" : "UFO: Enemy Unknown", a.text);
    c.frame(56, 98, 208, 14, a.button);
    c.fill(59, 101, 202 * permille / 1000, 8, (uint8_t)(a.button + 1));
    const char *base = strrchr(file ? file : "", '/');
    c.text_in(small, 32, 120, 256, CENTER, base ? base + 1 : "", a.text);
    present(s);
}

void loading_begin(int game) {
    loading_game = game;
    loading_files = 0;
    loading_drawn = 0;
    set_palette(game_art(game));
    screen_name = "XuiLoading";
    draw_loading(nullptr);
}

void loading_end(void) {
    if (loading_game < 0) return;
    /* the bar's end for the next time, when it moved by a tenth */
    int &last = xcfg.load_files[loading_game];
    if (loading_files > 50 && (loading_files > last + last / 10 || loading_files < last - last / 10)) {
        last = loading_files;
        xcfg_save();
    }
    printf("XUI loaded: %d files\n", loading_files);
    loading_game = -1;
    screen_name = nullptr;
}

/* ------------------------------------------------------- the error screen */

/* No card, no game on it, or OpenXcom gave up: nothing from the card to draw
 * with, so the X-COM window in colours of its own and a font in the firmware */
static void text6(Canvas &c, int x, int y, const char *s, uint8_t color, int scale) {
    for (; *s; s++, x += 6 * scale) {
        const unsigned ch = (unsigned char)*s;
        if (ch < 32 || ch > 126) continue;
        const uint8_t *g = font6x8[ch - 32];
        for (int r = 0; r < 8; r++)
            for (int k = 0; k < 6; k++)
                if (g[r] & (0x80 >> k)) c.fill(x + k * scale, y + r * scale, scale, scale, color);
    }
}

static void text6_center(Canvas &c, int y, const char *s, uint8_t color, int scale) {
    text6(c, (W - (int)strlen(s) * 6 * scale) / 2, y, s, color, scale);
}

void fatal_screen(const char *title, const char *line1, const char *line2, bool wait_card) {
    SDL_Surface *s = SDL_SetVideoMode(W, H, 8, SDL_SWSURFACE);
    if (!s) s = SDL_GetVideoSurface();
    /* UFO's window green (a ramp from 16), its yellow text, a dark blue inside */
    static const uint8_t ramp[6][3] = {{176, 252, 220}, {124, 220, 184}, {80, 184, 148}, {48, 148, 112}, {28, 112, 84}, {12, 76, 56}};
    SDL_Color pal[256] = {};
    for (int i = 0; i < 6; i++) pal[16 + i] = SDL_Color{ramp[i][0], ramp[i][1], ramp[i][2], 255};
    pal[1] = SDL_Color{8, 16, 40, 255};
    pal[2] = SDL_Color{252, 236, 92, 255};
    pal[3] = SDL_Color{200, 200, 184, 255};
    SDL_SetColors(s, pal, 0, 256);
    screen_name = "XuiError";
    printf("XUI error: %s: %s %s\n", title, line1 ? line1 : "", line2 ? line2 : "");
    uint32_t tried = now_ms();
    for (;;) {
        if (s) {
            Canvas c{(uint8_t *)s->pixels};
            c.fill(0, 0, W, H, 0);
            c.window(24, 40, 272, 120, 15, nullptr);   /* the rings: 16..18 */
            c.fill(29, 45, 262, 110, 1);
            text6_center(c, 60, title, 2, 2);
            if (line1) text6_center(c, 92, line1, 3, 1);
            if (line2) text6_center(c, 104, line2, 3, 1);
            if (wait_card) text6_center(c, 132, "Waiting for the card...", 2, 1);
            present(s);
        } else {
            sleep_ms(16);
            frank_watchdog_feed();
        }
        port_service();
        /* a card put in: start again with it */
        if (wait_card && now_ms() - tried > 1000) {
            tried = now_ms();
            if (frank_sd_mount() == FR_OK) {
                printf("XUI: a card, restarting\n");
                frank_reboot_clean(false);
            }
        }
    }
}

/* ---------------------------------------------------------------- boot */

int boot_select(int last) {
    Info info;
    board_info(info);
    info.has[0] = game_art(0).ok;
    info.has[1] = game_art(1).ok;
    if (!info.has[0] && !info.has[1]) return -1;   /* OpenXcom says what is missing */
    if (!load_fonts()) return info.has[0] ? 0 : 1;

    int autostart = -1;
    const bool skip = xcfg_take_skip_autostart();
    if (!skip && !strcmp(xcfg.autostart, "xcom1") && info.has[0]) autostart = 0;
    if (!skip && !strcmp(xcfg.autostart, "xcom2") && info.has[1]) autostart = 1;

    SDL_Surface *s = SDL_SetVideoMode(W, H, 8, SDL_SWSURFACE);
    if (!s) return info.has[0] ? 0 : 1;
    int mx = W / 2, my = H / 2;
    SDL_WarpMouse((Uint16)mx, (Uint16)my);

    /* the welcome screen: CONTINUE, Enter, Space; with autostart on, by itself */
    const int welcome_art = info.has[0] ? 0 : 1;
    set_palette(game_art(welcome_art));
    screen_name = "XuiWelcome";
    printf("XUI welcome\n");
    bool pressed = false, touched = false;
    const uint32_t t0 = now_ms();
    for (bool done = false; !done;) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_MOUSEMOTION) {
                /* (the warp to the middle comes as a motion too: not a touch) */
                touched |= e.motion.x != mx || e.motion.y != my;
                mx = e.motion.x;
                my = e.motion.y;
            } else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
                touched = true;
                pressed = welcome_button.hit(e.button.x, e.button.y);
            } else if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT) {
                if (pressed && welcome_button.hit(e.button.x, e.button.y)) done = true;
                pressed = false;
            } else if (e.type == SDL_KEYDOWN) {
                touched = true;
                const SDLKey k = e.key.keysym.sym;
                if (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_SPACE || k == SDLK_ESCAPE) done = true;
            }
        }
        if (autostart >= 0 && !touched && now_ms() - t0 > 1500) done = true;
        Canvas c{(uint8_t *)s->pixels};
        draw_welcome(c, game_art(welcome_art), big, small, info, pressed);
        c.cursor(mx, my, game_art(welcome_art).cursor);
        present(s);
    }

    /* the game selection: the chosen game's picture and colours */
    int chosen = autostart >= 0 ? autostart : last >= 0 && info.has[last] ? last : info.has[0] ? 0 : 1;
    int shown = -1;
    const uint32_t deadline = now_ms() + 3000;
    bool counting = autostart >= 0;
    pressed = false;
    screen_name = "XuiSelect";
    printf("XUI select\n");
    for (int start = -1; start < 0;) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_MOUSEMOTION) {
                if (e.motion.x == mx && e.motion.y == my) continue;
                mx = e.motion.x;
                my = e.motion.y;
                counting = false;
                for (int g = 0; g < 2; g++)
                    if (info.has[g] && select_buttons[g].hit(mx, my)) chosen = g;
            } else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
                counting = false;
                for (int g = 0; g < 2; g++)
                    if (info.has[g] && select_buttons[g].hit(e.button.x, e.button.y)) {
                        chosen = g;
                        pressed = true;
                    }
            } else if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT) {
                if (pressed && select_buttons[chosen].hit(e.button.x, e.button.y)) start = chosen;
                pressed = false;
            } else if (e.type == SDL_KEYDOWN) {
                counting = false;
                const SDLKey k = e.key.keysym.sym;
                if ((k == SDLK_UP || k == SDLK_DOWN) && info.has[chosen ^ 1]) chosen ^= 1;
                else if (k == SDLK_1 && info.has[0]) chosen = 0;
                else if (k == SDLK_2 && info.has[1]) chosen = 1;
                else if (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_SPACE) start = chosen;
            }
        }
        if (counting && now_ms() >= deadline) start = chosen;
        if (chosen != shown) {
            set_palette(game_art(chosen));
            shown = chosen;
        }
        const int left = counting ? (int)((deadline - now_ms() + 999) / 1000) : 0;
        Canvas c{(uint8_t *)s->pixels};
        draw_select(c, game_art(chosen), big, small, info, chosen, pressed, left);
        c.cursor(mx, my, game_art(chosen).cursor);
        present(s);
        if (start >= 0) break;
    }
    xcfg_boot_ok();
    printf("XUI start %s\n", chosen ? "xcom2" : "xcom1");
    loading_begin(chosen);
    return chosen;
}

/* ------------------------------------------------------ the settings model */

enum Kind { K_INT, K_BOOL, K_RADIO };

struct Row {
    const char *label;
    Kind kind;
    int lo, hi;
    const char *const *opts;
    int (*get)(void);
    void (*set)(int);
    const char *help;
    bool (*opt_ok)(int);       /* K_RADIO: the values this board has */
    bool slider;
};

static OpenXcom::Game *G;
static std::string status;
static int game_index(void) { return OpenXcom::Options::getActiveMaster() == "xcom2" ? 1 : 0; }

static void apply_volumes(void) {
    G->setVolume(OpenXcom::Options::soundVolume, OpenXcom::Options::musicVolume, OpenXcom::Options::uiVolume);
}
static int vol16(int v) { return (v + 4) / 8; }

static int get_master(void) { return xcfg.volume; }
static void set_master(int v) { xcfg.volume = v; xcfg_apply(); }
static int get_music(void) { return vol16(OpenXcom::Options::musicVolume); }
static void set_music(int v) { OpenXcom::Options::musicVolume = v * 8; apply_volumes(); }
static int get_sound(void) { return vol16(OpenXcom::Options::soundVolume); }
static void set_sound(int v) { OpenXcom::Options::soundVolume = v * 8; apply_volumes(); }
static int get_ui(void) { return vol16(OpenXcom::Options::uiVolume); }
static void set_ui(int v) { OpenXcom::Options::uiVolume = v * 8; apply_volumes(); }
static int get_stereo(void) { return xcfg.stereo; }
static void set_stereo(int v) { xcfg.stereo = v; }
static int get_device(void) { return xcfg.audio; }
static void set_device(int v) {
    xcfg.audio = v;
    port_audio_switch(v == XCFG_AUDIO_I2S ? FRANK_AUDIO_I2S : FRANK_AUDIO_HDMI);
}
static bool device_ok(int v) {
    return frank_audio_available(v == XCFG_AUDIO_I2S ? FRANK_AUDIO_I2S : FRANK_AUDIO_HDMI);
}
static int get_mouse(void) { return xcfg.mouse_speed; }
static void set_mouse(int v) { xcfg.mouse_speed = v; }
static int get_invy(void) { return xcfg.mouse_invert_y; }
static void set_invy(int v) { xcfg.mouse_invert_y = v; }
static int get_kb(void) { return xcfg.keyboard; }
static void set_kb(int v) { xcfg.keyboard = v; }
static int get_fps(void) { return OpenXcom::Options::fpsCounter ? 1 : 0; }
static void set_fps(int v) {
    OpenXcom::Options::fpsCounter = v != 0;
    G->getFpsCounter()->setVisible(v != 0);
}
static int get_sx(void) { return xcfg.shift_x; }
static void set_sx(int v) { xcfg.shift_x = v; }
static int get_sy(void) { return xcfg.shift_y; }
static void set_sy(int v) { xcfg.shift_y = v; }
static const int cpu_mhz[] = {0, 252, 378, 504};
static const int psram_mhz[] = {0, 84, 100, 133, 166};
static int index_of(const int *a, int n, int v) {
    for (int i = 0; i < n; i++)
        if (a[i] == v) return i;
    return 0;
}
static int get_cpu(void) { return index_of(cpu_mhz, 4, xcfg.cpu_mhz); }
static void set_cpu(int v) { xcfg.cpu_mhz = cpu_mhz[v]; status = "Save, then restart"; }
static int get_psram(void) { return index_of(psram_mhz, 5, xcfg.psram_mhz); }
static void set_psram(int v) { xcfg.psram_mhz = psram_mhz[v]; status = "Save, then restart"; }
static int get_boot(void) { return !strcmp(xcfg.autostart, OpenXcom::Options::getActiveMaster().c_str()); }
static void set_boot(int v) {
    snprintf(xcfg.autostart, sizeof(xcfg.autostart), "%s", v ? OpenXcom::Options::getActiveMaster().c_str() : "");
}

static const char *const stereo_opts[] = {"Stereo", "Swapped", "Mono"};
static const char *const device_opts[] = {"HDMI", "I2S"};
static const char *const kb_opts[] = {"US", "UK", "German", "French"};
static const char *const cpu_opts[] = {"Build", "252 MHz", "378 MHz", "504 MHz"};
static const char *const psram_opts[] = {"Build", "84 MHz", "100 MHz", "133 MHz", "166 MHz"};

static const Row audio_rows[] = {
    {"Master volume", K_INT, 0, 16, nullptr, get_master, set_master, "Everything the board plays", nullptr, true},
    {"Music volume", K_INT, 0, 16, nullptr, get_music, set_music, "The Adlib music", nullptr, true},
    {"Sound volume", K_INT, 0, 16, nullptr, get_sound, set_sound, "The sound effects", nullptr, true},
    {"Interface volume", K_INT, 0, 16, nullptr, get_ui, set_ui, "The buttons' and windows' sounds", nullptr, true},
    {"Output", K_RADIO, 0, 2, stereo_opts, get_stereo, set_stereo, "Swapped: left and right change places\nMono: both the same", nullptr, false},
    {"Device", K_RADIO, 0, 1, device_opts, get_device, set_device, "HDMI: the TV. I2S: the board's DAC", device_ok, false},
};
static const Row controls_rows[] = {
    {"Mouse speed", K_INT, 1, 8, nullptr, get_mouse, set_mouse, "4: as the mouse reports its movement", nullptr, true},
    {"Invert Y", K_BOOL, 0, 1, nullptr, get_invy, set_invy, "The mouse moved up moves the pointer down", nullptr, false},
    {"Keyboard", K_RADIO, 0, 3, kb_opts, get_kb, set_kb, "The keyboard's layout (its letters)", nullptr, false},
};
static const Row display_rows[] = {
    {"FPS counter", K_BOOL, 0, 1, nullptr, get_fps, set_fps, "The frames a second, top left", nullptr, false},
    {"Shift X", K_INT, -16, 16, nullptr, get_sx, set_sx, "For a TV that cuts the edges off", nullptr, false},
    {"Shift Y", K_INT, -20, 20, nullptr, get_sy, set_sy, "For a TV that cuts the edges off", nullptr, false},
};
static const Row system_rows[] = {
    {"CPU", K_RADIO, 0, 3, cpu_opts, get_cpu, set_cpu, "From the next start. One that fails\ngoes back to the build's by itself", nullptr, false},
    {"PSRAM", K_RADIO, 0, 4, psram_opts, get_psram, set_psram, "From the next start", nullptr, false},
    {"Start at boot", K_BOOL, 0, 1, nullptr, get_boot, set_boot, "This game at boot; a key or a click\nwithin 3 s shows the selection", nullptr, false},
};
static const struct { const char *name; const Row *rows; int n; } groups[SET_GROUPS] = {
    {"AUDIO", audio_rows, 6}, {"CONTROLS", controls_rows, 3}, {"DISPLAY", display_rows, 3}, {"SYSTEM", system_rows, 3},
};

static bool opt_ok(const Row &r, int v) { return !r.opt_ok || r.opt_ok(v); }

/* a value one step on (dir -1 or +1), past the values the board lacks */
static void step(const Row &r, int dir) {
    int v = r.get();
    if (r.kind == K_BOOL) {
        r.set(!v);
        return;
    }
    for (int tries = 0; tries <= r.hi - r.lo; tries++) {
        v += dir;
        if (v < r.lo || v > r.hi) {
            if (r.kind != K_RADIO) return;
            v = v < r.lo ? r.hi : r.lo;   /* a choice wraps around */
        }
        if (opt_ok(r, v)) break;
    }
    r.set(v);
}

static void fill_view(SettingsView &v, int group) {
    static const char *const actions[SET_ACTIONS] = {"SAVE", "QUIT TO GAMES", "CLOSE"};
    for (int g = 0; g < SET_GROUPS; g++) v.groups[g] = groups[g].name;
    for (int a = 0; a < SET_ACTIONS; a++) v.actions[a] = actions[a];
    v.game = game_index() ? "Terror From the Deep" : "UFO: Enemy Unknown";
    v.group = group;
    v.nrows = groups[group].n;
    for (int i = 0; i < v.nrows; i++) {
        const Row &r = groups[group].rows[i];
        const int val = r.get();
        char buf[16];
        v.label[i] = r.label;
        v.bar[i] = v.bar_max[i] = 0;
        if (r.kind == K_BOOL) v.value[i] = val ? "On" : "Off";
        else if (r.kind == K_RADIO) v.value[i] = r.opts[val < r.lo ? r.lo : val > r.hi ? r.hi : val];
        else {
            snprintf(buf, sizeof(buf), "%d", val);
            v.value[i] = buf;
            if (r.slider) {
                v.bar[i] = val - r.lo;
                v.bar_max[i] = r.hi - r.lo;
            }
        }
    }
    if (v.row >= v.nrows) v.row = v.nrows - 1;
    const Row &cur = groups[group].rows[v.row < 0 ? 0 : v.row];
    v.help = v.in_rows ? std::string(cur.help) : std::string("Up/Down, Enter: a group   Esc: close");
    v.status = status;
}

/* a dialog over the window until a button or a key: true for OK / YES */
static bool dialog(SDL_Surface *s, const Art &a, const SettingsView &under, const char *title, const char *l1,
                   const char *l2, const char *ok, const char *cancel) {
    int mx, my, pressed = -1;
    SDL_GetMouseState(&mx, &my);
    for (;;) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_MOUSEMOTION) {
                mx = e.motion.x;
                my = e.motion.y;
            } else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
                pressed = -1;
                if (cancel) {
                    for (int b = 0; b < 2; b++)
                        if (dialog_buttons[b].hit(e.button.x, e.button.y)) pressed = b;
                } else if (Rect{120, 118, 80, 18}.hit(e.button.x, e.button.y)) {
                    pressed = 0;
                }
            } else if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT) {
                if (pressed == 0) return true;
                if (pressed == 1) return false;
            } else if (e.type == SDL_KEYDOWN) {
                const SDLKey k = e.key.keysym.sym;
                if (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_y) return true;
                if (k == SDLK_ESCAPE || k == SDLK_n) return !cancel;
            }
        }
        Canvas c{(uint8_t *)s->pixels};
        draw_settings(c, a, big, small, under);
        draw_dialog(c, a, big, small, title, l1, l2, ok, cancel, pressed);
        c.cursor(mx, my, a.cursor);
        present(s);
    }
}

static bool f12_wanted, in_settings;

extern "C" int f12_hook(SDLKey sym, int down) {
    if (sym != SDLK_F12) return 0;
    if (in_settings) return 0;          /* the window's own key: it closes it */
    if (down && G) f12_wanted = true;
    return 1;
}

void settings_attach(OpenXcom::Game *game) {
    G = game;
    FSDL_KeyHook = f12_hook;
}

void settings_poll(void) {
    if (!f12_wanted) return;
    f12_wanted = false;
    if (!G || !load_fonts()) return;
    const Art &a = game_art(game_index());
    if (!a.ok) return;
    SDL_Surface *s = SDL_GetVideoSurface();
    if (!s) return;

    /* the game's palette back afterwards; its next frame draws everything again */
    SDL_Color saved[256];
    memcpy(saved, s->format->palette->colors, sizeof(saved));
    set_palette(a);
    in_settings = true;
    screen_name = "XuiSettings";
    printf("XUI settings\n");
    status.clear();

    SettingsView v;
    int group = 0, mx, my;
    SDL_GetMouseState(&mx, &my);
    for (bool open = true; open;) {
        fill_view(v, group);
        int action = -1;   /* 0 save, 1 quit to the game selection */
        SDL_Event e;
        while (open && action < 0 && SDL_PollEvent(&e)) {
            const Row *rows = groups[group].rows;
            if (e.type == SDL_MOUSEMOTION) {
                mx = e.motion.x;
                my = e.motion.y;
            } else if (e.type == SDL_MOUSEBUTTONDOWN) {
                const int x = e.button.x, y = e.button.y, b = e.button.button;
                status.clear();
                if (b == SDL_BUTTON_RIGHT) {
                    if (v.in_rows) v.in_rows = false;
                    else open = false;
                    continue;
                }
                if (b == SDL_BUTTON_WHEELUP || b == SDL_BUTTON_WHEELDOWN) {
                    if (v.in_rows) step(rows[v.row], b == SDL_BUTTON_WHEELUP ? 1 : -1);
                    continue;
                }
                if (b != SDL_BUTTON_LEFT) continue;
                for (int g = 0; g < SET_GROUPS; g++)
                    if (set_group_buttons[g].hit(x, y)) {
                        group = g;
                        v.row = 0;
                        v.in_rows = true;
                    }
                for (int i = 0; i < groups[group].n; i++)
                    if (set_row_rect(i).hit(x, y)) {
                        v.row = i;
                        v.in_rows = true;
                        const int dir = set_row_arrow(i, x, y);
                        if (dir) step(rows[i], dir);
                        else if (rows[i].kind == K_BOOL) step(rows[i], 1);
                    }
                for (int k = 0; k < SET_ACTIONS; k++)
                    if (set_action_buttons[k].hit(x, y)) v.pressed_action = k;
            } else if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT) {
                const int k = v.pressed_action;
                v.pressed_action = -1;
                if (k >= 0 && set_action_buttons[k].hit(e.button.x, e.button.y)) {
                    if (k < 2) action = k;
                    else open = false;
                }
            } else if (e.type == SDL_KEYDOWN) {
                const SDLKey key = e.key.keysym.sym;
                status.clear();
                if (key == SDLK_F12) {
                    open = false;
                } else if (key == SDLK_ESCAPE) {
                    if (v.in_rows) v.in_rows = false;
                    else open = false;
                } else if (key == SDLK_UP || key == SDLK_DOWN) {
                    const int d = key == SDLK_UP ? -1 : 1;
                    if (v.in_rows) v.row = (v.row + d + groups[group].n) % groups[group].n;
                    else {
                        group = (group + d + SET_GROUPS) % SET_GROUPS;
                        v.row = 0;
                    }
                } else if (key == SDLK_RETURN || key == SDLK_KP_ENTER || (key == SDLK_RIGHT && !v.in_rows)) {
                    if (!v.in_rows) v.in_rows = true;
                    else step(rows[v.row], 1);
                } else if ((key == SDLK_LEFT || key == SDLK_RIGHT) && v.in_rows) {
                    step(rows[v.row], key == SDLK_RIGHT ? 1 : -1);
                } else if (key == SDLK_s) {
                    action = 0;
                } else if (key == SDLK_q) {
                    action = 1;
                }
            }
        }
        if (action == 0) {
            fill_view(v, group);
            OpenXcom::Options::save();
            const bool ok = xcfg_save();
            status = ok ? "Saved to the card" : "The card write failed";
            if (ok) dialog(s, a, v, "SAVED", "The settings are saved", "to the SD card.", "OK", nullptr);
            else dialog(s, a, v, "NOT SAVED", "The SD card write failed:", "is the card in, not locked?", "OK", nullptr);
        } else if (action == 1) {
            fill_view(v, group);
            if (dialog(s, a, v, "QUIT", "Quit to the game selection?", "The game in progress is not saved.", "YES", "NO")) {
                printf("XUI quit to the game selection\n");
                xcfg_skip_autostart_once();
                frank_reboot_clean(false);
            }
        }
        fill_view(v, group);
        Canvas c{(uint8_t *)s->pixels};
        draw_settings(c, a, big, small, v);
        c.cursor(mx, my, a.cursor);
        present(s);
    }
    in_settings = false;
    screen_name = nullptr;
    SDL_SetColors(s, saved, 0, 256);
    printf("XUI settings closed\n");
}

}

extern "C" const char *xui_screen(void) { return xui::screen_name; }

/* fs.c: a file opened; the loading bar moves on, a few times a second */
extern "C" void xui_loading_tick(const char *path) {
    using namespace xui;
    if (loading_game < 0) return;
    loading_files++;
    const uint32_t t = now_ms();
    if (t - loading_drawn < 150) return;
    loading_drawn = t;
    draw_loading(path);
}
