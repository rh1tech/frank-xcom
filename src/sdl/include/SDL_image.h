/*
 * frank-xcom — SDL_image's loader for BMP and IFF/LBM (src/sdl/img.c)
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include "SDL.h"

#define IMG_Load FIMG_Load
#define IMG_GetError FIMG_GetError

#ifdef __cplusplus
extern "C" {
#endif

SDL_Surface *IMG_Load(const char *file);
const char *IMG_GetError(void);

#ifdef __cplusplus
}
#endif
