/*
 * frank-xcom — a minimal <dirent.h> over FatFs (newlib has none on bare
 * metal); implemented in src/port/fs.c. Board build only.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef XCOM_COMPAT_DIRENT_H
#define XCOM_COMPAT_DIRENT_H

#ifdef __cplusplus
extern "C" {
#endif

#define DT_UNKNOWN 0
#define DT_DIR     4
#define DT_REG     8

struct dirent {
    unsigned char d_type;
    char d_name[256];
};

typedef struct port_dir DIR;

DIR *opendir(const char *path);
struct dirent *readdir(DIR *d);
int closedir(DIR *d);

#ifdef __cplusplus
}
#endif

#endif
