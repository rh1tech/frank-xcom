/*
 * frank-xcom — OpenXcom for RP2350
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * FRANK_HOT_FN(group): an OpenXcom function run every frame for every tile or
 * sprite, put in SRAM on the board (out of the flash's cache, which the
 * sprites and the tiles stream through).
 */
#pragma once

#if defined(FRANK_XCOM) && PICO_ON_DEVICE
#include "pico.h"
#define FRANK_HOT_FN(group) __not_in_flash(group)
#else
#define FRANK_HOT_FN(group)
#endif
