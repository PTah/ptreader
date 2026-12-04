#include "pt_library.h"

#include "pt_docid.h"
#include "pt_fb2_meta.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#else
#include <dirent.h>
#include <unistd.h>
#endif

int pt_library_init(PtLibrary *lib, const char *root) {
    if (!lib || !root) {
        return -1;
    }
    memset(lib, 0, sizeof(*lib));
    strncpy(lib->root, root, sizeof(lib->root) - 1);
    lib->author_display = PT_AUTHOR_DISP_GIVEN_SURNAME;
    lib->last_error = PT_LIB_OK;
    return 0;
}

int pt_library_check_root(const char *root) {
#ifdef _WIN32
    DWORD attr;
    wchar_t wroot[PT_LIB_PATH_MAX];
    if (!root || !root[0]) {
        return PT_LIB_ERR_NO_ROOT;
    }
    if (MultiByteToWideChar(CP_UTF8, 0, root, -1, wroot, PT_LIB_PATH_MAX) <= 0) {
        return PT_LIB_ERR_NOT_FOUND;
    }
    attr = GetFileAttributesW(wroot);
    if (attr == INVALID_FILE_ATTRIBUTES) {
        return PT_LIB_ERR_NOT_FOUND;
    }
    if (!(attr & FILE_ATTRIBUTE_DIRECTORY)) {
        return PT_LIB_ERR_NOT_FOUND;
    }
    return PT_LIB_OK;
#else
    struct stat st;
    if (!root || !root[0]) {
        return PT_LIB_ERR_NO_ROOT;
    }
    if (stat(root, &st) != 0) {
        return PT_LIB_ERR_NOT_FOUND;
    }
    if (!S_ISDIR(st.st_mode)) {
        return PT_LIB_ERR_NOT_FOUND;
    }
    if (access(root, R_OK | X_OK) != 0) {
        return PT_LIB_ERR_DENIED;
    }
    return PT_LIB_OK;
#endif
}

static int ends_with_ci(const char *name, const char *suf) {
    size_t n = strlen(name), s = strlen(suf), i;
    if (n < s) {
        return 0;
    }
    for (i = 0; i < s; ++i) {
        char a = name[n - s + i], b = suf[i];
        if (a >= 'A' && a <= 'Z') {
            a = (char)(a - 'A' + 'a');
        }
        if (b >= 'A' && b <= 'Z') {
            b = (char)(b - 'A' + 'a');
        }
        if (a != b) {
            return 0;
        }
    }
    return 1;
}

static int add_fb2(PtLibrary *lib, const char *path) {
    FILE *f;
    char *buf;
    long sz;
    PtFb2Meta meta;
    PtLibBook *b;
    struct stat st;

    if (lib->book_count >= PT_LIB_BOOKS_MAX) {
        return -1;
    }
    f = fopen(path, "rb");
    if (!f) {
        return -1;
    }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    rewind(f);
    if (sz <= 0 || sz > 50 * 1024 * 1024) {
        fclose(f);
        return -1;
    }
    buf = (char *)malloc((size_t)sz + 1);
    if (!buf) {
        fclose(f);
        return -1;
    }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf);
        fclose(f);
        return -1;
    }
    buf[sz] = '\0';
    fclose(f);

    memset(&meta, 0, sizeof(meta));
    pt_fb2_meta_parse(buf, (size_t)sz, &meta);
    free(buf);

    b = &lib->books[lib->book_count];
    memset(b, 0, sizeof(*b));
    strncpy(b->path, path, sizeof(b->path) - 1);
    if (meta.title[0]) {
        strncpy(b->title, meta.title, sizeof(b->title) - 1);
    } else {
        strncpy(b->title, path, sizeof(b->title) - 1);
    }
    b->author_count = meta.author_count;
    if (b->author_count > PT_LIB_AUTHORS_MAX) {
        b->author_count = PT_LIB_AUTHORS_MAX;
    }
    memcpy(b->authors, meta.authors, sizeof(PtAuthor) * (size_t)b->author_count);
    if (meta.series[0]) {
        strncpy(b->series, meta.series, sizeof(b->series) - 1);
        b->series_num = meta.series_number > 0 ? meta.series_number : 0;
    }
    pt_docid_from_file(path, b->doc_id, sizeof(b->doc_id));
    if (stat(path, &st) == 0) {
        b->size = (long long)st.st_size;
        b->mtime = (long long)st.st_mtime;
    }
    lib->book_count++;
    return 0;
}

#ifdef _WIN32
static void scan_dir(PtLibrary *lib, const char *dir, int depth) {
    char pattern[PT_LIB_PATH_MAX];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    wchar_t wpattern[PT_LIB_PATH_MAX];
    if (depth > 24) {
        return;
    }
    snprintf(pattern, sizeof(pattern), "%s\\*", dir);
    if (MultiByteToWideChar(CP_UTF8, 0, pattern, -1, wpattern, PT_LIB_PATH_MAX) <= 0) {
        return;
    }
    h = FindFirstFileW(wpattern, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        return;
    }
    lib->dirs_visited++;
    do {
        char full[PT_LIB_PATH_MAX];
        char name[PT_LIB_PATH_MAX];
        if (fd.cFileName[0] == L'.' &&
            (fd.cFileName[1] == L'\0' || (fd.cFileName[1] == L'.' && fd.cFileName[2] == L'\0'))) {
            continue;
        }
        if (WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, name, PT_LIB_PATH_MAX, NULL, NULL) <=
            0) {
            continue;
        }
        snprintf(full, sizeof(full), "%s\\%s", dir, name);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            scan_dir(lib, full, depth + 1);
        } else if (ends_with_ci(name, ".fb2")) {
            add_fb2(lib, full);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}
#else
static void scan_dir(PtLibrary *lib, const char *dir, int depth) {
    DIR *d;
    struct dirent *e;
    if (depth > 24) {
        return;
    }
    d = opendir(dir);
    if (!d) {
        return;
    }
    lib->dirs_visited++;
    while ((e = readdir(d)) != NULL) {
        char full[PT_LIB_PATH_MAX];
        struct stat st;
        if (e->d_name[0] == '.') {
            continue;
        }
        snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
        if (stat(full, &st) != 0) {
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            scan_dir(lib, full, depth + 1);
        } else if (ends_with_ci(e->d_name, ".fb2")) {
            add_fb2(lib, full);
        }
    }
    closedir(d);
}
#endif

int pt_library_scan(PtLibrary *lib) {
    int rc;
    if (!lib) {
        return -1;
    }
    lib->book_count = 0;
    lib->dirs_visited = 0;
    lib->last_error = PT_LIB_OK;
    if (!lib->root[0]) {
        lib->last_error = PT_LIB_ERR_NO_ROOT;
        return -1;
    }
    rc = pt_library_check_root(lib->root);
    if (rc != PT_LIB_OK) {
        lib->last_error = rc;
        return -1;
    }
    scan_dir(lib, lib->root, 0);
    if (lib->book_count == 0) {
        lib->last_error = PT_LIB_ERR_EMPTY;
    }
    return lib->book_count;
}

int pt_library_save_cache(const PtLibrary *lib, const char *cache_path) {
    FILE *f;
    int i, j;
    if (!lib || !cache_path) {
        return -1;
    }
    f = fopen(cache_path, "wb");
    if (!f) {
        return -1;
    }
    fprintf(f, "{\n  \"root\": \"%s\",\n  \"books\": [\n", lib->root);
    for (i = 0; i < lib->book_count; ++i) {
        const PtLibBook *b = &lib->books[i];
        fprintf(f, "    {\"path\":\"%s\",\"title\":\"%s\",\"doc_id\":\"%s\",\"authors\":[", b->path,
                b->title, b->doc_id);
        for (j = 0; j < b->author_count; ++j) {
            fprintf(f, "%s{\"surname\":\"%s\",\"given\":\"%s\",\"patronymic\":\"%s\",\"match_key\":\"%s\"}",
                    j ? "," : "", b->authors[j].surname, b->authors[j].given, b->authors[j].patronymic,
                    b->authors[j].match_key);
        }
        fprintf(f, "]}%s\n", (i + 1 < lib->book_count) ? "," : "");
    }
    fprintf(f, "  ]\n}\n");
    fclose(f);
    return 0;
}

int pt_library_load_cache(PtLibrary *lib, const char *cache_path) {
    (void)cache_path;
    /* v1: always rescan; cache write is for debug/export */
    if (!lib) {
        return -1;
    }
    return -1;
}

int pt_library_list(const PtLibrary *lib, PtLibViewMode view, int *indices, int out_cap) {
    int i, n = 0;
    if (!lib || !indices || out_cap <= 0) {
        return 0;
    }
    (void)view; /* sorting variants later; all modes return all books for now */
    for (i = 0; i < lib->book_count && n < out_cap; ++i) {
        indices[n++] = i;
    }
    /* titles/all: sort by title bubble for small N */
    if (view == PT_LIB_VIEW_TITLES || view == PT_LIB_VIEW_ALL || view == PT_LIB_VIEW_SERIES) {
        int a, b;
        for (a = 0; a < n; ++a) {
            for (b = a + 1; b < n; ++b) {
                if (strcmp(lib->books[indices[a]].title, lib->books[indices[b]].title) > 0) {
                    int t = indices[a];
                    indices[a] = indices[b];
                    indices[b] = t;
                }
            }
        }
    }
    return n;
}

int pt_library_author_keys(const PtLibrary *lib, char keys[][PT_AUTHOR_MAX], int cap) {
    int i, j, k, n = 0;
    if (!lib || !keys || cap <= 0) {
        return 0;
    }
    for (i = 0; i < lib->book_count; ++i) {
        for (j = 0; j < lib->books[i].author_count; ++j) {
            const char *mk = lib->books[i].authors[j].match_key;
            int found = 0;
            for (k = 0; k < n; ++k) {
                if (strcmp(keys[k], mk) == 0) {
                    found = 1;
                    break;
                }
            }
            if (!found && n < cap && mk[0]) {
                strncpy(keys[n], mk, PT_AUTHOR_MAX - 1);
                keys[n][PT_AUTHOR_MAX - 1] = '\0';
                n++;
            }
        }
    }
    return n;
}
