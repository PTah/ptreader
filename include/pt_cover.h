#ifndef PT_COVER_H
#define PT_COVER_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Read a whole file into memory (NUL-terminated). Caller frees *buf.
 * Returns 0 on success, -1 on error. */
int pt_file_read_all(const char *path, char **buf, size_t *len);

/* Extract the cover image (JPEG/PNG bytes as stored in <binary>) from an FB2
 * document buffer. Caller frees *data via free().
 * Returns 0 on success, -1 when the book has no cover. */
int pt_fb2_cover(const char *xml, size_t len, unsigned char **data, size_t *dlen);

/* Same, reading the file directly. */
int pt_fb2_cover_file(const char *path, unsigned char **data, size_t *dlen);

#ifdef __cplusplus
}
#endif

#endif
