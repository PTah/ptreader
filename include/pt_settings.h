#ifndef PT_SETTINGS_H
#define PT_SETTINGS_H

#include "pt_author.h"
#include "pt_progress.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PT_SET_PATH_MAX 512
#define PT_SET_STR_MAX 128

typedef struct PtSettings {
    PtAuthorDisplayMode author_display;
    char books_root[PT_SET_PATH_MAX];
    char sync_url[PT_SET_STR_MAX];
    char sync_user[PT_SET_STR_MAX];
    char sync_token[PT_SET_STR_MAX];
    char device_name[PT_SET_STR_MAX];
    char last_book[PT_PROGRESS_ID_MAX]; /* document_id последней открытой книги */
    long long last_book_at;            /* unix time of last open / remote last book */
    int font_size;       /* points / logical */
    int brightness_step; /* frontlight delta per swipe, 1..100 */
    int long_press_pages; /* pages per long press of a hardware key */
    int sync_allow_plain_http; /* 0 = HTTPS only (default) */
    int sync_timeout_ms;
} PtSettings;

void pt_settings_defaults(PtSettings *s);
int pt_settings_load(PtSettings *s, const char *path);
int pt_settings_save(const PtSettings *s, const char *path);

/* Config file location next to the executable (Windows) or the PocketBook
 * system directory. Returns bytes written or -1. */
int pt_settings_default_path(char *buf, size_t cap);

/* Resolve path against base_dir unless it is already absolute.
 * Windows: "D:\books", "D:/books", "\\server\share".
 * POSIX:   "/mnt/ext1/Books". */
int pt_settings_resolve(const char *base_dir, const char *path, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif
