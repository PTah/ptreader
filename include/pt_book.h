#ifndef PT_BOOK_H
#define PT_BOOK_H

#include "pt_fb2_meta.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

int pt_book_supported(const char *name);
int pt_book_is_epub(const char *name);
const char *pt_book_format_label(const char *name);

int pt_book_read_meta(const char *path, PtFb2Meta *out);
int pt_book_extract_text(const char *path, char **out_text, size_t *out_len);
int pt_book_cover(const char *path, unsigned char **data, size_t *dlen);

#ifdef __cplusplus
}
#endif

#endif
