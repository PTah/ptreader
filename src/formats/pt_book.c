#include "pt_book.h"

#include "pt_author.h"
#include "pt_codec.h"
#include "pt_cover.h"
#include "pt_fb2_text.h"
#include "pt_fs.h"
#include "pt_zip.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int ends_with_ci(const char *name, const char *suf) {
    size_t n, s, i;
    if (!name || !suf) {
        return 0;
    }
    n = strlen(name);
    s = strlen(suf);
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

static const char *base_name(const char *path) {
    const char *s = path ? path : "";
    const char *p;
    for (p = s; *p; ++p) {
        if (*p == '/' || *p == '\\') {
            s = p + 1;
        }
    }
    return s;
}

int pt_book_supported(const char *name) {
    const char *n = base_name(name);
    return ends_with_ci(n, ".fb2") || ends_with_ci(n, ".fb2.zip") || ends_with_ci(n, ".fbz") ||
           ends_with_ci(n, ".epub");
}

int pt_book_is_epub(const char *name) {
    return ends_with_ci(base_name(name), ".epub");
}

const char *pt_book_format_label(const char *name) {
    return pt_book_is_epub(name) ? "EPUB" : "FB2";
}

static int find_ci(const char *hay, size_t n, const char *needle, size_t from, size_t *at) {
    size_t nl = strlen(needle), i, j;
    if (nl == 0 || n < nl) {
        return -1;
    }
    for (i = from; i + nl <= n; ++i) {
        int ok = 1;
        for (j = 0; j < nl; ++j) {
            char a = hay[i + j], b = needle[j];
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
            if (at) {
                *at = i;
            }
            return 0;
        }
    }
    return -1;
}

static void copy_trim(const char *s, size_t n, char *out, size_t cap) {
    size_t a = 0, b = n, o = 0;
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\n' || s[a] == '\r')) {
        a++;
    }
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\n' || s[b - 1] == '\r')) {
        b--;
    }
    while (a < b && o + 1 < cap) {
        out[o++] = s[a++];
    }
    out[o] = '\0';
}

static int extract_attr(const char *tag, size_t n, const char *attr, char *out, size_t cap) {
    size_t i, al = strlen(attr);
    out[0] = '\0';
    for (i = 0; i + al + 2 < n; ++i) {
        size_t j;
        int ok = 1;
        for (j = 0; j < al; ++j) {
            char a = tag[i + j], b = attr[j];
            if (a >= 'A' && a <= 'Z') {
                a = (char)(a - 'A' + 'a');
            }
            if (a != b) {
                ok = 0;
                break;
            }
        }
        if (!ok) {
            continue;
        }
        j = i + al;
        while (j < n && (tag[j] == ' ' || tag[j] == '\t')) {
            j++;
        }
        if (j >= n || tag[j] != '=') {
            continue;
        }
        j++;
        while (j < n && (tag[j] == ' ' || tag[j] == '\t')) {
            j++;
        }
        if (j >= n || (tag[j] != '"' && tag[j] != '\'')) {
            continue;
        }
        {
            char q = tag[j++];
            size_t o = 0;
            while (j < n && tag[j] != q && o + 1 < cap) {
                out[o++] = tag[j++];
            }
            out[o] = '\0';
            return o > 0 ? 0 : -1;
        }
    }
    return -1;
}

static void html_unescape_inplace(char *s) {
    char *r = s, *w = s;
    while (*r) {
        if (*r == '&') {
            if (strncmp(r, "&amp;", 5) == 0) {
                *w++ = '&';
                r += 5;
                continue;
            }
            if (strncmp(r, "&lt;", 4) == 0) {
                *w++ = '<';
                r += 4;
                continue;
            }
            if (strncmp(r, "&gt;", 4) == 0) {
                *w++ = '>';
                r += 4;
                continue;
            }
            if (strncmp(r, "&quot;", 6) == 0) {
                *w++ = '"';
                r += 6;
                continue;
            }
            if (strncmp(r, "&nbsp;", 6) == 0 || strncmp(r, "&#160;", 6) == 0) {
                *w++ = ' ';
                r += 6;
                continue;
            }
            if (strncmp(r, "&mdash;", 7) == 0) {
                memcpy(w, "—", 3);
                w += 3;
                r += 7;
                continue;
            }
            if (strncmp(r, "&ndash;", 7) == 0) {
                memcpy(w, "–", 3);
                w += 3;
                r += 7;
                continue;
            }
            if (strncmp(r, "&laquo;", 7) == 0) {
                memcpy(w, "«", 2);
                w += 2;
                r += 7;
                continue;
            }
            if (strncmp(r, "&raquo;", 7) == 0) {
                memcpy(w, "»", 2);
                w += 2;
                r += 7;
                continue;
            }
            if (strncmp(r, "&hellip;", 8) == 0) {
                memcpy(w, "…", 3);
                w += 3;
                r += 8;
                continue;
            }
        }
        *w++ = *r++;
    }
    *w = '\0';
}

static int tag_text(const char *xml, size_t len, const char *tag, char *out, size_t cap) {
    char open[64], close[64];
    size_t at, start, end;
    snprintf(open, sizeof(open), "<%s", tag);
    snprintf(close, sizeof(close), "</%s>", tag);
    if (find_ci(xml, len, open, 0, &at) != 0) {
        return -1;
    }
    start = at;
    while (start < len && xml[start] != '>') {
        start++;
    }
    if (start >= len) {
        return -1;
    }
    start++;
    if (find_ci(xml, len, close, start, &end) != 0) {
        return -1;
    }
    copy_trim(xml + start, end - start, out, cap);
    html_unescape_inplace(out);
    return out[0] ? 0 : -1;
}

static void join_path(const char *dir, const char *href, char *out, size_t cap) {
    char tmp[512];
    const char *p;
    if (!href) {
        out[0] = '\0';
        return;
    }
    if (href[0] == '/') {
        strncpy(out, href + 1, cap - 1);
        out[cap - 1] = '\0';
        return;
    }
    snprintf(tmp, sizeof(tmp), "%s%s", dir ? dir : "", href);
    /* collapse ./ */
    p = tmp;
    while (p[0] == '.' && p[1] == '/') {
        p += 2;
    }
    strncpy(out, p, cap - 1);
    out[cap - 1] = '\0';
}

static int zip_read_utf8(PtZip *z, const char *name, char **out, size_t *out_len) {
    int idx = pt_zip_find(z, name);
    unsigned char *raw = NULL;
    size_t raw_len = 0;
    if (idx < 0) {
        return -1;
    }
    if (pt_zip_read(z, idx, &raw, &raw_len) != 0) {
        return -1;
    }
    if (pt_decode_markup((const char *)raw, raw_len, out, out_len) != 0) {
        free(raw);
        return -1;
    }
    free(raw);
    return 0;
}

typedef struct {
    char *bytes;
    size_t len;
    PtZip *zip;
} PtZipFile;

static void zipfile_close(PtZipFile *zf) {
    if (!zf) {
        return;
    }
    pt_zip_close(zf->zip);
    free(zf->bytes);
    zf->zip = NULL;
    zf->bytes = NULL;
}

static int zipfile_open(const char *path, PtZipFile *zf) {
    memset(zf, 0, sizeof(*zf));
    if (pt_file_read_all_fs(path, &zf->bytes, &zf->len) != 0) {
        return -1;
    }
    if (pt_zip_open_mem(zf->bytes, zf->len, &zf->zip) != 0) {
        zipfile_close(zf);
        return -1;
    }
    return 0;
}

static int epub_load_opf(PtZipFile *zf, char *opf_path, size_t opf_cap, char **opf, size_t *opf_len) {
    char *container = NULL;
    size_t clen = 0, at;
    char full[512];
    if (zip_read_utf8(zf->zip, "META-INF/container.xml", &container, &clen) != 0) {
        return -1;
    }
    full[0] = '\0';
    if (find_ci(container, clen, "full-path", 0, &at) == 0) {
        extract_attr(container + at, clen - at, "full-path", full, sizeof(full));
    }
    free(container);
    if (!full[0]) {
        return -1;
    }
    strncpy(opf_path, full, opf_cap - 1);
    opf_path[opf_cap - 1] = '\0';
    return zip_read_utf8(zf->zip, opf_path, opf, opf_len);
}

static void opf_dir_of(const char *opf_path, char *dir, size_t cap) {
    const char *slash = strrchr(opf_path, '/');
    if (!slash) {
        slash = strrchr(opf_path, '\\');
    }
    if (!slash) {
        dir[0] = '\0';
        return;
    }
    {
        size_t n = (size_t)(slash - opf_path + 1);
        if (n >= cap) {
            n = cap - 1;
        }
        memcpy(dir, opf_path, n);
        dir[n] = '\0';
    }
}

static int epub_cover_href(const char *opf, size_t len, char *href, size_t cap) {
    char cover_id[128];
    size_t pos = 0;
    href[0] = '\0';
    cover_id[0] = '\0';
    while (pos < len) {
        size_t at;
        char tag[1024];
        size_t t0, t1, n;
        if (find_ci(opf, len, "<meta", pos, &at) != 0) {
            break;
        }
        t0 = at;
        t1 = t0;
        while (t1 < len && opf[t1] != '>') {
            t1++;
        }
        n = t1 > t0 ? t1 - t0 : 0;
        if (n >= sizeof(tag)) {
            n = sizeof(tag) - 1;
        }
        memcpy(tag, opf + t0, n);
        tag[n] = '\0';
        {
            char name[64], content[128];
            if (extract_attr(tag, n, "name", name, sizeof(name)) == 0 &&
                (name[0] == 'c' || name[0] == 'C') && extract_attr(tag, n, "content", content, sizeof(content)) == 0) {
                if (name[1] == 'o' || name[1] == 'O') {
                    strncpy(cover_id, content, sizeof(cover_id) - 1);
                }
            }
        }
        pos = t1 + 1;
    }
    pos = 0;
    while (pos < len) {
        size_t at;
        char tag[1024];
        size_t t0, t1, n;
        char id[128], ihref[512], props[128];
        if (find_ci(opf, len, "<item", pos, &at) != 0) {
            break;
        }
        if (at + 5 < len) {
            char next = opf[at + 5];
            if ((next >= 'A' && next <= 'Z') || (next >= 'a' && next <= 'z')) {
                pos = at + 5;
                continue;
            }
        }
        t0 = at;
        t1 = t0;
        while (t1 < len && opf[t1] != '>') {
            t1++;
        }
        n = t1 > t0 ? t1 - t0 : 0;
        if (n >= sizeof(tag)) {
            n = sizeof(tag) - 1;
        }
        memcpy(tag, opf + t0, n);
        tag[n] = '\0';
        extract_attr(tag, n, "id", id, sizeof(id));
        extract_attr(tag, n, "href", ihref, sizeof(ihref));
        extract_attr(tag, n, "properties", props, sizeof(props));
        if (ihref[0] && strstr(props, "cover-image")) {
            strncpy(href, ihref, cap - 1);
            href[cap - 1] = '\0';
            return 0;
        }
        if (ihref[0] && cover_id[0] && strcmp(id, cover_id) == 0) {
            strncpy(href, ihref, cap - 1);
            href[cap - 1] = '\0';
        }
        pos = t1 + 1;
    }
    return href[0] ? 0 : -1;
}

static int html_to_plain(const char *html, size_t len, char **out, size_t *out_len) {
    char *buf = NULL, *plain;
    size_t cap = 0, n = 0, i = 0;
    int pending_blank = 0;
    /* reuse simple strip: drop script/style, tags become breaks on block ends */
    plain = (char *)malloc(len + 1);
    if (!plain) {
        return -1;
    }
    memcpy(plain, html, len);
    plain[len] = '\0';
    /* strip tags into line buffer */
    while (i < len) {
        if (plain[i] == '<') {
            size_t j = i + 1;
            int closing = 0;
            char tag[32];
            size_t tn = 0;
            if (j < len && plain[j] == '/') {
                closing = 1;
                j++;
            }
            while (j < len && plain[j] != '>' && tn + 1 < sizeof(tag)) {
                char c = plain[j];
                if (c == ' ' || c == '/' || c == '\t') {
                    break;
                }
                if (c >= 'A' && c <= 'Z') {
                    c = (char)(c - 'A' + 'a');
                }
                tag[tn++] = c;
                j++;
            }
            tag[tn] = '\0';
            while (j < len && plain[j] != '>') {
                j++;
            }
            if ((strcmp(tag, "script") == 0 || strcmp(tag, "style") == 0) && !closing) {
                char close[40];
                size_t at;
                snprintf(close, sizeof(close), "</%s>", tag);
                if (find_ci(plain, len, close, j, &at) == 0) {
                    i = at + strlen(close);
                    continue;
                }
            }
            if (strcmp(tag, "br") == 0 ||
                (closing && (strcmp(tag, "p") == 0 || strcmp(tag, "div") == 0 ||
                             strcmp(tag, "h1") == 0 || strcmp(tag, "h2") == 0 ||
                             strcmp(tag, "h3") == 0 || strcmp(tag, "li") == 0 ||
                             strcmp(tag, "tr") == 0 || strcmp(tag, "section") == 0 ||
                             strcmp(tag, "article") == 0 || strcmp(tag, "blockquote") == 0))) {
                if (n + 2 > cap) {
                    size_t nc = cap ? cap * 2 : 4096;
                    char *nb;
                    while (nc < n + 2) {
                        nc *= 2;
                    }
                    nb = (char *)realloc(buf, nc);
                    if (!nb) {
                        free(plain);
                        free(buf);
                        return -1;
                    }
                    buf = nb;
                    cap = nc;
                }
                buf[n++] = '\n';
            }
            i = j < len ? j + 1 : len;
            continue;
        }
        if (n + 2 > cap) {
            size_t nc = cap ? cap * 2 : 4096;
            char *nb;
            while (nc < n + 2) {
                nc *= 2;
            }
            nb = (char *)realloc(buf, nc);
            if (!nb) {
                free(plain);
                free(buf);
                return -1;
            }
            buf = nb;
            cap = nc;
        }
        buf[n++] = plain[i++];
    }
    free(plain);
    if (!buf) {
        buf = (char *)malloc(1);
        if (!buf) {
            return -1;
        }
        buf[0] = '\0';
        *out = buf;
        if (out_len) {
            *out_len = 0;
        }
        return 0;
    }
    buf[n] = '\0';
    html_unescape_inplace(buf);
    /* compact blank lines like Android */
    {
        char *dst = (char *)malloc(n + 1);
        size_t o = 0, p = 0;
        if (!dst) {
            free(buf);
            return -1;
        }
        while (buf[p]) {
            size_t e = p;
            char line[4096];
            size_t ln = 0, a, b;
            while (buf[e] && buf[e] != '\n') {
                e++;
            }
            while (p < e && ln + 1 < sizeof(line)) {
                line[ln++] = buf[p++];
            }
            line[ln] = '\0';
            if (buf[p] == '\n') {
                p++;
            }
            a = 0;
            b = ln;
            while (a < b && (line[a] == ' ' || line[a] == '\t' || line[a] == '\r')) {
                a++;
            }
            while (b > a && (line[b - 1] == ' ' || line[b - 1] == '\t' || line[b - 1] == '\r')) {
                b--;
            }
            if (a >= b) {
                pending_blank = o > 0;
                continue;
            }
            if (pending_blank) {
                dst[o++] = '\n';
                pending_blank = 0;
            } else if (o > 0) {
                dst[o++] = '\n';
            }
            memcpy(dst + o, line + a, b - a);
            o += b - a;
        }
        dst[o] = '\0';
        free(buf);
        *out = dst;
        if (out_len) {
            *out_len = o;
        }
    }
    return 0;
}

static int load_fb2_xml(const char *path, char **xml, size_t *xml_len) {
    char *raw = NULL;
    size_t raw_len = 0;
    unsigned char *inner = NULL;
    size_t inner_len = 0;
    const char *src;
    size_t src_len;
    if (pt_file_read_all_fs(path, &raw, &raw_len) != 0) {
        return -1;
    }
    src = raw;
    src_len = raw_len;
    if (pt_zip_is(raw, raw_len)) {
        if (pt_zip_extract_fb2(raw, raw_len, &inner, &inner_len) != 0) {
            free(raw);
            return -1;
        }
        src = (const char *)inner;
        src_len = inner_len;
    }
    if (pt_decode_markup(src, src_len, xml, xml_len) != 0) {
        free(inner);
        free(raw);
        return -1;
    }
    free(inner);
    free(raw);
    return 0;
}

static int epub_fill_meta(const char *opf, size_t len, PtFb2Meta *out) {
    char title[PT_FB2_TITLE_MAX];
    size_t pos = 0;
    memset(out, 0, sizeof(*out));
    if (tag_text(opf, len, "dc:title", title, sizeof(title)) == 0) {
        strncpy(out->title, title, sizeof(out->title) - 1);
    }
    while (pos < len && out->author_count < PT_FB2_AUTHORS_MAX) {
        size_t at, start, end;
        char name[256];
        if (find_ci(opf, len, "<dc:creator", pos, &at) != 0) {
            break;
        }
        start = at;
        while (start < len && opf[start] != '>') {
            start++;
        }
        if (start >= len) {
            break;
        }
        start++;
        if (find_ci(opf, len, "</dc:creator>", start, &end) != 0) {
            break;
        }
        copy_trim(opf + start, end - start, name, sizeof(name));
        html_unescape_inplace(name);
        if (name[0] && pt_author_parse(name, &out->authors[out->author_count]) == 0) {
            out->author_count++;
        }
        pos = end + 12;
    }
    return (out->title[0] || out->author_count) ? 0 : -1;
}

static int epub_extract_text(PtZipFile *zf, const char *opf, size_t opf_len, const char *opf_path,
                             char **out_text, size_t *out_len) {
    char dir[512];
    char *text = NULL;
    size_t tlen = 0, tcap = 0, pos = 0;
    opf_dir_of(opf_path, dir, sizeof(dir));
    while (pos < opf_len) {
        size_t at, t0, t1, n;
        char tag[1024], idref[128];
        char href[512], full[512];
        size_t mpos = 0;
        char *chapter = NULL, *plain = NULL;
        size_t clen = 0, plen = 0;
        if (find_ci(opf, opf_len, "<itemref", pos, &at) != 0) {
            break;
        }
        t0 = at;
        t1 = t0;
        while (t1 < opf_len && opf[t1] != '>') {
            t1++;
        }
        n = t1 > t0 ? t1 - t0 : 0;
        if (n >= sizeof(tag)) {
            n = sizeof(tag) - 1;
        }
        memcpy(tag, opf + t0, n);
        tag[n] = '\0';
        pos = t1 + 1;
        if (extract_attr(tag, n, "idref", idref, sizeof(idref)) != 0) {
            continue;
        }
        href[0] = '\0';
        while (mpos < opf_len) {
            size_t mt, m0, m1, mn;
            char item[1024], id[128], ihref[512];
            if (find_ci(opf, opf_len, "<item", mpos, &mt) != 0) {
                break;
            }
            if (mt + 5 < opf_len) {
                char next = opf[mt + 5];
                if ((next >= 'A' && next <= 'Z') || (next >= 'a' && next <= 'z')) {
                    mpos = mt + 5;
                    continue;
                }
            }
            m0 = mt;
            m1 = m0;
            while (m1 < opf_len && opf[m1] != '>') {
                m1++;
            }
            mn = m1 > m0 ? m1 - m0 : 0;
            if (mn >= sizeof(item)) {
                mn = sizeof(item) - 1;
            }
            memcpy(item, opf + m0, mn);
            item[mn] = '\0';
            extract_attr(item, mn, "id", id, sizeof(id));
            extract_attr(item, mn, "href", ihref, sizeof(ihref));
            mpos = m1 + 1;
            if (strcmp(id, idref) == 0 && ihref[0]) {
                strncpy(href, ihref, sizeof(href) - 1);
                break;
            }
        }
        if (!href[0]) {
            continue;
        }
        join_path(dir, href, full, sizeof(full));
        if (zip_read_utf8(zf->zip, full, &chapter, &clen) != 0) {
            continue;
        }
        if (html_to_plain(chapter, clen, &plain, &plen) == 0 && plen > 0) {
            if (tlen + plen + 3 > tcap) {
                size_t nc = tcap ? tcap * 2 : 8192;
                char *nb;
                while (nc < tlen + plen + 3) {
                    nc *= 2;
                }
                nb = (char *)realloc(text, nc);
                if (!nb) {
                    free(plain);
                    free(chapter);
                    free(text);
                    return -1;
                }
                text = nb;
                tcap = nc;
            }
            if (tlen > 0) {
                text[tlen++] = '\n';
                text[tlen++] = '\n';
            }
            memcpy(text + tlen, plain, plen);
            tlen += plen;
            text[tlen] = '\0';
        }
        free(plain);
        free(chapter);
    }
    if (!text) {
        text = (char *)malloc(1);
        if (!text) {
            return -1;
        }
        text[0] = '\0';
    }
    *out_text = text;
    if (out_len) {
        *out_len = tlen;
    }
    return 0;
}

int pt_book_read_meta(const char *path, PtFb2Meta *out) {
    if (!path || !out) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    if (pt_book_is_epub(path)) {
        PtZipFile zf;
        char opf_path[512];
        char *opf = NULL;
        size_t opf_len = 0;
        int rc;
        if (zipfile_open(path, &zf) != 0) {
            return -1;
        }
        if (epub_load_opf(&zf, opf_path, sizeof(opf_path), &opf, &opf_len) != 0) {
            zipfile_close(&zf);
            return -1;
        }
        rc = epub_fill_meta(opf, opf_len, out);
        free(opf);
        zipfile_close(&zf);
        return rc;
    }
    {
        char *xml = NULL;
        size_t xml_len = 0;
        int rc;
        if (load_fb2_xml(path, &xml, &xml_len) != 0) {
            return -1;
        }
        rc = pt_fb2_meta_parse(xml, xml_len, out);
        free(xml);
        return rc;
    }
}

int pt_book_extract_text(const char *path, char **out_text, size_t *out_len) {
    if (!path || !out_text) {
        return -1;
    }
    *out_text = NULL;
    if (out_len) {
        *out_len = 0;
    }
    if (pt_book_is_epub(path)) {
        PtZipFile zf;
        char opf_path[512];
        char *opf = NULL;
        size_t opf_len = 0;
        int rc;
        if (zipfile_open(path, &zf) != 0) {
            return -1;
        }
        if (epub_load_opf(&zf, opf_path, sizeof(opf_path), &opf, &opf_len) != 0) {
            zipfile_close(&zf);
            return -1;
        }
        rc = epub_extract_text(&zf, opf, opf_len, opf_path, out_text, out_len);
        free(opf);
        zipfile_close(&zf);
        return rc;
    }
    {
        char *xml = NULL;
        size_t xml_len = 0;
        int rc;
        if (load_fb2_xml(path, &xml, &xml_len) != 0) {
            return -1;
        }
        rc = pt_fb2_extract_text(xml, xml_len, out_text, out_len);
        free(xml);
        return rc;
    }
}

int pt_book_cover(const char *path, unsigned char **data, size_t *dlen) {
    if (!path || !data || !dlen) {
        return -1;
    }
    *data = NULL;
    *dlen = 0;
    if (pt_book_is_epub(path)) {
        PtZipFile zf;
        char opf_path[512], dir[512], href[512], full[512];
        char *opf = NULL;
        size_t opf_len = 0;
        int idx;
        if (zipfile_open(path, &zf) != 0) {
            return -1;
        }
        if (epub_load_opf(&zf, opf_path, sizeof(opf_path), &opf, &opf_len) != 0) {
            zipfile_close(&zf);
            return -1;
        }
        opf_dir_of(opf_path, dir, sizeof(dir));
        if (epub_cover_href(opf, opf_len, href, sizeof(href)) != 0) {
            free(opf);
            zipfile_close(&zf);
            return -1;
        }
        join_path(dir, href, full, sizeof(full));
        idx = pt_zip_find(zf.zip, full);
        free(opf);
        if (idx < 0 || pt_zip_read(zf.zip, idx, data, dlen) != 0) {
            zipfile_close(&zf);
            return -1;
        }
        zipfile_close(&zf);
        return 0;
    }
    {
        char *xml = NULL;
        size_t xml_len = 0;
        int rc;
        if (load_fb2_xml(path, &xml, &xml_len) != 0) {
            return -1;
        }
        rc = pt_fb2_cover(xml, xml_len, data, dlen);
        free(xml);
        return rc;
    }
}
