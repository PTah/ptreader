#ifndef PT_LAYOUT_H
#define PT_LAYOUT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Measures the pixel width of a UTF-8 slice. Implemented by the platform
 * (GDI on Windows, InkView bitmap text on PocketBook). Returning < 0 means
 * "unknown", and the caller falls back to a character-count estimate. */
typedef int (*PtMeasureFn)(void *ctx, const char *text, size_t len);

/* Split text into lines that fit `max_width` pixels, breaking only on word
 * boundaries (and hard newlines). Fills line_offsets with byte offsets of each
 * line start, plus a final offset == len. Returns the number of lines written,
 * or -1 on bad input. */
int pt_layout_lines(const char *text, size_t len, int max_width, PtMeasureFn measure, void *ctx,
                    size_t *line_offsets, int max_lines);

/* Group consecutive lines into pages of `max_lines_per_page`.
 * Fills page_offsets with byte offsets of page starts, plus a final == len.
 *
 * The text is passed so the function can avoid leaving a short heading line
 * alone at the bottom of a page (a "widow"): such a page break looks like the
 * text was cut off. Returns page count. */
int pt_layout_pages(const char *text, size_t len, const size_t *line_offsets, int line_count,
                    int lines_per_page, PtMeasureFn measure, void *ctx, size_t *page_offsets,
                    int max_pages);

#ifdef __cplusplus
}
#endif

#endif
