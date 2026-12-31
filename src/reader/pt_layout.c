#include "pt_layout.h"

#include <string.h>

/* Width estimate used when the platform cannot measure.
 *
 * Cyrillic in UTF-8 occupies two bytes per glyph, so counting raw bytes
 * over-estimates by half and lines come out far too short. Count glyphs and
 * use roughly half the font size per glyph. */
static int estimate_width(const char *s, size_t n, int font_px) {
    int glyphs = 0;
    size_t i = 0;
    int per_glyph = font_px > 0 ? font_px / 2 : 8;
    if (per_glyph < 4) {
        per_glyph = 4;
    }
    while (i < n) {
        unsigned char c = (unsigned char)s[i];
        if ((c & 0xC0) != 0x80) {
            glyphs++;
        }
        i++;
    }
    return glyphs * per_glyph;
}

static int width_of(const char *s, size_t n, int max_width, PtMeasureFn measure, void *ctx,
                    int font_px) {
    int w;
    if (measure) {
        w = measure(ctx, s, n);
        if (w >= 0) {
            return w;
        }
    }
    (void)max_width;
    return estimate_width(s, n, font_px);
}

int pt_layout_lines(const char *text, size_t len, int max_width, PtMeasureFn measure, void *ctx,
                    size_t *line_offsets, int max_lines) {
    size_t pos = 0;
    int n = 0;
    int font_px = 18;

    if (!text || !line_offsets || max_lines < 2 || max_width <= 0) {
        return -1;
    }
    line_offsets[0] = 0;

    while (pos < len) {
        size_t line_start = pos;
        size_t line_end;
        size_t last_space = (size_t)-1;

        /* Skip leading spaces/newlines so pages never start with a blank line. */
        while (pos < len && (text[pos] == '\n' || text[pos] == ' ' || text[pos] == '\t')) {
            pos++;
        }
        if (pos >= len) {
            break;
        }
        line_start = pos;

        /* Grow while the slice fits. */
        while (pos < len) {
            size_t next;
            unsigned char c = (unsigned char)text[pos];
            if (c == '\n') {
                break;
            }
            /* advance one UTF-8 code point */
            if ((c & 0x80) == 0) {
                next = pos + 1;
            } else if ((c & 0xE0) == 0xC0) {
                next = pos + 2;
            } else if ((c & 0xF0) == 0xE0) {
                next = pos + 3;
            } else {
                next = pos + 4;
            }
            if (next > len) {
                next = len;
            }
            if (text[pos] == ' ' || text[pos] == '\t') {
                last_space = next;
            }            if (width_of(text + line_start, next - line_start, max_width, measure, ctx, font_px) >
                max_width) {
                break;
            }
            pos = next;
        }
        if (pos >= len) {
            line_end = len;
            pos = len;
        } else if (text[pos] == '\n') {
            line_end = pos;
            pos++; /* consume the newline */
        } else if (pos == line_start) {
            /* a single glyph wider than the box: emit it anyway */
            size_t next = line_start + 1;
            while (next < len && ((unsigned char)text[next] & 0xC0) == 0x80) {
                next++;
            }
            line_end = next;
            pos = next;
        } else if (last_space != (size_t)-1) {
            line_end = last_space > line_start ? last_space - 1 : line_start;
            pos = last_space;
            while (pos < len && (text[pos] == ' ' || text[pos] == '\t')) {
                pos++;
            }
        } else {
            line_end = pos;
        }

        if (n + 2 >= max_lines) {
            /* out of room: last line takes the rest */
            line_offsets[n++] = line_start;
            line_offsets[n] = len;
            return n;
        }
        line_offsets[n++] = line_start;
        line_offsets[n] = line_end;
        if (line_end == len) {
            return n;
        }
    }
    line_offsets[n] = len;
    return n;
}

/* A line is "short" (likely a heading or the tail of a paragraph) when it takes
 * less than 60% of the column width. */
static int is_short_line(const char *text, size_t a, size_t b, int max_width,
                         PtMeasureFn measure, void *ctx, int font_px) {
    int w;
    if (b <= a) {
        return 1;
    }
    w = width_of(text + a, b - a, max_width, measure, ctx, font_px);
    return w * 10 < max_width * 6;
}

int pt_layout_pages(const char *text, size_t len, const size_t *line_offsets, int line_count,
                    int lines_per_page, PtMeasureFn measure, void *ctx, size_t *page_offsets,
                    int max_pages) {
    int page = 1;
    int i;

    if (!line_offsets || !page_offsets || line_count <= 0 || lines_per_page <= 0 || max_pages < 2) {
        return -1;
    }
    page_offsets[0] = line_offsets[0];

    for (i = lines_per_page; i < line_count && page < max_pages; i += lines_per_page) {
        /* Do not end a page with a lone short line (heading/tail): such a break
         * looks like the text was sliced. Move that line to the next page. */
        int break_at = i;
        if (text && break_at > 1) {
            size_t a = line_offsets[break_at - 1];
            size_t b = line_offsets[break_at];
            if (b - a > 0 && is_short_line(text, a, b, 1000, measure, ctx, 18)) {
                break_at = i - 1;
            }
        }
        if (break_at <= 0 || break_at >= line_count) {
            continue;
        }
        page_offsets[page++] = line_offsets[break_at];
        /* keep page starts evenly spaced from the adjusted break */
        i = break_at;
    }
    page_offsets[page] = line_offsets[line_count];
    (void)len;
    return page;
}
