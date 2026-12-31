#ifndef PT_AUTHOR_H
#define PT_AUTHOR_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PT_AUTHOR_MAX 128

typedef enum PtAuthorDisplayMode {
    PT_AUTHOR_DISP_GIVEN_SURNAME = 0, /* Михаил Атаманов (default) */
    PT_AUTHOR_DISP_SURNAME_GIVEN = 1, /* Атаманов Михаил */
    PT_AUTHOR_DISP_SURNAME_GIVEN_PATRONYMIC = 2 /* Атаманов Михаил Петрович */
} PtAuthorDisplayMode;

typedef struct PtAuthor {
    char surname[PT_AUTHOR_MAX];
    char given[PT_AUTHOR_MAX];
    char patronymic[PT_AUTHOR_MAX];
    char match_key[PT_AUTHOR_MAX]; /* фамилия|имя, lower, ё->е */
} PtAuthor;

/* Parse free-form author string into structured fields + match_key. */
int pt_author_parse(const char *input, PtAuthor *out);

/* Fill from FB2-like separate fields (any may be NULL/empty). */
int pt_author_from_parts(const char *first_name, const char *middle_name, const char *last_name,
                         PtAuthor *out);

/* Format display string according to mode. Returns bytes written or -1. */
int pt_author_format(const PtAuthor *a, PtAuthorDisplayMode mode, char *buf, size_t buflen);

/* 1 if same person (match_key; patronymic conflict => 0). */
int pt_author_same_person(const PtAuthor *a, const PtAuthor *b);

#ifdef __cplusplus
}
#endif

#endif
