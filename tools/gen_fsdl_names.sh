#!/bin/bash
# frank-xcom — regenerate src/sdl/include/fsdl_names.h from the functions SDL.h declares:
# each SDL_x becomes FSDL_x, so the host build links the subset beside the real SDL2.
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")/../src/sdl/include"
{
    printf '/*\n * frank-xcom — every SDL function of this subset under its own name (FSDL_*),\n'
    printf ' * so the host build links it beside the real SDL2. Generated from SDL.h:\n'
    printf ' *   tools/gen_fsdl_names.sh\n * SPDX-License-Identifier: GPL-3.0-or-later\n */\n#pragma once\n'
    # declarations only ("type SDL_x(" at a line's start), not the macros
    grep -E '^[A-Za-z_][A-Za-z0-9_ *]*[ *]SDL_[A-Za-z0-9_]+\(' SDL.h \
        | grep -oE '\bSDL_[A-Za-z0-9_]+\(' | tr -d '(' | sort -u \
        | sed 's/^SDL_\(.*\)/#define SDL_\1 FSDL_\1/'
} > fsdl_names.h
grep -c '^#define' fsdl_names.h
