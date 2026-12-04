#include "pt_fb2_text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void append(char **buf, size_t *len, size_t *cap, const char *s, size_t n) {
    if (*len + n + 1 > *cap) {
        size_t nc = (*cap ? *cap * 2 : 4096);
        char *nb;
        while (nc < *len + n + 1) {
            nc *= 2;
        }
        nb = (char *)realloc(*buf, nc);
        if (!nb) {
            return;
        }
        *buf = nb;
        *cap = nc;
    }
    memcpy(*buf + *len, s, n);
    *len += n;
    (*buf)[*len] = '\0';
}

static int is_block_tag(const char *tag, size_t n) {
    static const char *blocks[] = {"p", "v", "subtitle", "text-author", "title", "section", NULL};
    int i;
    for (i = 0; blocks[i]; ++i) {
        size_t L = strlen(blocks[i]);
        if (L == n && strncmp(tag, blocks[i], n) == 0) {
            return 1;
        }
    }
    return 0;
}

/* Start a new line unless the output already ends with one.
 *
 * Blocks are nested — <section><title><p>…</p></title><p>…</p></section> closes
 * four elements — so appending a separator per closing tag produced runs of
 * blank lines and the text looked torn apart with huge gaps. One newline is
 * enough, and an empty line is inserted only when the tag actually ends a
 * paragraph. */
static void append_line_break(char **buf, size_t *len, size_t *cap, int blank_line) {
    if (*len == 0) {
        return;
    }
    if ((*buf)[*len - 1] == '\n') {
        /* already at a boundary: at most one extra newline for a blank line */
        if (blank_line && (*len < 2 || (*buf)[*len - 2] != '\n')) {
            append(buf, len, cap, "\n", 1);
        }
        return;
    }
    append(buf, len, cap, blank_line ? "\n\n" : "\n", blank_line ? 2 : 1);
}

int pt_fb2_extract_text(const char *xml, size_t len, char **out_text, size_t *out_len) {
    size_t i = 0, cap = 0, ol = 0;
    char *out = NULL;
    int in_body = 0;

    if (!xml || !out_text) {
        return -1;
    }
    *out_text = NULL;
    if (out_len) {
        *out_len = 0;
    }

    while (i < len) {
        if (xml[i] == '<') {
            size_t j = i + 1, t0, t1;
            int closing = 0, selfclose = 0;
            if (j < len && xml[j] == '/') {
                closing = 1;
                j++;
            }
            t0 = j;
            while (j < len && xml[j] != '>' && xml[j] != ' ' && xml[j] != '/' && xml[j] != '\t') {
                j++;
            }
            t1 = j;
            while (j < len && xml[j] != '>') {
                if (xml[j] == '/') {
                    selfclose = 1;
                }
                j++;
            }
            if (j < len && xml[j] == '>') {
                size_t tn = t1 - t0;
                if (tn == 4 && strncmp(xml + t0, "body", 4) == 0 && !closing) {
                    in_body = 1;
                } else if (tn == 4 && strncmp(xml + t0, "body", 4) == 0 && closing) {
                    in_body = 0;
                } else if (in_body && closing && is_block_tag(xml + t0, tn) && !selfclose) {
                    /* only paragraphs get a blank line; wrappers just break */
                    append_line_break(&out, &ol, &cap, tn == 1 && (xml[t0] == 'p' || xml[t0] == 'v'));
                }
                i = j + 1;
                continue;
            }
        }
        if (in_body) {
            if (xml[i] == '&') {
                if (i + 4 <= len && strncmp(xml + i, "&lt;", 4) == 0) {
                    append(&out, &ol, &cap, "<", 1);
                    i += 4;
                    continue;
                }
                if (i + 4 <= len && strncmp(xml + i, "&gt;", 4) == 0) {
                    append(&out, &ol, &cap, ">", 1);
                    i += 4;
                    continue;
                }
                if (i + 5 <= len && strncmp(xml + i, "&amp;", 5) == 0) {
                    append(&out, &ol, &cap, "&", 1);
                    i += 5;
                    continue;
                }
                if (i + 6 <= len && strncmp(xml + i, "&quot;", 6) == 0) {
                    append(&out, &ol, &cap, "\"", 1);
                    i += 6;
                    continue;
                }
                if (i + 6 <= len && strncmp(xml + i, "&nbsp;", 6) == 0) {
                    append(&out, &ol, &cap, " ", 1);
                    i += 6;
                    continue;
                }
            }
            append(&out, &ol, &cap, xml + i, 1);
        }
        i++;
    }

    /* FB2 files are pretty-printed: whitespace and newlines live between tags.
     * That literal whitespace was copied into the text and, together with the
     * separators added for closing tags, produced long runs of blank lines.
     * Collapse every whitespace run into a single space, then turn the
     * paragraph separators back into newlines. */
    if (out) {
        size_t src = 0, dst = 0;
        int pending_space = 0;
        int pending_newlines = 0;
        while (src < ol) {
            char c = out[src];
            if (c == '\n') {
                pending_newlines++;
                src++;
                continue;
            }
            if (c == ' ' || c == '\t' || c == '\r') {
                pending_space = 1;
                src++;
                continue;
            }
            if (pending_newlines > 0) {
                if (dst > 0) {
                    out[dst++] = '\n';
                    if (pending_newlines > 1) {
                        out[dst++] = '\n';
                    }
                }
                pending_newlines = 0;
                pending_space = 0;
            } else if (pending_space) {
                if (dst > 0 && out[dst - 1] != '\n') {
                    out[dst++] = ' ';
                }
                pending_space = 0;
            }
            out[dst++] = c;
            src++;
        }
        out[dst] = '\0';
        ol = dst;
    }

    if (!out) {
        out = (char *)malloc(1);
        if (!out) {
            return -1;
        }
        out[0] = '\0';
        ol = 0;
    }
    *out_text = out;
    if (out_len) {
        *out_len = ol;
    }
    return 0;
}

int pt_fb2_extract_text_file(const char *path, char **out_text, size_t *out_len) {
    FILE *f;
    char *buf;
    long sz;
    int rc;
    f = fopen(path, "rb");
    if (!f) {
        return -1;
    }
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    rewind(f);
    if (sz <= 0) {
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
    rc = pt_fb2_extract_text(buf, (size_t)sz, out_text, out_len);
    free(buf);
    return rc;
}
