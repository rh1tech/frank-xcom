/*
 * frank-xcom — OpenXcom for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * SDL_image's IMG_Load for what OpenXcom does not read itself (it reads PNG
 * with lodepng first): BMP and IFF (ILBM bit planes or PBM chunky, raw or
 * ByteRun1), the LBM pictures of TFTD (palettes, FLOP_INT slides, BACKG).
 * The result is always an 8-bit surface with the file's palette.
 */

#include "SDL.h"
#include "SDL_image.h"

static Uint32 be32(const Uint8 *p) { return (Uint32)p[0] << 24 | (Uint32)p[1] << 16 | (Uint32)p[2] << 8 | p[3]; }
static Uint16 be16(const Uint8 *p) { return (Uint16)(p[0] << 8 | p[1]); }

/* ByteRun1 into out[n]; returns the bytes of src used, or -1 */
static long unpack_byterun1(const Uint8 *src, long avail, Uint8 *out, int n) {
    long i = 0;
    int o = 0;
    while (o < n) {
        if (i >= avail) return -1;
        Sint8 c = (Sint8)src[i++];
        if (c >= 0) {
            int k = c + 1;
            if (i + k > avail || o + k > n) return -1;
            memcpy(out + o, src + i, (size_t)k);
            i += k;
            o += k;
        } else if (c != -128) {
            int k = 1 - c;
            if (i >= avail || o + k > n) return -1;
            memset(out + o, src[i++], (size_t)k);
            o += k;
        }
    }
    return i;
}

static SDL_Surface *load_iff(const Uint8 *buf, long size) {
    if (size < 12 || memcmp(buf, "FORM", 4)) return NULL;
    int pbm = !memcmp(buf + 8, "PBM ", 4);
    if (!pbm && memcmp(buf + 8, "ILBM", 4)) return NULL;
    int w = 0, h = 0, planes = 0, comp = 0, have_bmhd = 0;
    SDL_Color pal[256];
    memset(pal, 0, sizeof(pal));
    const Uint8 *body = NULL;
    long body_len = 0;
    for (long p = 12; p + 8 <= size;) {
        Uint32 len = be32(buf + p + 4);
        const Uint8 *d = buf + p + 8;
        if (p + 8 + (long)len > size) len = (Uint32)(size - p - 8);
        if (!memcmp(buf + p, "BMHD", 4) && len >= 20) {
            w = be16(d);
            h = be16(d + 2);
            planes = d[8];
            comp = d[10];
            have_bmhd = 1;
        } else if (!memcmp(buf + p, "CMAP", 4)) {
            for (Uint32 i = 0; i < len / 3 && i < 256; i++) {
                pal[i].r = d[i * 3];
                pal[i].g = d[i * 3 + 1];
                pal[i].b = d[i * 3 + 2];
                pal[i].unused = 255;
            }
        } else if (!memcmp(buf + p, "BODY", 4)) {
            body = d;
            body_len = (long)len;
        }
        p += 8 + (long)((len + 1) & ~1u);
    }
    if (!have_bmhd || !body || w <= 0 || h <= 0 || planes < 1 || planes > 8 || comp > 1) {
        SDL_SetError("IFF: unsupported picture");
        return NULL;
    }
    SDL_Surface *s = SDL_CreateRGBSurface(0, w, h, 8, 0, 0, 0, 0);
    if (!s) return NULL;
    SDL_SetColors(s, pal, 0, 256);
    int row_bytes = pbm ? (w + 1) & ~1 : ((w + 15) / 16) * 2; /* one plane's row */
    int line = pbm ? row_bytes : row_bytes * planes;
    Uint8 *tmp = (Uint8 *)malloc((size_t)line);
    if (!tmp) {
        SDL_FreeSurface(s);
        return NULL;
    }
    long at = 0;
    for (int y = 0; y < h; y++) {
        if (comp) {
            long used = unpack_byterun1(body + at, body_len - at, tmp, line);
            if (used < 0) break;
            at += used;
        } else {
            if (at + line > body_len) break;
            memcpy(tmp, body + at, (size_t)line);
            at += line;
        }
        Uint8 *dst = (Uint8 *)s->pixels + y * s->pitch;
        if (pbm) {
            memcpy(dst, tmp, (size_t)w);
        } else {
            for (int x = 0; x < w; x++) {
                Uint8 v = 0;
                for (int pl = 0; pl < planes; pl++)
                    if (tmp[pl * row_bytes + (x >> 3)] & (0x80 >> (x & 7))) v |= (Uint8)(1 << pl);
                dst[x] = v;
            }
        }
    }
    free(tmp);
    return s;
}

SDL_Surface *IMG_Load(const char *file) {
    FILE *f = fopen(file, "rb");
    if (!f) {
        SDL_SetError("Couldn't open %s", file);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size < 8) {
        fclose(f);
        SDL_SetError("%s: too short", file);
        return NULL;
    }
    Uint8 head[4];
    if (fread(head, 1, 4, f) != 4) {
        fclose(f);
        return NULL;
    }
    if (head[0] == 'B' && head[1] == 'M') {
        fseek(f, 0, SEEK_SET);
        return SDL_LoadBMP_RW(SDL_RWFromFP(f, 1), 1);
    }
    if (memcmp(head, "FORM", 4)) {
        fclose(f);
        SDL_SetError("%s: not a BMP or IFF picture", file);
        return NULL;
    }
    Uint8 *buf = (Uint8 *)malloc((size_t)size);
    SDL_Surface *s = NULL;
    if (buf) {
        memcpy(buf, head, 4);
        if (fread(buf + 4, 1, (size_t)size - 4, f) == (size_t)size - 4) s = load_iff(buf, size);
        free(buf);
    }
    fclose(f);
    return s;
}

const char *IMG_GetError(void) { return SDL_GetError(); }
