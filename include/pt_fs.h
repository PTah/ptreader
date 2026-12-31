#ifndef PT_FS_H
#define PT_FS_H

#include <stddef.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Paths in this project are UTF-8. On Windows fopen() uses the ANSI code page,
 * so Cyrillic names never open unless we go through the wide API. */
FILE *pt_fopen(const char *path, const char *mode);
int pt_file_exists(const char *path);
int pt_file_stat(const char *path, long long *size, long long *mtime);
int pt_file_read_all_fs(const char *path, char **buf, size_t *len);

#ifdef __cplusplus
}
#endif

#endif
