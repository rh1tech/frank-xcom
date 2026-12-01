/*
 * frank-xcom — OpenXcom for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * xui's pages: the welcome screen and the game selection, laid out as
 * OpenXcom lays out its own full-screen windows (the options screens): one
 * window over the whole screen with the game's picture inside, the title in
 * the big font, the rest in the small one, TextButtons.
 */

#include "xui.h"

#include <cstdio>

namespace xui {

const Rect welcome_button = {100, 168, 120, 18};
const Rect select_buttons[2] = {{48, 62, 224, 22}, {48, 104, 224, 22}};

void draw_welcome(Canvas &c, const Art &art, const Font &big, const Font &small, const Info &info, bool pressed) {
    c.fill(0, 0, W, H, 0);
    c.window(0, 0, W, H, art.window, art.back);
    c.text_in(big, 0, 14, W, CENTER, "X-COM", art.title);
    c.text_in(small, 0, 34, W, CENTER, "UFO: Enemy Unknown and Terror From the Deep", art.text);
    char line[96];
    snprintf(line, sizeof(line), "OpenXcom for RP2350  -  frank-xcom %s", info.version.c_str());
    c.text_in(small, 0, 48, W, CENTER, line, art.text);

    /* the board, in a framed box (a TextButton's rings) */
    c.frame(36, 70, 248, 20, art.button);
    snprintf(line, sizeof(line), "%s   CPU %d   PSRAM %d   FLASH %d   %s", info.board.c_str(), info.cpu, info.psram,
             info.flash, info.video.c_str());
    c.text_in(small, 36, 76, 248, CENTER, line, art.button);

    c.text_in(small, 0, 102, W, CENTER, "UFO: Enemy Unknown (c) 1994 MicroProse", art.text);
    c.text_in(small, 0, 112, W, CENTER, "Terror From the Deep (c) 1995 MicroProse", art.text);
    c.text_in(small, 0, 122, W, CENTER, "OpenXcom (c) 2010-2026 OpenXcom developers", art.text);
    c.text_in(small, 0, 136, W, CENTER, "Port (c) 2026 Mikhail Matveev", art.text);
    c.text_in(small, 0, 146, W, CENTER, "github.com/rh1tech/frank-xcom", art.title);

    const Rect &b = welcome_button;
    c.button(small, b.x, b.y, b.w, b.h, art.button, "CONTINUE", pressed);
}

void draw_select(Canvas &c, const Art &art, const Font &big, const Font &small, const Info &info,
                 int chosen, bool pressed, int countdown) {
    static const char *const names[2] = {"UFO: ENEMY UNKNOWN", "TERROR FROM THE DEEP"};
    static const char *const notes[2] = {"1994   /xcom/UFO", "1995   /xcom/TFTD"};
    c.fill(0, 0, W, H, 0);
    c.window(0, 0, W, H, art.window, art.back);
    c.text_in(big, 0, 18, W, CENTER, "SELECT GAME", art.title);
    for (int g = 0; g < 2; g++) {
        const Rect &b = select_buttons[g];
        /* the chosen one pressed, its face lighter (Canvas::chosen) */
        c.button(small, b.x, b.y, b.w, b.h, art.button, names[g], false);
        if (g == chosen) c.chosen(b.x, b.y, b.w, b.h, art.button);
        c.text_in(small, b.x, b.y + b.h + 4, b.w, CENTER, info.has[g] ? notes[g] : "Not on the card", art.text);
    }
    char line[96];
    if (countdown > 0) {
        snprintf(line, sizeof(line), "Starting %s in %d...", chosen ? "Terror From the Deep" : "UFO: Enemy Unknown",
                 countdown);
        c.text_in(small, 0, 150, W, CENTER, line, art.title);
    }
    c.text_in(small, 0, 166, W, CENTER, "Click a game, or Up/Down and Enter", art.text);
    c.text_in(small, 0, 176, W, CENTER, "In the game, F12 opens the settings", art.text);
}

}

namespace xui {

const Rect set_group_buttons[SET_GROUPS] = {{8, 38, 80, 16}, {8, 58, 80, 16}, {8, 78, 80, 16}, {8, 98, 80, 16}};
const Rect set_action_buttons[SET_ACTIONS] = {{8, 172, 96, 18}, {112, 172, 96, 18}, {216, 172, 96, 18}};
const Rect set_rows_frame = {96, 34, 216, 108};

Rect set_row_rect(int i) { return Rect{set_rows_frame.x + 4, set_rows_frame.y + 5 + i * 12, set_rows_frame.w - 8, 11}; }

/* the value's column: its right part, from 150 px into the frame */
static const int VALUE_X = 96 + 136, VALUE_W = 72;

int set_row_arrow(int i, int x, int y) {
    const Rect r = set_row_rect(i);
    if (!r.hit(x, y)) return 0;
    if (x >= VALUE_X - 8 && x < VALUE_X + VALUE_W / 2) return -1;
    if (x >= VALUE_X + VALUE_W / 2 && x < VALUE_X + VALUE_W + 8) return 1;
    return 0;
}

void draw_settings(Canvas &c, const Art &art, const Font &big, const Font &small, const SettingsView &v) {
    c.fill(0, 0, W, H, 0);
    c.window(0, 0, W, H, art.window, art.back);
    c.text_in(big, 0, 9, W, CENTER, "SETTINGS", art.title);
    c.text_in(small, 0, 25, W, CENTER, v.game.c_str(), art.text);

    for (int g = 0; g < SET_GROUPS; g++) {
        const Rect &b = set_group_buttons[g];
        c.button(small, b.x, b.y, b.w, b.h, art.button, v.groups[g], false);
        if (g == v.group) c.chosen(b.x, b.y, b.w, b.h, art.button);
    }

    /* the rows straight on the picture, as OpenXcom's options lists; the
     * chosen one as a TextList shows it: the picture under it brighter */
    const Rect &f = set_rows_frame;
    if (v.row >= 0 && v.row < v.nrows) {
        const Rect r = set_row_rect(v.row);
        c.offset_block(r.x, r.y, r.w, r.h, v.in_rows ? -10 : -5);
    }
    for (int i = 0; i < v.nrows; i++) {
        const Rect r = set_row_rect(i);
        const int ty = r.y + 2;
        c.text(small, r.x + 4, ty, v.label[i].c_str(), art.button);
        if (v.bar_max[i] > 0) {
            /* a slider: a thin well, its fill up to the value */
            const int bw = VALUE_W - 24, bx = VALUE_X, by = r.y + 3;
            c.fill(bx, by, bw, 5, (uint8_t)(art.button + 5));
            c.fill(bx, by, bw * v.bar[i] / v.bar_max[i], 5, (uint8_t)(art.button + 1));
            c.text_in(small, bx + bw, ty, 24, RIGHT, v.value[i].c_str(), art.title);
        } else {
            c.text_in(small, VALUE_X, ty, VALUE_W, RIGHT, v.value[i].c_str(), art.title);
        }
    }

    /* the help line, or what was just done */
    const std::string &msg = v.status.empty() ? v.help : v.status;
    size_t start = 0;
    for (int line = 0; line < 2 && start < msg.size(); line++) {
        size_t nl = msg.find('\n', start);
        if (nl == std::string::npos) nl = msg.size();
        c.text_in(small, f.x, f.y + f.h + 6 + line * 9, f.w, CENTER, msg.substr(start, nl - start).c_str(), art.text);
        start = nl + 1;
    }

    for (int a = 0; a < SET_ACTIONS; a++) {
        const Rect &b = set_action_buttons[a];
        c.button(small, b.x, b.y, b.w, b.h, art.button, v.actions[a], v.pressed_action == a);
    }
}

const Rect dialog_buttons[2] = {{76, 118, 80, 18}, {164, 118, 80, 18}};

void draw_dialog(Canvas &c, const Art &art, const Font &big, const Font &small, const char *title,
                 const char *line1, const char *line2, const char *ok, const char *cancel, int pressed) {
    c.window(48, 56, 224, 88, art.window, art.back);
    c.text_in(big, 48, 64, 224, CENTER, title, art.title);
    c.text_in(small, 48, 86, 224, CENTER, line1, art.text);
    if (line2) c.text_in(small, 48, 96, 224, CENTER, line2, art.text);
    if (cancel) {
        c.button(small, dialog_buttons[0].x, dialog_buttons[0].y, dialog_buttons[0].w, dialog_buttons[0].h, art.button, ok,
                 pressed == 0);
        c.button(small, dialog_buttons[1].x, dialog_buttons[1].y, dialog_buttons[1].w, dialog_buttons[1].h, art.button,
                 cancel, pressed == 1);
    } else {
        c.button(small, 120, 118, 80, 18, art.button, ok, pressed == 0);
    }
}

}
