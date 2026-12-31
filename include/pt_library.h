#ifndef PT_LIBRARY_H
#define PT_LIBRARY_H

#include "pt_author.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PT_LIB_PATH_MAX 512
#define PT_LIB_TITLE_MAX 256
#define PT_LIB_BOOKS_MAX 4096
#define PT_LIB_AUTHORS_MAX 8

typedef enum PtLibViewMode {
    PT_LIB_VIEW_AUTHORS = 0,
    PT_LIB_VIEW_TITLES = 1,
    PT_LIB_VIEW_SERIES = 2,
    PT_LIB_VIEW_ALL = 3
} PtLibViewMode;

typedef enum PtLibError {
    PT_LIB_OK = 0,
    PT_LIB_ERR_NO_ROOT = 1,   /* books_root is empty */
    PT_LIB_ERR_NOT_FOUND = 2, /* directory does not exist */
    PT_LIB_ERR_DENIED = 3,    /* exists but cannot be read */
    PT_LIB_ERR_EMPTY = 4      /* readable, no FB2/EPUB found */
} PtLibError;

typedef struct PtLibBook {
    char path[PT_LIB_PATH_MAX];
    char title[PT_LIB_TITLE_MAX];
    char series[PT_LIB_TITLE_MAX]; /* чистое имя серии без номера тома */
    int series_num;                 /* number из <sequence>, 0 если нет */
    char doc_id[80];
    PtAuthor authors[PT_LIB_AUTHORS_MAX];
    int author_count;
    long long size;
    long long mtime;
} PtLibBook;

typedef struct PtLibrary {
    PtLibBook books[PT_LIB_BOOKS_MAX];
    int book_count;
    char root[PT_LIB_PATH_MAX];
    PtAuthorDisplayMode author_display;
    /* Diagnostics for the UI: why the scan produced nothing. */
    int last_error; /* PtLibError */
    int dirs_visited;
} PtLibrary;

int pt_library_init(PtLibrary *lib, const char *root);
int pt_library_scan(PtLibrary *lib);
/* Check that root exists and is readable. Returns PtLibError. */
int pt_library_check_root(const char *root);
int pt_library_save_cache(const PtLibrary *lib, const char *cache_path);
int pt_library_load_cache(PtLibrary *lib, const char *cache_path);

/* Fill indices[out_cap] with book indices for view. Returns count. */
int pt_library_list(const PtLibrary *lib, PtLibViewMode view, int *indices, int out_cap);

/* Unique author match_keys for authors view. Returns count of groups written to keys. */
int pt_library_author_keys(const PtLibrary *lib, char keys[][PT_AUTHOR_MAX], int cap);

#ifdef __cplusplus
}
#endif

#endif
