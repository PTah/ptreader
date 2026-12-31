#include "pt_fs.h"

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#ifdef _WIN32
static int utf8_to_wide(const char *u8, wchar_t *w, int wcap) {
    if (!u8 || !w || wcap < 2) {
        return -1;
    }
    if (MultiByteToWideChar(CP_UTF8, 0, u8, -1, w, wcap) <= 0) {
        return -1;
    }
    return 0;
}
#endif

FILE *pt_fopen(const char *path, const char *mode) {
    if (!path || !mode) {
        return NULL;
    }
#ifdef _WIN32
    {
        wchar_t wpath[1024];
        wchar_t wmode[16];
        if (utf8_to_wide(path, wpath, 1024) != 0) {
            return NULL;
        }
        if (MultiByteToWideChar(CP_UTF8, 0, mode, -1, wmode, 16) <= 0) {
            return NULL;
        }
        return _wfopen(wpath, wmode);
    }
#else
    return fopen(path, mode);
#endif
}

int pt_file_exists(const char *path) {
    FILE *f = pt_fopen(path, "rb");
    if (!f) {
        return 0;
    }
    fclose(f);
    return 1;
}

int pt_file_stat(const char *path, long long *size, long long *mtime) {
    if (!path) {
        return -1;
    }
#ifdef _WIN32
    {
        wchar_t wpath[1024];
        WIN32_FILE_ATTRIBUTE_DATA fad;
        ULARGE_INTEGER sz, mt;
        if (utf8_to_wide(path, wpath, 1024) != 0) {
            return -1;
        }
        if (!GetFileAttributesExW(wpath, GetFileExInfoStandard, &fad)) {
            return -1;
        }
        sz.HighPart = fad.nFileSizeHigh;
        sz.LowPart = fad.nFileSizeLow;
        mt.HighPart = fad.ftLastWriteTime.dwHighDateTime;
        mt.LowPart = fad.ftLastWriteTime.dwLowDateTime;
        if (size) {
            *size = (long long)sz.QuadPart;
        }
        if (mtime) {
            /* FILETIME is 100 ns since 1601; convert to unix seconds. */
            *mtime = (long long)((mt.QuadPart - 116444736000000000ULL) / 10000000ULL);
        }
        return 0;
    }
#else
    {
        struct stat st;
        if (stat(path, &st) != 0) {
            return -1;
        }
        if (size) {
            *size = (long long)st.st_size;
        }
        if (mtime) {
            *mtime = (long long)st.st_mtime;
        }
        return 0;
    }
#endif
}

int pt_file_read_all_fs(const char *path, char **buf, size_t *len) {
    FILE *f;
    long long sz = 0;
    char *data;
    size_t got;
    if (!path || !buf || !len) {
        return -1;
    }
    *buf = NULL;
    *len = 0;
    if (pt_file_stat(path, &sz, NULL) != 0 || sz <= 0 || sz > 128LL * 1024 * 1024) {
        return -1;
    }
    f = pt_fopen(path, "rb");
    if (!f) {
        return -1;
    }
    data = (char *)malloc((size_t)sz + 1);
    if (!data) {
        fclose(f);
        return -1;
    }
    got = fread(data, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz) {
        free(data);
        return -1;
    }
    data[got] = '\0';
    *buf = data;
    *len = got;
    return 0;
}
