/*
 * frank-xcom — OpenXcom for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * POSIX calls OpenXcom makes that newlib on bare metal lacks (board build).
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/types.h>

/* Surface buffers ask for 16 bytes (SSE on the desktop); malloc's 8 do here */
int posix_memalign(void **memptr, size_t alignment, size_t size) {
    (void)alignment;
    void *p = malloc(size ? size : 1);
    if (!p) return ENOMEM;
    *memptr = p;
    return 0;
}

mode_t umask(mode_t mask) {
    (void)mask;
    return 0;
}

/* Unicode::getUtf8Locale asks the shell for "locale -a": there is none */
FILE *popen(const char *command, const char *type) {
    (void)command;
    (void)type;
    errno = ENOSYS;
    return NULL;
}

int pclose(FILE *stream) {
    (void)stream;
    return -1;
}
