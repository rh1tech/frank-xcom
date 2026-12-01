/*
 * frank-xcom — OpenXcom for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Input from the console, so a script can play with nobody at the board
 * (frank-diablo's harness, cut down). The same on the board and the host.
 *   key NAME [down|up|tap]   SDL 1.2 key names: a, 1, return, escape, space,
 *                            up, f1, lshift, ... (tap: down, then up 60 ms on)
 *   type TEXT                each character tapped
 *   mouse X Y                the pointer to (X, Y) of the 320x200 screen
 *   click X Y [l|r]          move there, press, release 80 ms on
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "SDL.h"
#include "port.h"

typedef struct {
    uint32_t at;   /* ms */
    int kind;      /* 0 key, 1 button, 2 move */
    int a, b, down;
} action_t;

#define QUEUE 64
static action_t queue[QUEUE];
static int queued;

static void push(uint32_t at, int kind, int a, int b, int down) {
    if (queued == QUEUE) return;
    queue[queued++] = (action_t){at, kind, a, b, down};
}

extern Uint16 port_key_char(SDLKey k, int shift);

void port_harness_poll(void) {
    uint32_t now = SDL_GetTicks();
    int i = 0;
    while (i < queued) {
        action_t *x = &queue[i];
        if ((int32_t)(now - x->at) < 0) {
            i++;
            continue;
        }
        if (x->kind == 0) {
            int shift = (SDL_GetModState() & KMOD_SHIFT) != 0 || x->b;
            FSDL_KeyEvent((SDLKey)x->a, x->down, x->down ? port_key_char((SDLKey)x->a, shift) : 0);
        } else if (x->kind == 1) {
            FSDL_MouseButton(x->a, x->down);
        } else {
            FSDL_MouseMotion(x->a, x->b);
        }
        memmove(x, x + 1, (size_t)(queued - i - 1) * sizeof(*x));
        queued--;
    }
}

static const struct {
    const char *name;
    SDLKey key;
} names[] = {
    {"return", SDLK_RETURN}, {"enter", SDLK_RETURN}, {"escape", SDLK_ESCAPE}, {"esc", SDLK_ESCAPE},
    {"space", SDLK_SPACE}, {"tab", SDLK_TAB}, {"backspace", SDLK_BACKSPACE}, {"delete", SDLK_DELETE},
    {"up", SDLK_UP}, {"down", SDLK_DOWN}, {"left", SDLK_LEFT}, {"right", SDLK_RIGHT},
    {"home", SDLK_HOME}, {"end", SDLK_END}, {"pageup", SDLK_PAGEUP}, {"pagedown", SDLK_PAGEDOWN},
    {"insert", SDLK_INSERT}, {"lshift", SDLK_LSHIFT}, {"rshift", SDLK_RSHIFT}, {"lctrl", SDLK_LCTRL},
    {"rctrl", SDLK_RCTRL}, {"lalt", SDLK_LALT}, {"ralt", SDLK_RALT}, {"pause", SDLK_PAUSE},
    {"minus", SDLK_MINUS}, {"equals", SDLK_EQUALS}, {"period", SDLK_PERIOD}, {"comma", SDLK_COMMA},
    {"slash", SDLK_SLASH}, {"plus", SDLK_PLUS},
};

static SDLKey key_named(const char *s) {
    if (s[0] && !s[1]) {
        char c = s[0];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) return (SDLKey)c;
    }
    if ((s[0] == 'f' || s[0] == 'F') && s[1] >= '1' && s[1] <= '9') {
        int n = atoi(s + 1);
        if (n >= 1 && n <= 15) return (SDLKey)(SDLK_F1 + n - 1);
    }
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++)
        if (!strcmp(s, names[i].name)) return names[i].key;
    return SDLK_UNKNOWN;
}

/* the key that types c (US layout), and whether shift is needed */
static SDLKey key_for_char(char c, int *shift) {
    static const char shifted[] = ")!@#$%^&*(";
    *shift = 0;
    if (c >= 'A' && c <= 'Z') {
        *shift = 1;
        return (SDLKey)(c - 'A' + 'a');
    }
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '.' || c == ',' ||
        c == '/' || c == '=')
        return (SDLKey)c;
    const char *p = strchr(shifted, c);
    if (c && p) {
        *shift = 1;
        return (SDLKey)('0' + (p - shifted));
    }
    if (c == '_') {
        *shift = 1;
        return SDLK_MINUS;
    }
    return SDLK_UNKNOWN;
}

int port_harness_command(const char *line) {
    uint32_t now = SDL_GetTicks();
    char name[32], how[8] = "tap";
    int x, y;
    char btn = 'l';
    if (sscanf(line, "key %31s %7s", name, how) >= 1) {
        SDLKey k = key_named(name);
        if (k == SDLK_UNKNOWN) {
            printf("ERR key %s\n", name);
            return 1;
        }
        if (strcmp(how, "up")) push(now, 0, k, 0, 1);
        if (strcmp(how, "down")) push(now + (strcmp(how, "up") ? 60 : 0), 0, k, 0, 0);
        printf("OK key\n");
        return 1;
    }
    if (!strncmp(line, "type ", 5)) {
        uint32_t t = now;
        for (const char *c = line + 5; *c; c++) {
            int shift;
            SDLKey k = key_for_char(*c, &shift);
            if (k == SDLK_UNKNOWN) continue;
            if (shift) push(t, 0, SDLK_LSHIFT, 0, 1);
            push(t + 10, 0, k, shift, 1);
            push(t + 50, 0, k, shift, 0);
            if (shift) push(t + 60, 0, SDLK_LSHIFT, 0, 0);
            t += 80;
        }
        printf("OK type\n");
        return 1;
    }
    if (sscanf(line, "mouse %d %d", &x, &y) == 2) {
        push(now, 2, x, y, 0);
        printf("OK mouse\n");
        return 1;
    }
    if (sscanf(line, "click %d %d %c", &x, &y, &btn) >= 2) {
        int b = btn == 'r' ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
        push(now, 2, x, y, 0);
        push(now + 30, 1, b, 0, 1);
        push(now + 110, 1, b, 0, 0);
        printf("OK click\n");
        return 1;
    }
    return 0;
}
