/*
 * frank-xcom — OpenXcom for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * xui: the firmware's own screens in X-COM's look, drawn without OpenXcom's
 * engine (they run before a game is loaded, and over any of its screens):
 * the game's palettes, its BACK01.SCR, OpenXcom's fonts, and the window,
 * button, text and cursor drawn the way OpenXcom's Window, TextButton, Text
 * and Cursor draw them.
 *
 *  - xui_draw.cpp: the canvas, the assets, the widgets (no platform: the
 *    Mac preview tool links it too);
 *  - xui_screens.cpp: the welcome screen, the game selection, the F12
 *    settings window (on the platform: SDL events, the frame buffer).
 */
#pragma once

#include <stdint.h>
#include <string>

namespace xui {

enum { W = 320, H = 200 };

/* ---- the art of one game (UFO or TFTD), from its folder on the card ---- */

struct Art {
    bool ok = false;
    uint8_t rgb[256][3];      ///< PAL_GEOSCAPE with the main menu's BACKPALS block at 224
    uint8_t back[W * H];      ///< GEOGRAPH/BACK01.SCR
    int window = 0, text = 0, button = 0, title = 0, dim = 0, cursor = 252;  ///< colours (interfaces.rul)
};

/// the art from DIR (".../UFO/" or ".../TFTD/"); tftd picks TFTD's colours
bool load_art(Art &art, const std::string &dir, bool tftd);

/* ---- OpenXcom's fonts (common/Language/FontBig.png, FontSmall.png) ---- */

struct Font {
    bool ok = false;
    int cw = 0, ch = 0, spacing = 0;   ///< the cell and the spacing (Font.dat)
    int imgw = 0, imgh = 0;
    uint8_t *img = nullptr;            ///< the PNG's palette indices (1..5 in a glyph)
    int gx[128], gw[128];              ///< each ASCII glyph's left column and width (Font::init)
    int height() const { return ch + spacing; }
};

bool load_font(Font &f, const std::string &png, int cw, int ch, int spacing);
int text_width(const Font &f, const char *s);

/* ---- drawing, into an 8-bit 320x200 canvas ---- */

enum Align { LEFT, CENTER, RIGHT };

struct Canvas {
    uint8_t *px;
    void fill(int x, int y, int w, int h, uint8_t c);
    void pixel(int x, int y, uint8_t c);
    /// Text::draw: each glyph pixel v drawn as color + v * mul
    void text(const Font &f, int x, int y, const char *s, int color, int mul = 1);
    void text_in(const Font &f, int x, int y, int w, Align a, const char *s, int color, int mul = 1);
    /// Window::draw (not thin): five rings, the picture inside them, aligned to the screen
    void window(int x, int y, int w, int h, int color, const uint8_t *back);
    /// TextButton::draw: its rings and face, the label centred; pressed: inverted
    void button(const Font &small, int x, int y, int w, int h, int color, const char *label, bool pressed);
    /// a thin frame and face (TextButton's rings), no label: a value box, a list's well
    void frame(int x, int y, int w, int h, int color);
    /// Cursor::draw: the arrow, 9 x 13, from color up
    void cursor(int x, int y, int color);
    /// every pixel > 0 in the rectangle: p + 2 (mid - p) (Surface::invert)
    void invert(int x, int y, int w, int h, int mid);
    /// the chosen one of a group of buttons: pressed as OpenXcom presses one
    /// (inverted about its face: its edges sunken, every pixel in its ramp)
    /// and its face a step lighter, so it shows from across the room
    void chosen(int x, int y, int w, int h, int color);
    /// each pixel moved off within its 16-colour block (Surface::offsetBlock;
    /// TextList's selected row is the picture under it at -10)
    void offset_block(int x, int y, int w, int h, int off);
};

}

namespace xui {

/* ---- the pages (xui_pages.cpp): drawing only, so the Mac preview tool can
 * draw them too; the platform's loop (xui_screens.cpp) does the rest ---- */

struct Rect {
    int x, y, w, h;
    bool hit(int px, int py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};

struct Info {
    std::string version;      ///< frank-xcom's
    std::string board;        ///< "M2"
    int cpu = 0, psram = 0, flash = 0;
    std::string video;        ///< "HDMI"
    bool has[2] = {false, false};   ///< UFO, TFTD on the card
};

/// the welcome screen; its button
extern const Rect welcome_button;
void draw_welcome(Canvas &c, const Art &art, const Font &big, const Font &small, const Info &info, bool pressed);

/// the game selection: game 0 UFO, 1 TFTD; chosen: the one marked (keys or mouse),
/// pressed: the mouse is down on it; countdown > 0: autostart in that many seconds
extern const Rect select_buttons[2];
void draw_select(Canvas &c, const Art &art, const Font &big, const Font &small, const Info &info,
                 int chosen, bool pressed, int countdown);

}

namespace xui {

/* ---- the F12 settings window (xui_pages.cpp draws it, xui_screens.cpp runs
 * it): the groups as OpenXcom's options screens have their categories, a
 * column of buttons on the left; the group's settings in a frame on the
 * right, the chosen one inverted; a help line; action buttons below ---- */

enum { SET_GROUPS = 4, SET_ACTIONS = 3, SET_ROWS = 8 };

struct SettingsView {
    std::string game;                      ///< "UFO: Enemy Unknown"
    const char *groups[SET_GROUPS];
    const char *actions[SET_ACTIONS];      ///< "SAVE", "QUIT TO GAMES", "CLOSE"
    int group = 0;                         ///< the open group
    bool in_rows = false;                  ///< the keys move in the rows (else in the groups)
    int nrows = 0, row = 0;
    std::string label[SET_ROWS], value[SET_ROWS];
    int bar[SET_ROWS], bar_max[SET_ROWS];  ///< a slider (bar_max > 0): the value's place
    std::string help, status;
    int pressed_action = -1;               ///< the mouse is down on this one
};

extern const Rect set_group_buttons[SET_GROUPS], set_action_buttons[SET_ACTIONS], set_rows_frame;
Rect set_row_rect(int i);
/// the arrows either side of a row's value: -1 the left one, +1 the right one, 0 neither
int set_row_arrow(int i, int x, int y);
void draw_settings(Canvas &c, const Art &art, const Font &big, const Font &small, const SettingsView &v);

/// a small X-COM window over what is there: a title, two lines, one or two buttons
extern const Rect dialog_buttons[2];
void draw_dialog(Canvas &c, const Art &art, const Font &big, const Font &small, const char *title,
                 const char *line1, const char *line2, const char *ok, const char *cancel, int pressed);

}

namespace OpenXcom { class Game; }

namespace xui {
/// the welcome screen and the game selection: 0 UFO, 1 TFTD (-1: neither on
/// the card); last: the game played last (preselected), -1 none
int boot_select(int last);
/// the loading window over OpenXcom's load (begun by boot_select); its end
void loading_begin(int game);
void loading_end(void);
/// an error on the screen, for good (no card: waits for one, then restarts)
[[noreturn]] void fatal_screen(const char *title, const char *line1, const char *line2, bool wait_card);
/// F12 from now on opens the settings window over the game
void settings_attach(OpenXcom::Game *game);
/// at the top of the game's loop: the window, if F12 asked for it
void settings_poll(void);
}

/// the screen of ours that is up ("XuiWelcome", "XuiSelect", "XuiSettings"), or null
extern "C" const char *xui_screen(void);
