#include "pt_settings.h"

#include "pt_fs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

void pt_settings_defaults(PtSettings *s) {
    if (!s) {
        return;
    }
    memset(s, 0, sizeof(*s));
    s->author_display = PT_AUTHOR_DISP_GIVEN_SURNAME;
#ifdef _WIN32
    strncpy(s->books_root, "Books", sizeof(s->books_root) - 1);
#else
    strncpy(s->books_root, "/mnt/ext1/Books", sizeof(s->books_root) - 1);
#endif
    strncpy(s->sync_url, "https://ptsync.papatramp.ru", sizeof(s->sync_url) - 1);
    strncpy(s->device_name, "ptreader", sizeof(s->device_name) - 1);
    s->font_size = 18;
    s->brightness_step = 5;
    s->long_press_pages = 10;
    s->sync_allow_plain_http = 0;
    s->sync_timeout_ms = 8000;
}

static void set_str(char *dst, size_t n, const char *v) {
    strncpy(dst, v, n - 1);
    dst[n - 1] = '\0';
}

static int parse_bool(const char *v) {
    if (!v || !v[0]) {
        return 0;
    }
    if (v[0] == '1' || v[0] == 't' || v[0] == 'T' || v[0] == 'y' || v[0] == 'Y') {
        return 1;
    }
    return atoi(v) != 0;
}

int pt_settings_load(PtSettings *s, const char *path) {
    FILE *f;
    char line[512];
    int first_line = 1;
    if (!s || !path) {
        return -1;
    }
    pt_settings_defaults(s);
    f = pt_fopen(path, "rb");
    if (!f) {
        return -1;
    }
    while (fgets(line, sizeof(line), f)) {
        char *eq;
        char *nl;
        char *key = line;
        /* UTF-8 BOM: редакторы на Windows охотно его добавляют, а из-за него
         * первый ключ читается как "\xEF\xBB\xBFbooks_root" и теряется. */
        if (first_line) {
            first_line = 0;
            if ((unsigned char)key[0] == 0xEF && (unsigned char)key[1] == 0xBB &&
                (unsigned char)key[2] == 0xBF) {
                key += 3;
            }
        }
        eq = strchr(key, '=');
        if (!eq) {
            continue;
        }
        *eq = '\0';
        eq++;
        nl = strchr(eq, '\n');
        if (nl) {
            *nl = '\0';
        }
        nl = strchr(eq, '\r');
        if (nl) {
            *nl = '\0';
        }
        if (strcmp(key, "author_display") == 0) {
            s->author_display = (PtAuthorDisplayMode)atoi(eq);
        } else if (strcmp(key, "books_root") == 0) {
            set_str(s->books_root, sizeof(s->books_root), eq);
        } else if (strcmp(key, "sync_url") == 0) {
            set_str(s->sync_url, sizeof(s->sync_url), eq);
        } else if (strcmp(key, "sync_user") == 0) {
            set_str(s->sync_user, sizeof(s->sync_user), eq);
        } else if (strcmp(key, "sync_token") == 0) {
            set_str(s->sync_token, sizeof(s->sync_token), eq);
        } else if (strcmp(key, "device_name") == 0) {
            set_str(s->device_name, sizeof(s->device_name), eq);
        } else if (strcmp(key, "font_size") == 0) {
            s->font_size = atoi(eq);
        } else if (strcmp(key, "brightness_step") == 0) {
            s->brightness_step = atoi(eq);
        } else if (strcmp(key, "long_press_pages") == 0) {
            s->long_press_pages = atoi(eq);
        } else if (strcmp(key, "sync_allow_plain_http") == 0) {
            s->sync_allow_plain_http = parse_bool(eq);
        } else if (strcmp(key, "sync_timeout_ms") == 0) {
            s->sync_timeout_ms = atoi(eq);
        } else if (strcmp(key, "last_book") == 0) {
            set_str(s->last_book, sizeof(s->last_book), eq);
        } else if (strcmp(key, "last_book_at") == 0) {
            s->last_book_at = atoll(eq);
        }
    }
    fclose(f);
    if (s->font_size < 8) {
        s->font_size = 8;
    }
    if (s->font_size > 96) {
        s->font_size = 96;
    }
    if (s->brightness_step < 1) {
        s->brightness_step = 1;
    }
    if (s->brightness_step > 100) {
        s->brightness_step = 100;
    }
    if (s->long_press_pages < 1) {
        s->long_press_pages = 1;
    }
    return 0;
}

int pt_settings_save(const PtSettings *s, const char *path) {
    FILE *f;
    if (!s || !path) {
        return -1;
    }
    f = pt_fopen(path, "wb");
    if (!f) {
        return -1;
    }
    fprintf(f, "author_display=%d\n", (int)s->author_display);
    fprintf(f, "books_root=%s\n", s->books_root);
    fprintf(f, "sync_url=%s\n", s->sync_url);
    fprintf(f, "sync_user=%s\n", s->sync_user);
    fprintf(f, "sync_token=%s\n", s->sync_token);
    fprintf(f, "device_name=%s\n", s->device_name);
    fprintf(f, "font_size=%d\n", s->font_size);
    fprintf(f, "brightness_step=%d\n", s->brightness_step);
    fprintf(f, "long_press_pages=%d\n", s->long_press_pages);
    fprintf(f, "sync_allow_plain_http=%d\n", s->sync_allow_plain_http);
    fprintf(f, "sync_timeout_ms=%d\n", s->sync_timeout_ms);
    fprintf(f, "last_book=%s\n", s->last_book);
    fprintf(f, "last_book_at=%lld\n", (long long)s->last_book_at);
    fclose(f);
    return 0;
}

int pt_settings_default_path(char *buf, size_t cap) {
    if (!buf || cap < 8) {
        return -1;
    }
#ifdef _WIN32
    {
        wchar_t wpath[MAX_PATH];
        char tmp[MAX_PATH];
        DWORD n = GetModuleFileNameW(NULL, wpath, MAX_PATH);
        char *slash;
        if (n == 0 || n >= MAX_PATH) {
            return -1;
        }
        if (WideCharToMultiByte(CP_UTF8, 0, wpath, -1, tmp, MAX_PATH, NULL, NULL) <= 0) {
            return -1;
        }
        slash = strrchr(tmp, '\\');
        if (!slash) {
            slash = strrchr(tmp, '/');
        }
        if (slash) {
            *(slash + 1) = '\0';
        }
        if (snprintf(buf, cap, "%sptreader.conf", tmp) < 0) {
            return -1;
        }
        return 0;
    }
#else
    if (snprintf(buf, cap, "/mnt/ext1/system/ptreader.conf") < 0) {
        return -1;
    }
    return 0;
#endif
}

int pt_settings_resolve(const char *base_dir, const char *path, char *out, size_t cap) {
    if (!path || !out || cap < 2) {
        return -1;
    }
    if (!path[0]) {
        out[0] = '\0';
        return -1;
    }
#ifdef _WIN32
    {
        int absolute = 0;
        if (path[1] == ':' && (path[2] == '\\' || path[2] == '/')) {
            absolute = 1; /* drive letter */
        } else if ((path[0] == '\\' && path[1] == '\\') || (path[0] == '/' && path[1] == '/')) {
            absolute = 1; /* UNC */
        } else if (path[0] == '\\' || path[0] == '/') {
            absolute = 1; /* root-relative */
        }
        if (absolute || !base_dir || !base_dir[0]) {
            if (snprintf(out, cap, "%s", path) < 0) {
                return -1;
            }
            return 0;
        }
        {
            size_t n = strlen(base_dir);
            int need_sep = n > 0 && base_dir[n - 1] != '\\' && base_dir[n - 1] != '/';
            if (snprintf(out, cap, need_sep ? "%s\\%s" : "%s%s", base_dir, path) < 0) {
                return -1;
            }
        }
        return 0;
    }
#else
    if (path[0] == '/' || !base_dir || !base_dir[0]) {
        if (snprintf(out, cap, "%s", path) < 0) {
            return -1;
        }
        return 0;
    }
    {
        size_t n = strlen(base_dir);
        int need_sep = n > 0 && base_dir[n - 1] != '/';
        if (snprintf(out, cap, need_sep ? "%s/%s" : "%s%s", base_dir, path) < 0) {
            return -1;
        }
    }
    return 0;
#endif
}
