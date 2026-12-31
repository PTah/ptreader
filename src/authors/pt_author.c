#include "pt_author.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* Defined below; used by pt_author_from_parts. */
int pt_author_parse(const char *input, PtAuthor *out);

static void pt_tolower_ru(char *s) {
    unsigned char *p = (unsigned char *)s;
    while (*p) {
        if (*p >= 'A' && *p <= 'Z') {
            *p = (unsigned char)(*p - 'A' + 'a');
            ++p;
            continue;
        }
        /* UTF-8 Cyrillic */
        if (p[0] == 0xD0 && p[1]) {
            if (p[1] == 0x81) { /* Ё -> ё */
                p[0] = 0xD1;
                p[1] = 0x91;
                p += 2;
                continue;
            }
            if (p[1] >= 0x90 && p[1] <= 0x9F) { /* А-П -> а-п */
                p[1] = (unsigned char)(p[1] + 0x20);
                p += 2;
                continue;
            }
            if (p[1] >= 0xA0 && p[1] <= 0xAF) { /* Р-Я -> р-я */
                p[0] = 0xD1;
                p[1] = (unsigned char)(p[1] - 0x20);
                p += 2;
                continue;
            }
        }
        /* skip continuation / other */
        if ((*p & 0x80) == 0) {
            ++p;
        } else if ((*p & 0xE0) == 0xC0 && p[1]) {
            p += 2;
        } else if ((*p & 0xF0) == 0xE0 && p[1] && p[2]) {
            p += 3;
        } else if ((*p & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) {
            p += 4;
        } else {
            ++p;
        }
    }
}

static void pt_yo_to_ye(char *s) {
    /* UTF-8 ё (D1 91) / Ё (D0 81) -> е (D0 B5) */
    unsigned char *p = (unsigned char *)s;
    while (*p) {
        if (p[0] == 0xD1 && p[1] == 0x91) {
            p[0] = 0xD0;
            p[1] = 0xB5;
            p += 2;
            continue;
        }
        if (p[0] == 0xD0 && p[1] == 0x81) {
            p[0] = 0xD0;
            p[1] = 0xB5;
            p += 2;
            continue;
        }
        ++p;
    }
}

static int is_sep(unsigned char c) {
    return c == ' ' || c == '\t' || c == ',' || c == ';' || c == '/' || c == '|';
}

static size_t utf8_copy_token(const char *src, char *dst, size_t dstsz) {
    size_t n = 0;
    while (src[n] && !is_sep((unsigned char)src[n]) && n + 1 < dstsz) {
        /* strip trailing dots from initials inside token later */
        dst[n] = src[n];
        ++n;
    }
    dst[n] = '\0';
    /* trim trailing '.' */
    while (n > 0 && dst[n - 1] == '.') {
        dst[--n] = '\0';
    }
    return n;
}

/* Common Russian given names (lowercase UTF-8), short list for order heuristic. */
static int looks_like_given_name(const char *tok) {
    static const char *names[] = {
        "александр", "алексей", "анатолий", "андрей", "антон", "артём", "артем",
        "борис", "вадим", "валентин", "валерий", "василий", "виктор", "виталий",
        "владимир", "владислав", "вячеслав", "геннадий", "георгий", "григорий",
        "даниил", "денис", "дмитрий", "евгений", "егор", "иван", "игорь", "илья",
        "кирилл", "константин", "лев", "леонид", "максим", "михаил", "николай",
        "олег", "павел", "пётр", "петр", "роман", "сергей", "станислав", "степан",
        "тимофей", "фёдор", "федор", "юрий", "ярослав",
        "александра", "алина", "анастасия", "анна", "валентина", "вера", "виктория",
        "галина", "дарья", "екатерина", "елена", "ирина", "лариса", "людмила",
        "мария", "марина", "наталья", "нина", "ольга", "светлана", "софья", "софия",
        "тамара", "татьяна", "юлия",
        NULL
    };
    char buf[PT_AUTHOR_MAX];
    size_t i;
    strncpy(buf, tok, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    pt_tolower_ru(buf);
    pt_yo_to_ye(buf);
    for (i = 0; names[i]; ++i) {
        if (strcmp(buf, names[i]) == 0) {
            return 1;
        }
    }
    return 0;
}

static int looks_like_patronymic(const char *tok) {
    size_t n = strlen(tok);
    if (n < 6) {
        return 0;
    }
    /* ends with ович/евич/ична/овна (UTF-8) — rough check on suffix bytes */
    if (n >= 8) {
        const char *s = tok + n - 8;
        if (strcmp(s, "ович") == 0 || strcmp(s, "евич") == 0 ||
            strcmp(s, "овна") == 0 || strcmp(s, "евна") == 0 ||
            strcmp(s, "ична") == 0) {
            return 1;
        }
    }
    /* UTF-8 multi-byte: compare last chars via strstr on lowercased */
    {
        char buf[PT_AUTHOR_MAX];
        strncpy(buf, tok, sizeof(buf) - 1);
        buf[sizeof(buf) - 1] = '\0';
        pt_tolower_ru(buf);
        if (strstr(buf, "ович") || strstr(buf, "евич") ||
            strstr(buf, "овна") || strstr(buf, "евна") ||
            strstr(buf, "ична") || strstr(buf, "инична")) {
            /* only if suffix */
            size_t bl = strlen(buf);
            if (bl >= 8) {
                return 1;
            }
        }
    }
    return 0;
}

static void build_match_key(PtAuthor *out) {
    char s[PT_AUTHOR_MAX], g[PT_AUTHOR_MAX];
    strncpy(s, out->surname, sizeof(s) - 1);
    s[sizeof(s) - 1] = '\0';
    strncpy(g, out->given, sizeof(g) - 1);
    g[sizeof(g) - 1] = '\0';
    pt_tolower_ru(s);
    pt_tolower_ru(g);
    pt_yo_to_ye(s);
    pt_yo_to_ye(g);
    snprintf(out->match_key, sizeof(out->match_key), "%s|%s", s, g);
}

static void copy_field(char *dst, size_t dstsz, const char *src) {
    if (!src) {
        dst[0] = '\0';
        return;
    }
    strncpy(dst, src, dstsz - 1);
    dst[dstsz - 1] = '\0';
}

int pt_author_format(const PtAuthor *a, PtAuthorDisplayMode mode, char *buf, size_t buflen) {
    int n;
    if (!a || !buf || buflen < 2) {
        return -1;
    }
    if (a->surname[0] == '\0' && a->given[0] == '\0') {
        return -1;
    }
    switch (mode) {
    case PT_AUTHOR_DISP_SURNAME_GIVEN:
        n = snprintf(buf, buflen, "%s %s", a->surname, a->given);
        break;
    case PT_AUTHOR_DISP_SURNAME_GIVEN_PATRONYMIC:
        if (a->patronymic[0]) {
            n = snprintf(buf, buflen, "%s %s %s", a->surname, a->given, a->patronymic);
        } else {
            n = snprintf(buf, buflen, "%s %s", a->surname, a->given);
        }
        break;
    case PT_AUTHOR_DISP_GIVEN_SURNAME:
    default:
        n = snprintf(buf, buflen, "%s %s", a->given, a->surname);
        break;
    }
    if (n < 0 || (size_t)n >= buflen) {
        return -1;
    }
    return n;
}

int pt_author_from_parts(const char *first_name, const char *middle_name, const char *last_name,
                         PtAuthor *out) {
    char combined[PT_AUTHOR_MAX * 2];
    PtAuthor parsed;
    int structured_ok = 0;

    if (!out) {
        return -1;
    }
    memset(out, 0, sizeof(*out));

    if (first_name && first_name[0] && last_name && last_name[0] &&
        !strchr(first_name, ' ') && !strchr(last_name, ' ')) {
        /* Prefer structured FB2 fields; detect swapped given/surname. */
        if (looks_like_given_name(first_name) && !looks_like_given_name(last_name)) {
            copy_field(out->given, sizeof(out->given), first_name);
            copy_field(out->surname, sizeof(out->surname), last_name);
            structured_ok = 1;
        } else if (looks_like_given_name(last_name) && !looks_like_given_name(first_name)) {
            /* swapped in file */
            copy_field(out->surname, sizeof(out->surname), first_name);
            copy_field(out->given, sizeof(out->given), last_name);
            structured_ok = 1;
        } else {
            copy_field(out->given, sizeof(out->given), first_name);
            copy_field(out->surname, sizeof(out->surname), last_name);
            structured_ok = 1;
        }
        if (middle_name && middle_name[0]) {
            copy_field(out->patronymic, sizeof(out->patronymic), middle_name);
        }
        build_match_key(out);
        return 0;
    }

    /* Fallback: stitch into one string and parse */
    combined[0] = '\0';
    if (last_name && last_name[0]) {
        strncat(combined, last_name, sizeof(combined) - strlen(combined) - 1);
    }
    if (first_name && first_name[0]) {
        if (combined[0]) {
            strncat(combined, " ", sizeof(combined) - strlen(combined) - 1);
        }
        strncat(combined, first_name, sizeof(combined) - strlen(combined) - 1);
    }
    if (middle_name && middle_name[0]) {
        if (combined[0]) {
            strncat(combined, " ", sizeof(combined) - strlen(combined) - 1);
        }
        strncat(combined, middle_name, sizeof(combined) - strlen(combined) - 1);
    }
    if (combined[0] == '\0') {
        return -1;
    }
    if (pt_author_parse(combined, &parsed) != 0) {
        return -1;
    }
    *out = parsed;
    (void)structured_ok;
    return 0;
}

int pt_author_parse(const char *input, PtAuthor *out) {
    char tokens[4][PT_AUTHOR_MAX];
    int ntok = 0;
    const char *p;
    size_t i;

    if (!input || !out) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    memset(tokens, 0, sizeof(tokens));

    p = input;
    while (*p && ntok < 4) {
        while (*p && is_sep((unsigned char)*p)) {
            ++p;
        }
        if (!*p) {
            break;
        }
        if (utf8_copy_token(p, tokens[ntok], PT_AUTHOR_MAX) == 0) {
            break;
        }
        p += strcspn(p, " \t,;/|");
        ++ntok;
    }

    if (ntok == 0) {
        return -1;
    }

    if (ntok == 1) {
        strncpy(out->surname, tokens[0], PT_AUTHOR_MAX - 1);
        strncpy(out->given, "Unknown", PT_AUTHOR_MAX - 1);
    } else if (ntok == 2) {
        if (looks_like_given_name(tokens[0]) && !looks_like_given_name(tokens[1])) {
            strncpy(out->given, tokens[0], PT_AUTHOR_MAX - 1);
            strncpy(out->surname, tokens[1], PT_AUTHOR_MAX - 1);
        } else if (looks_like_given_name(tokens[1]) && !looks_like_given_name(tokens[0])) {
            strncpy(out->surname, tokens[0], PT_AUTHOR_MAX - 1);
            strncpy(out->given, tokens[1], PT_AUTHOR_MAX - 1);
        } else {
            /* default: Surname Given (western catalog / FB2 often surname first) */
            strncpy(out->surname, tokens[0], PT_AUTHOR_MAX - 1);
            strncpy(out->given, tokens[1], PT_AUTHOR_MAX - 1);
        }
    } else {
        /* 3+: detect patronymic */
        int pat_idx = -1;
        for (i = 0; i < (size_t)ntok; ++i) {
            if (looks_like_patronymic(tokens[i])) {
                pat_idx = (int)i;
            }
        }
        if (pat_idx == 2 && ntok >= 3) {
            /* Surname Given Patronymic OR Given Surname Patronymic */
            if (looks_like_given_name(tokens[0])) {
                strncpy(out->given, tokens[0], PT_AUTHOR_MAX - 1);
                strncpy(out->surname, tokens[1], PT_AUTHOR_MAX - 1);
            } else {
                strncpy(out->surname, tokens[0], PT_AUTHOR_MAX - 1);
                strncpy(out->given, tokens[1], PT_AUTHOR_MAX - 1);
            }
            strncpy(out->patronymic, tokens[2], PT_AUTHOR_MAX - 1);
        } else if (looks_like_given_name(tokens[0])) {
            strncpy(out->given, tokens[0], PT_AUTHOR_MAX - 1);
            strncpy(out->surname, tokens[1], PT_AUTHOR_MAX - 1);
            if (ntok >= 3) {
                strncpy(out->patronymic, tokens[2], PT_AUTHOR_MAX - 1);
            }
        } else {
            strncpy(out->surname, tokens[0], PT_AUTHOR_MAX - 1);
            strncpy(out->given, tokens[1], PT_AUTHOR_MAX - 1);
            if (ntok >= 3) {
                strncpy(out->patronymic, tokens[2], PT_AUTHOR_MAX - 1);
            }
        }
    }

    build_match_key(out);
    return 0;
}

int pt_author_same_person(const PtAuthor *a, const PtAuthor *b) {
    if (!a || !b) {
        return 0;
    }
    if (a->match_key[0] == '\0' || b->match_key[0] == '\0') {
        return 0;
    }
    if (strcmp(a->match_key, b->match_key) != 0) {
        return 0;
    }
    /* If both have patronymic and they differ — not same */
    if (a->patronymic[0] && b->patronymic[0]) {
        char pa[PT_AUTHOR_MAX], pb[PT_AUTHOR_MAX];
        strncpy(pa, a->patronymic, sizeof(pa) - 1);
        strncpy(pb, b->patronymic, sizeof(pb) - 1);
        pa[sizeof(pa) - 1] = pb[sizeof(pb) - 1] = '\0';
        pt_tolower_ru(pa);
        pt_tolower_ru(pb);
        pt_yo_to_ye(pa);
        pt_yo_to_ye(pb);
        if (strcmp(pa, pb) != 0) {
            return 0;
        }
    }
    return 1;
}
