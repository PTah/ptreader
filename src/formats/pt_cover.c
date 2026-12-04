/*
 * Cover extraction for FB2.
 *
 * FB2 keeps images inline as base64 inside <binary id="..." content-type="...">.
 * <coverpage> names the one to use. Some files have no <coverpage> at all but
 * still carry a single image — that one is used as a fallback.
 */
#include "pt_cover.h"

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

int pt_file_read_all(const char *path, char **buf, size_t *len) {
    FILE *f;
    long sz;
    char *data;
    size_t got;
    if (!path || !buf || !len) {
        return -1;
    }
    *buf = NULL;
    *len = 0;
    f = fopen(path, "rb");
    if (!f) {
        return -1;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return -1;
    }
    sz = ftell(f);
    if (sz <= 0 || sz > 128L * 1024 * 1024) {
        fclose(f);
        return -1;
    }
    rewind(f);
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
    data[sz] = '\0';
    *buf = data;
    *len = (size_t)sz;
    return 0;
}

static int b64_val(int c) {
    if (c >= 'A' && c <= 'Z') {
        return c - 'A';
    }
    if (c >= 'a' && c <= 'z') {
        return c - 'a' + 26;
    }
    if (c >= '0' && c <= '9') {
        return c - '0' + 52;
    }
    if (c == '+') {
        return 62;
    }
    if (c == '/') {
        return 63;
    }
    return -1;
}

/* Decode base64, ignoring any whitespace. Returns malloc'ed buffer or NULL. */
static unsigned char *b64_decode(const char *src, size_t len, size_t *out_len) {
    unsigned char *out;
    size_t cap = (len / 4 + 1) * 3;
    size_t o = 0;
    int quad[4];
    int qi = 0;
    size_t i;
    if (!src || cap == 0) {
        return NULL;
    }
    out = (unsigned char *)malloc(cap);
    if (!out) {
        return NULL;
    }
    for (i = 0; i < len; ++i) {
        int c = (unsigned char)src[i];
        int v;
        if (c == '=') {
            /* padding: flush remaining */
            if (qi >= 2) {
                out[o++] = (unsigned char)((quad[0] << 2) | (quad[1] >> 4));
                if (qi >= 3) {
                    out[o++] = (unsigned char)(((quad[1] & 0x0F) << 4) | (quad[2] >> 2));
                }
            }
            break;
        }
        v = b64_val(c);
        if (v < 0) {
            continue; /* whitespace, newlines */
        }
        quad[qi++] = v;
        if (qi == 4) {
            out[o++] = (unsigned char)((quad[0] << 2) | (quad[1] >> 4));
            out[o++] = (unsigned char)(((quad[1] & 0x0F) << 4) | (quad[2] >> 2));
            out[o++] = (unsigned char)(((quad[2] & 0x03) << 6) | quad[3]);
            qi = 0;
        }
    }
    *out_len = o;
    return out;
}

/* Copy an attribute value: attr="value" inside [start, start+n). */
static int attr_value(const char *block, size_t blen, const char *attr, char *out, size_t cap) {
    char needle[64];
    const char *p;
    size_t i = 0;
    snprintf(needle, sizeof(needle), "%s=", attr);
    p = find_ci(block, blen, needle);
    if (!p) {
        return -1;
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

/* Find <binary ...> payload whose id matches, decode it. */
static int binary_by_id(const char *xml, size_t len, const char *wanted, unsigned char **data,
                        size_t *dlen) {
    const char *p = xml;
    size_t rem = len;
    while (rem > 8) {
        const char *a = find_ci(p, rem, "<binary");
        const char *gt, *end_tag;
        size_t blen;
        char id[128];
        char ctype[64];
        if (!a) {
            break;
        }
        rem = (size_t)(xml + len - a);
        gt = (const char *)memchr(a, '>', rem);
        if (!gt) {
            break;
        }
        /* attributes live between '<binary' and '>' */
        blen = (size_t)(gt - a);
        id[0] = '\0';
        ctype[0] = '\0';
        (void)attr_value(a, blen, "id", id, sizeof(id));
        (void)attr_value(a, blen, "content-type", ctype, sizeof(ctype));
        {
            const char *payload = gt + 1;
            size_t premlen = (size_t)(xml + len - payload);
            end_tag = find_ci(payload, premlen, "</binary>");
            if (!end_tag) {
                break;
            }
            if (wanted[0] == '\0' || strcmp(id, wanted) == 0) {
                if (strstr(ctype, "image") || wanted[0]) {
                    unsigned char *img = b64_decode(payload, (size_t)(end_tag - payload), dlen);
                    if (img && *dlen > 0) {
                        *data = img;
                        return 0;
                    }
                    free(img);
                }
            }
            rem = (size_t)(xml + len - end_tag);
            p = end_tag;
        }
    }
    return -1;
}

int pt_fb2_cover(const char *xml, size_t len, unsigned char **data, size_t *dlen) {
    const char *p;
    char ref[128];
    if (!xml || !data || !dlen || len == 0) {
        return -1;
    }
    *data = NULL;
    *dlen = 0;

    /* Prefer the id referenced by <coverpage><image l:href="#id"/></coverpage>. */
    p = find_ci(xml, len, "<coverpage");
    if (p) {
        const char *close = find_ci(p, (size_t)(xml + len - p), "</coverpage>");
        size_t blen = close ? (size_t)(close - p) : (size_t)(xml + len - p);
        const char *href = find_ci(p, blen, "href=");
        if (href) {
            const char *q = href + 5;
            size_t i = 0;
            char id[128];
            if (*q == '"' || *q == '\'') {
                char quote = *q++;
                while (*q && *q != quote && i + 1 < sizeof(id)) {
                    id[i++] = *q++;
                }
            } else {
                while (*q && *q != ' ' && *q != '>' && i + 1 < sizeof(id)) {
                    id[i++] = *q++;
                }
            }
            id[i] = '\0';
            if (id[0] == '#') {
                memmove(id, id + 1, strlen(id));
            }
            if (id[0] && binary_by_id(xml, len, id, data, dlen) == 0) {
                return 0;
            }
        }
    }

    /* Fallback: first image binary in the file. */
    ref[0] = '\0';
    if (binary_by_id(xml, len, ref, data, dlen) == 0) {
        return 0;
    }
    return -1;
}

int pt_fb2_cover_file(const char *path, unsigned char **data, size_t *dlen) {
    char *buf = NULL;
    size_t len = 0;
    int rc;
    if (pt_file_read_all(path, &buf, &len) != 0) {
        return -1;
    }
    rc = pt_fb2_cover(buf, len, data, dlen);
    free(buf);
    return rc;
}
