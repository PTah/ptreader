#include "pt_fb2_meta.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *find_ci(const char *hay, size_t n, const char *needle) {
    size_t nl = strlen(needle);
    size_t i;
    if (nl == 0 || n < nl) {
        return NULL;
    }
    for (i = 0; i + nl <= n; ++i) {
        size_t j;
        int ok = 1;
        for (j = 0; j < nl; ++j) {
            char a = hay[i + j];
            char b = needle[j];
            if (a >= 'A' && a <= 'Z') {
                a = (char)(a - 'A' + 'a');
            }
            if (b >= 'A' && b <= 'Z') {
                b = (char)(b - 'A' + 'a');
            }
            if (a != b) {
                ok = 0;
                break;
            }
        }
        if (ok) {
            return hay + i;
        }
    }
    return NULL;
}

static int extract_tag(const char *xml, size_t len, const char *tag, char *out, size_t outsz) {
    char open[64], close[64];
    const char *a, *b, *gt;
    size_t rem, n;
    snprintf(open, sizeof(open), "<%s", tag);
    snprintf(close, sizeof(close), "</%s>", tag);
    a = find_ci(xml, len, open);
    if (!a) {
        out[0] = '\0';
        return -1;
    }
    rem = (size_t)(xml + len - a);
    gt = memchr(a, '>', rem);
    if (!gt) {
        return -1;
    }
    a = gt + 1;
    rem = (size_t)(xml + len - a);
    b = find_ci(a, rem, close);
    if (!b) {
        return -1;
    }
    n = (size_t)(b - a);
    if (n >= outsz) {
        n = outsz - 1;
    }
    memcpy(out, a, n);
    out[n] = '\0';
    return 0;
}

/* Find the byte range of the element's content, e.g. <title-info> ... </title-info>.
 * Returns 0 and fills [*start, *start+*len) with the inner block. */
static int block_range(const char *xml, size_t len, const char *tag, size_t *start, size_t *blen) {
    char open[64], close[64];
    const char *a, *gt, *b;
    size_t rem;
    snprintf(open, sizeof(open), "<%s", tag);
    snprintf(close, sizeof(close), "</%s>", tag);
    a = find_ci(xml, len, open);
    if (!a) {
        return -1;
    }
    rem = (size_t)(xml + len - a);
    gt = memchr(a, '>', rem);
    if (!gt) {
        return -1;
    }
    /* self-closing element (<tag/>) has no content */
    if (gt > a && gt[-1] == '/') {
        return -1;
    }
    a = gt + 1;
    rem = (size_t)(xml + len - a);
    b = find_ci(a, rem, close);
    if (!b) {
        return -1;
    }
    *start = (size_t)(a - xml);
    *blen = (size_t)(b - a);
    return 0;
}

/* Copy an attribute value: name="value" inside [start, start+n). */
static int attr_value(const char *block, size_t blen, const char *attr, char *out, size_t cap) {
    char needle[64];
    const char *p;
    size_t i = 0;
    snprintf(needle, sizeof(needle), " %s=", attr);
    p = find_ci(block, blen, needle);
    if (!p) {
        snprintf(needle, sizeof(needle), "%s=", attr);
        p = find_ci(block, blen, needle);
        if (!p) {
            return -1;
        }
    }
    p += strlen(needle);
    if (*p == '"' || *p == '\'') {
        char q = *p++;
        while (*p && *p != q && i + 1 < cap) {
            out[i++] = *p++;
        }
    } else {
        while (*p && *p != ' ' && *p != '>' && *p != '\t' && i + 1 < cap) {
            out[i++] = *p++;
        }
    }
    out[i] = '\0';
    return i > 0 ? 0 : -1;
}

/* Раскрывает типичные XML-сущности и срезает декоративные кавычки по краям.
 * В FB2 часто пишут name="&quot;Серия&quot;" — без unescape в UI лезет quot;. */
static void xml_unescape_inplace(char *s) {
    char *src;
    char *dst;
    size_t n;
    if (!s || !s[0]) {
        return;
    }
    src = s;
    dst = s;
    while (*src) {
        if (src[0] == '&') {
            if (strncmp(src, "&lt;", 4) == 0) {
                *dst++ = '<';
                src += 4;
                continue;
            }
            if (strncmp(src, "&gt;", 4) == 0) {
                *dst++ = '>';
                src += 4;
                continue;
            }
            if (strncmp(src, "&amp;", 5) == 0) {
                *dst++ = '&';
                src += 5;
                continue;
            }
            if (strncmp(src, "&quot;", 6) == 0) {
                *dst++ = '"';
                src += 6;
                continue;
            }
            if (strncmp(src, "&apos;", 6) == 0) {
                *dst++ = '\'';
                src += 6;
                continue;
            }
            if (strncmp(src, "&nbsp;", 6) == 0) {
                *dst++ = ' ';
                src += 6;
                continue;
            }
        }
        *dst++ = *src++;
    }
    *dst = '\0';

    /* trim */
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') {
        memmove(s, s + 1, strlen(s));
    }
    n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) {
        s[--n] = '\0';
    }
    /* декоративные кавычки вокруг имени серии */
    if (n >= 2 && ((s[0] == '"' && s[n - 1] == '"') || (s[0] == '\'' && s[n - 1] == '\''))) {
        memmove(s, s + 1, n - 2);
        s[n - 2] = '\0';
    }
}

int pt_fb2_meta_parse(const char *xml, size_t len, PtFb2Meta *out) {
    const char *p, *end, *block;
    char first[PT_AUTHOR_MAX], middle[PT_AUTHOR_MAX], last[PT_AUTHOR_MAX];
    char nickname[PT_AUTHOR_MAX];
    size_t rem;
    size_t ti_start = 0, ti_len = 0;
    const char *scope;
    size_t scope_len;

    if (!xml || !out || len == 0) {
        return -1;
    }
    memset(out, 0, sizeof(*out));

    /* Authors and the title live in <title-info>. <document-info> also carries
     * an <author> (whoever produced the file), and scanning the whole document
     * used to list that person as a second author — hence "Иванов; Иванов". */
    if (block_range(xml, len, "title-info", &ti_start, &ti_len) == 0) {
        scope = xml + ti_start;
        scope_len = ti_len;
    } else {
        scope = xml;
        scope_len = len;
    }

    extract_tag(scope, scope_len, "book-title", out->title, sizeof(out->title));
    xml_unescape_inplace(out->title);

    /* Серия: <sequence name="Хроники" number="3"/> внутри title-info.
     * Имя и номер храним раздельно — иначе «По сериям» дробит тома на группы. */
    {
        const char *seq = find_ci(scope, scope_len, "<sequence");
        if (seq) {
            size_t off = (size_t)(seq - scope);
            const char *gt = (const char *)memchr(seq, '>', scope_len - off);
            size_t blen = gt ? (size_t)(gt - seq) : (scope_len - off);
            if (attr_value(seq, blen, "name", out->series, sizeof(out->series)) == 0) {
                char num[16];
                xml_unescape_inplace(out->series);
                if (attr_value(seq, blen, "number", num, sizeof(num)) == 0) {
                    out->series_number = atoi(num);
                }
            }
        }
    }

    p = scope;
    rem = scope_len;
    while (out->author_count < PT_FB2_AUTHORS_MAX) {
        const char *aopen, *agt, *aclose;
        size_t blen;
        aopen = find_ci(p, rem, "<author");
        if (!aopen) {
            break;
        }
        {
            const char *after = aopen + strlen("<author");
            char c = (after < xml + len) ? *after : '\0';
            /* <authors> and <author-xyz> are not the element we want */
            if (c != '>' && c != ' ' && c != '\t' && c != '\r' && c != '\n' && c != '/') {
                rem = (size_t)(xml + len - after);
                p = after;
                continue;
            }
        }
        rem = (size_t)(xml + len - aopen);
        agt = memchr(aopen, '>', rem);
        if (!agt) {
            break;
        }
        block = agt + 1;
        rem = (size_t)(xml + len - block);
        aclose = find_ci(block, rem, "</author>");
        if (!aclose) {
            break;
        }
        blen = (size_t)(aclose - block);
        first[0] = middle[0] = last[0] = nickname[0] = '\0';
        extract_tag(block, blen, "first-name", first, sizeof(first));
        extract_tag(block, blen, "middle-name", middle, sizeof(middle));
        extract_tag(block, blen, "last-name", last, sizeof(last));
        if (first[0] || last[0]) {
            PtAuthor one;
            if (pt_author_from_parts(first, middle, last, &one) == 0) {
                int dup = 0;
                int i;
                for (i = 0; i < out->author_count; ++i) {
                    if (pt_author_same_person(&out->authors[i], &one)) {
                        dup = 1; /* repeated <author> in the same block */
                        break;
                    }
                }
                if (!dup) {
                    out->authors[out->author_count] = one;
                    out->author_count++;
                }
            }
        } else if (extract_tag(block, blen, "nickname", nickname, sizeof(nickname)) == 0 &&
                   nickname[0]) {
            PtAuthor one;
            memset(&one, 0, sizeof(one));
            strncpy(one.given, nickname, sizeof(one.given) - 1);
            strncpy(one.match_key, nickname, sizeof(one.match_key) - 1);
            out->authors[out->author_count] = one;
            out->author_count++;
        }
        end = aclose + strlen("</author>");
        rem = (size_t)(xml + len - end);
        p = end;
    }

    if (out->author_count == 0 && out->title[0] == '\0') {
        return -1;
    }
    return 0;
}
