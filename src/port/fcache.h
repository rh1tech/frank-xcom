/*
 * frank-xcom — OpenXcom for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The flash asset cache: converted sprites and tiles written to flash once
 * and used in place (XIP), so the 8 MB of PSRAM holds only what changes.
 * The board's fcache.c; the host build emulates it in RAM.
 */

#ifndef XCOM_FCACHE_H
#define XCOM_FCACHE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The cached copy of KEY (size in *size), or NULL. It is in use from now
 * on, until free()/delete of the pointer (fcache_release). */
const void *fcache_get(const char *key, uint32_t *size);
/* Writes DATA under KEY; the flash copy (in use), or NULL when it does not
 * fit (the caller keeps its RAM copy). */
const void *fcache_put(const char *key, const void *data, uint32_t size);
/* An entry written in pieces, for data too big to hold in RAM at once:
 * begin with an upper bound of the size, write the pieces, patch bytes of
 * the first sector (offset from the data start, < 4000) if needed, finish.
 * Only one at a time; abort drops it. */
bool fcache_begin(const char *key, uint32_t max_size);
bool fcache_write(const void *data, uint32_t size);
void fcache_patch(uint32_t offset, const void *data, uint32_t size);
const void *fcache_finish(uint32_t *size);
void fcache_abort(void);
/* p is inside the cache (free() and delete must leave it alone) */
bool fcache_owns(const void *p);
void fcache_release(const void *p);
/* at boot: reads the index; game_id tells apart the MPQs (their size) */
void fcache_init(uint32_t game_id);
void fcache_report(void);
/* "fcache wipe": forget every entry (they are rewritten as needed) */
void fcache_wipe(void);

#ifdef __cplusplus
}
#endif

#endif /* XCOM_FCACHE_H */
