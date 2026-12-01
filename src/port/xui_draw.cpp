/*
 * frank-xcom — OpenXcom for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * xui's drawing: the canvas, the assets, the widgets (see xui.h). The
 * widgets are OpenXcom's, drawn the same way: Window::draw, TextButton::draw,
 * Text::draw (PaletteShift), Cursor::draw, Surface::invert.
 */

#include "xui.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "../../openxcom/src/lodepng.h"

namespace xui {

/* ---- files ---- */

static bool read_file(const std::string &path, std::vector<uint8_t> &out, size_t want = 0) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    out.clear();
    uint8_t buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        out.insert(out.end(), buf, buf + n);
        if (want && out.size() >= want) break;
    }
    fclose(f);
    return !out.empty();
}

/* the colours of the main menu (standard/xcom?/interfaces.rul: mainMenu) and
 * the BACKPALS block its palette element names */
bool load_art(Art &art, const std::string &dir, bool tftd) {
    art.ok = false;
    std::vector<uint8_t> pal, backpals, back;
    if (!read_file(dir + "GEODATA/PALETTES.DAT", pal, 768) || pal.size() < 768) return false;
    if (!read_file(dir + "GEODATA/BACKPALS.DAT", backpals) || backpals.size() < 128 * 3) return false;
    if (!read_file(dir + "GEOGRAPH/BACK01.SCR", back) || back.size() < (size_t)(W * H)) return false;
    for (int i = 0; i < 256; i++)             /* PAL_GEOSCAPE: palette 0, 6-bit (Palette::loadDat) */
        for (int k = 0; k < 3; k++) art.rgb[i][k] = (uint8_t)(pal[i * 3 + k] * 4);
    const int block = tftd ? 4 : 0;           /* the mainMenu palette element */
    for (int i = 0; i < 16; i++)
        for (int k = 0; k < 3; k++) art.rgb[224 + i][k] = (uint8_t)(backpals[(block * 16 + i) * 3 + k] * 4);
    memcpy(art.back, &back[0], W * H);
    if (tftd) {
        art.window = 1; art.button = 1; art.text = 1; art.title = 1; art.dim = 0x20;
    } else {
        art.window = 133; art.button = 133; art.text = 138; art.title = 138; art.dim = 133;
    }
    art.cursor = 252;                         /* Mod::GEOSCAPE_CURSOR */
    art.ok = true;
    return true;
}

/* ---- fonts: Font::load and Font::init, for ASCII ---- */

bool load_font(Font &f, const std::string &png, int cw, int ch, int spacing) {
    f.ok = false;
    std::vector<uint8_t> file;
    if (!read_file(png, file)) return false;
    unsigned w = 0, h = 0;
    lodepng::State state;
    state.decoder.color_convert = 0;          /* the palette indices as they are */
    std::vector<unsigned char> image;
    if (lodepng::decode(image, w, h, state, file) || state.info_png.color.colortype != LCT_PALETTE ||
        state.info_png.color.bitdepth != 8)
        return false;
    free(f.img);
    f.img = (uint8_t *)malloc(w * h);
    if (!f.img) return false;
    memcpy(f.img, &image[0], w * h);
    f.imgw = (int)w;
    f.imgh = (int)h;
    f.cw = cw;
    f.ch = ch;
    f.spacing = spacing;
    /* the sheet holds "!\"#...~" first (Font.dat), a cell each, left to right */
    const int per_row = f.imgw / cw;
    for (int c = 0; c < 128; c++) {
        f.gx[c] = -1;
        f.gw[c] = 0;
        if (c < 33 || c > 126) continue;
        const int i = c - 33, sx = i % per_row * cw, sy = i / per_row * ch;
        if (sy + ch > f.imgh) continue;
        int left = -1, right = -1;
        for (int x = sx; x < sx + cw && left < 0; x++)
            for (int y = sy; y < sy + ch; y++)
                if (f.img[y * f.imgw + x]) { left = x; break; }
        for (int x = sx + cw - 1; x >= sx && right < 0; x--)
            for (int y = sy; y < sy + ch; y++)
                if (f.img[y * f.imgw + x]) { right = x; break; }
        if (left < 0) continue;
        f.gx[c] = left;
        f.gw[c] = right - left + 1;
    }
    f.ok = true;
    return true;
}

/* Font::getCharSize: a glyph's width and the spacing; a space half a cell */
static int char_w(const Font &f, unsigned char c) {
    if (c == ' ') return f.cw / 2;
    if (c >= 128 || f.gx[c] < 0) c = '?';
    return f.gw[c] + f.spacing;
}

int text_width(const Font &f, const char *s) {
    int w = 0;
    for (; *s; s++) w += char_w(f, (unsigned char)*s);
    return w;
}

/* ---- the canvas ---- */

void Canvas::fill(int x, int y, int w, int h, uint8_t c) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > W) w = W - x;
    if (y + h > H) h = H - y;
    for (int j = 0; j < h; j++) memset(px + (y + j) * W + x, c, w > 0 ? w : 0);
}

void Canvas::pixel(int x, int y, uint8_t c) {
    if (x >= 0 && y >= 0 && x < W && y < H) px[y * W + x] = c;
}

void Canvas::text(const Font &f, int x, int y, const char *s, int color, int mul) {
    if (!f.ok) return;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == ' ') { x += char_w(f, c); continue; }
        if (c >= 128 || f.gx[c] < 0) c = '?';
        const int i = c - 33, per_row = f.imgw / f.cw, sy = i / per_row * f.ch;
        for (int r = 0; r < f.ch; r++) {
            const uint8_t *g = f.img + (sy + r) * f.imgw + f.gx[c];
            for (int k = 0; k < f.gw[c]; k++)
                if (g[k]) pixel(x + k, y + r, (uint8_t)(color + g[k] * mul));
        }
        x += char_w(f, c);
    }
}

void Canvas::text_in(const Font &f, int x, int y, int w, Align a, const char *s, int color, int mul) {
    const int tw = text_width(f, s);
    const int dx = a == CENTER ? (w - tw) / 2 : a == RIGHT ? w - tw : 0;
    text(f, x + dx, y, s, color, mul);
}

void Canvas::window(int x, int y, int w, int h, int color, const uint8_t *back) {
    int c = color + 3;
    int sx = 0, sy = 0, sw = w, sh = h;
    for (int i = 0; i < 5; i++) {
        fill(x + sx, y + sy, sw, sh, (uint8_t)c);
        c += i < 2 ? -1 : 1;
        sx++;
        sy++;
        sw = sw >= 2 ? sw - 2 : 1;
        sh = sh >= 2 ? sh - 2 : 1;
    }
    if (!back) return;
    for (int j = 0; j < sh; j++)
        memcpy(px + (y + sy + j) * W + x + sx, back + (y + sy + j) * W + x + sx, sw);
}

void Canvas::frame(int x, int y, int w, int h, int color) {
    int c = color + 1;
    int sx = 0, sy = 0, sw = w, sh = h;
    for (int i = 0; i < 5; i++) {
        fill(x + sx, y + sy, sw, sh, (uint8_t)c);
        if (i % 2 == 0) { sx++; sy++; }
        sw--;
        sh--;
        switch (i) {
        case 0: c = color + 5; pixel(x + sw, y, (uint8_t)c); break;
        case 1: c = color + 2; break;
        case 2: c = color + 4; pixel(x + sw + 1, y + 1, (uint8_t)c); break;
        case 3: c = color + 3; break;
        }
    }
}

void Canvas::button(const Font &small, int x, int y, int w, int h, int color, const char *label, bool pressed) {
    frame(x, y, w, h, color);
    /* Text: centred, in the middle (ceil), the button's colour */
    const int th = small.height();
    const int ty = y + (h - th + 1) / 2;
    text_in(small, x, ty, w, CENTER, label, color);
    if (pressed) invert(x, y, w, h, color + 3);
}

void Canvas::invert(int x, int y, int w, int h, int mid) {
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++) {
            if (i < 0 || j < 0 || i >= W || j >= H) continue;
            uint8_t &p = px[j * W + i];
            if (p) p = (uint8_t)(p + 2 * (mid - p));
        }
}

void Canvas::chosen(int x, int y, int w, int h, int color) {
    invert(x, y, w, h, color + 3);
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++)
            if (i >= 0 && j >= 0 && i < W && j < H && px[j * W + i] == color + 3) px[j * W + i] = (uint8_t)(color + 2);
}

void Canvas::offset_block(int x, int y, int w, int h, int off) {
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++) {
            if (i < 0 || j < 0 || i >= W || j >= H) continue;
            uint8_t &p = px[j * W + i];
            const int lo = p / 16 * 16, hi = lo + 16;
            int v = p + off;
            if (v < lo) v = lo;
            else if (v > hi) v = hi;
            p = (uint8_t)v;
        }
}

/* Cursor::draw on a 9 x 13 surface: four lines down and four diagonals, each
 * pass one colour on, then the tip's pixel */
void Canvas::cursor(int x, int y, int color) {
    int c = color, x1 = 0, y1 = 0, x2 = 8, y2 = 12;
    for (int i = 0; i < 4; i++) {
        for (int yy = y1; yy <= y2; yy++) pixel(x + x1, y + yy, (uint8_t)c);       /* drawLine(x1,y1,x1,y2) */
        /* drawLine(x1, y1, x2, 8): Bresenham, as SDL_gfx's lineColor */
        int ax = x1, ay = y1, bx = x2, by = 8;
        int dx = abs(bx - ax), dy = -abs(by - ay), sxs = ax < bx ? 1 : -1, sys = ay < by ? 1 : -1, err = dx + dy;
        for (;;) {
            pixel(x + ax, y + ay, (uint8_t)c);
            if (ax == bx && ay == by) break;
            const int e2 = 2 * err;
            if (e2 >= dy) { err += dy; ax += sxs; }
            if (e2 <= dx) { err += dx; ay += sys; }
        }
        x1++;
        y1 += 2;
        y2--;
        x2--;
        c++;
    }
    pixel(x + 4, y + 8, (uint8_t)(c - 1));
}

}
