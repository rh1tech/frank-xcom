/*
 * frank-xcom — OpenXcom for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * newlib file syscalls on FatFs (frank-diablo's dx_fs.c, from frank-quake2's
 * q2_fs.c), read and write: OpenXcom keeps its fstream, stdio, opendir and
 * stat. Paths are FatFs paths ("/xcom/UFO/GEODATA/WORLD.DAT"); a trailing
 * '/' is dropped (OpenXcom's folder names end in one, FatFs's do not).
 *
 * Read-only files over 64 KB get a FatFs fast-seek cluster map (the CATs are
 * read at random offsets). Reads go straight into the caller's buffer, PSRAM
 * included: frank-sdk's card driver bounces DMA through SRAM.
 *
 * Core 0 only: FatFs is built without locks.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "ff.h" /* its directory type is FFDIR: no clash with <dirent.h> */
#include <dirent.h>
#include "pico/stdio.h"
#include "pico/time.h"
#include "port.h"

#define PATH_BUF 256

/* path without the trailing '/' (but "/" stays) */
static const char *norm(const char *in, char *out) {
    size_t n = strlen(in);
    if (n >= PATH_BUF) n = PATH_BUF - 1;
    memcpy(out, in, n);
    while (n > 1 && out[n - 1] == '/') n--;
    out[n] = 0;
    return out;
}

static time_t fat_time(WORD date, WORD tm) {
    struct tm t;
    memset(&t, 0, sizeof(t));
    t.tm_year = (date >> 9) + 80;
    t.tm_mon = ((date >> 5) & 15) - 1;
    t.tm_mday = date & 31;
    t.tm_hour = tm >> 11;
    t.tm_min = (tm >> 5) & 63;
    t.tm_sec = (tm & 31) * 2;
    return mktime(&t);
}

#define FIRST_FD   3
#define MAX_FILES  12 /* OpenXcom keeps few open: a CAT, a ruleset, a save, the log */
#define CLMT_WORDS 32 /* a contiguous file needs 4; fragmented ones get a heap map */

typedef struct {
    FIL fil;
    DWORD clmt[CLMT_WORDS];
    DWORD *big_clmt;
    bool used;
} qfile_t;

/* in PSRAM: SRAM is short, and with FF_FS_TINY these are bookkeeping only
 * (the sectors go through the volume's window, in SRAM) */
static qfile_t files[MAX_FILES] __attribute__((section(".psram_bss")));

static qfile_t *file_of(int fd) {
    int i = fd - FIRST_FD;
    return (i >= 0 && i < MAX_FILES && files[i].used) ? &files[i] : NULL;
}

static int fr_errno(FRESULT fr) {
    switch (fr) {
    case FR_OK: return 0;
    case FR_NO_FILE:
    case FR_NO_PATH:
    case FR_INVALID_NAME: return ENOENT;
    case FR_DENIED:
    case FR_WRITE_PROTECTED: return EACCES;
    case FR_EXIST: return EEXIST;
    case FR_TOO_MANY_OPEN_FILES: return EMFILE;
    case FR_NOT_ENOUGH_CORE: return ENOMEM;
    default: return EIO;
    }
}

/* Fast seek for a file opened read-only; harmless if it fails. */
static void map_clusters(qfile_t *f) {
    f->clmt[0] = CLMT_WORDS;
    f->fil.cltbl = f->clmt;
    FRESULT fr = f_lseek(&f->fil, CREATE_LINKMAP);
    if (fr == FR_NOT_ENOUGH_CORE) {
        DWORD need = f->clmt[0];
        f->big_clmt = malloc(need * sizeof(DWORD));
        if (f->big_clmt) {
            f->big_clmt[0] = need;
            f->fil.cltbl = f->big_clmt;
            fr = f_lseek(&f->fil, CREATE_LINKMAP);
        }
    }
    if (fr != FR_OK) {
        f->fil.cltbl = NULL;
        free(f->big_clmt);
        f->big_clmt = NULL;
    }
}

/* "~C fstrace~" (trace builds): every open and stat on the console */
int port_fs_trace;

void xui_loading_tick(const char *path);   /* xui_screens.cpp: the loading bar */

int _open(const char *fn, int oflag, ...) {
    if (port_fs_trace) printf("FS open %s\n", fn);
    xui_loading_tick(fn);
    int i;
    for (i = 0; i < MAX_FILES && files[i].used; i++)
        ;
    if (i == MAX_FILES) {
        errno = EMFILE;
        return -1;
    }
    qfile_t *f = &files[i];
    BYTE mode;
    switch (oflag & O_ACCMODE) {
    case O_RDONLY: mode = FA_READ; break;
    case O_WRONLY: mode = FA_WRITE; break;
    default: mode = FA_READ | FA_WRITE; break;
    }
    if (oflag & O_CREAT) {
        if (oflag & O_EXCL) mode |= FA_CREATE_NEW;
        else if (oflag & O_TRUNC) mode |= FA_CREATE_ALWAYS;
        else mode |= FA_OPEN_ALWAYS;
    } else if (oflag & O_TRUNC) {
        mode |= FA_CREATE_ALWAYS;
    }
    if (oflag & O_APPEND) mode |= FA_OPEN_APPEND;

    memset(f, 0, sizeof(*f));
    char p[PATH_BUF];
    FRESULT fr = f_open(&f->fil, norm(fn, p), mode);
    if (fr != FR_OK) {
        errno = fr_errno(fr);
        return -1;
    }
    f->used = true;
    if (mode == FA_READ && f_size(&f->fil) > 64 * 1024) map_clusters(f);
    return FIRST_FD + i;
}

int _close(int fd) {
    qfile_t *f = file_of(fd);
    if (!f) {
        errno = EBADF;
        return -1;
    }
    FRESULT fr = f_close(&f->fil);
    free(f->big_clmt);
    f->big_clmt = NULL;
    f->used = false;
    if (fr != FR_OK) {
        errno = fr_errno(fr);
        return -1;
    }
    return 0;
}

int _read(int fd, char *buf, int len) {
    port_service(); /* the loads read for many seconds: watchdog, console, sound */
    if (fd == 0) return stdio_get_until(buf, len, at_the_end_of_time);
    qfile_t *f = file_of(fd);
    if (!f) {
        errno = EBADF;
        return -1;
    }
    UINT got = 0;
    FRESULT fr = f_read(&f->fil, buf, (UINT)len, &got);
    if (fr != FR_OK) {
        errno = fr_errno(fr);
        return -1;
    }
    return (int)got;
}

int _write(int fd, char *buf, int len) {
    if (fd == 1 || fd == 2) {
        stdio_put_string(buf, len, false, true);
        return len;
    }
    qfile_t *f = file_of(fd);
    if (!f) {
        errno = EBADF;
        return -1;
    }
    UINT put = 0;
    FRESULT fr = f_write(&f->fil, buf, (UINT)len, &put);
    if (fr != FR_OK) {
        errno = fr_errno(fr);
        return -1;
    }
    return (int)put;
}

off_t _lseek(int fd, off_t off, int whence) {
    qfile_t *f = file_of(fd);
    if (!f) {
        errno = EBADF;
        return -1;
    }
    int64_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? (int64_t)f_tell(&f->fil) : (int64_t)f_size(&f->fil);
    int64_t p = base + off;
    if (p < 0) {
        errno = EINVAL;
        return -1;
    }
    /* a fast-seek map cannot extend the file: seeking past the end of a
     * read-only file only has to fail the next read, as it does */
    if (f->fil.cltbl && p > (int64_t)f_size(&f->fil)) p = (int64_t)f_size(&f->fil);
    FRESULT fr = f_lseek(&f->fil, (FSIZE_t)p);
    if (fr != FR_OK) {
        errno = fr_errno(fr);
        return -1;
    }
    return (off_t)p;
}

int _fstat(int fd, struct stat *st) {
    memset(st, 0, sizeof(*st));
    if (fd < FIRST_FD) {
        st->st_mode = S_IFCHR;
        return 0;
    }
    qfile_t *f = file_of(fd);
    if (!f) {
        errno = EBADF;
        return -1;
    }
    st->st_mode = S_IFREG;
    st->st_size = (off_t)f_size(&f->fil);
    st->st_blksize = 512;
    return 0;
}

int _isatty(int fd) {
    return fd >= 0 && fd < FIRST_FD;
}

int _stat(const char *path, struct stat *st) {
    if (port_fs_trace) printf("FS stat %s\n", path);
    FILINFO fi;
    memset(st, 0, sizeof(*st));
    port_service();
    char p[PATH_BUF];
    norm(path, p);
    if (!strcmp(p, "/")) { /* the root has no directory entry */
        st->st_mode = S_IFDIR;
        return 0;
    }
    FRESULT fr = f_stat(p, &fi);
    if (fr != FR_OK) {
        errno = fr_errno(fr);
        return -1;
    }
    st->st_mode = (fi.fattrib & AM_DIR) ? S_IFDIR : S_IFREG;
    st->st_size = (off_t)fi.fsize;
    st->st_mtime = fat_time(fi.fdate, fi.ftime);
    return 0;
}

int stat(const char *path, struct stat *st) {
    return _stat(path, st);
}

int access(const char *path, int mode) {
    struct stat st;
    (void)mode;
    return _stat(path, &st);
}

int truncate(const char *path, off_t length) {
    static FIL f;
    char p[PATH_BUF];
    FRESULT fr = f_open(&f, norm(path, p), FA_WRITE);
    if (fr == FR_OK) fr = f_lseek(&f, (FSIZE_t)length);
    if (fr == FR_OK) fr = f_truncate(&f);
    f_close(&f);
    if (fr != FR_OK) {
        errno = fr_errno(fr);
        return -1;
    }
    return 0;
}

int ftruncate(int fd, off_t length) {
    qfile_t *f = file_of(fd);
    if (!f) {
        errno = EBADF;
        return -1;
    }
    FSIZE_t pos = f_tell(&f->fil);
    FRESULT fr = f_lseek(&f->fil, (FSIZE_t)length);
    if (fr == FR_OK) fr = f_truncate(&f->fil);
    f_lseek(&f->fil, pos < (FSIZE_t)length ? pos : (FSIZE_t)length);
    if (fr != FR_OK) {
        errno = fr_errno(fr);
        return -1;
    }
    return 0;
}

int _unlink(const char *path) {
    char p[PATH_BUF];
    FRESULT fr = f_unlink(norm(path, p));
    if (fr != FR_OK) {
        errno = fr_errno(fr);
        return -1;
    }
    return 0;
}

int _rename(const char *from, const char *to) {
    char a[PATH_BUF], b[PATH_BUF];
    norm(from, a);
    norm(to, b);
    f_unlink(b); /* POSIX rename replaces the target, FatFs does not */
    FRESULT fr = f_rename(a, b);
    if (fr != FR_OK) {
        errno = fr_errno(fr);
        return -1;
    }
    return 0;
}

int rename(const char *from, const char *to) {
    return _rename(from, to);
}

int remove(const char *path) {
    return _unlink(path);
}

int unlink(const char *path) {
    return _unlink(path);
}

int mkdir(const char *path, mode_t mode) {
    (void)mode;
    char p[PATH_BUF];
    FRESULT fr = f_mkdir(norm(path, p));
    if (fr != FR_OK) {
        errno = fr_errno(fr);
        return -1;
    }
    return 0;
}

/* ---- directories (CrossPlatform::getFolderContents: data, mods, saves) ---- */

struct port_dir {
    FFDIR dir;
    struct dirent ent;
};

DIR *opendir(const char *path) {
    struct port_dir *d = malloc(sizeof(*d));
    if (!d) {
        errno = ENOMEM;
        return NULL;
    }
    char p[PATH_BUF];
    FRESULT fr = f_opendir(&d->dir, norm(path, p));
    if (fr != FR_OK) {
        free(d);
        errno = fr_errno(fr);
        return NULL;
    }
    return d;
}

struct dirent *readdir(DIR *d) {
    port_service(); /* FileMap walks every folder: thousands of entries */
    FILINFO fi;
    if (f_readdir(&d->dir, &fi) != FR_OK || !fi.fname[0]) return NULL;
    d->ent.d_type = (fi.fattrib & AM_DIR) ? DT_DIR : DT_REG;
    strncpy(d->ent.d_name, fi.fname, sizeof(d->ent.d_name) - 1);
    d->ent.d_name[sizeof(d->ent.d_name) - 1] = 0;
    return &d->ent;
}

int closedir(DIR *d) {
    f_closedir(&d->dir);
    free(d);
    return 0;
}


int fsync(int fd) {
    qfile_t *f = file_of(fd);
    if (!f) {
        errno = EBADF;
        return -1;
    }
    return f_sync(&f->fil) == FR_OK ? 0 : -1;
}

void port_fs_init(void) {
    memset(files, 0, sizeof(files));
}
