#ifndef PT_CODEC_H
#define PT_CODEC_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Decode FB2/HTML/XML bytes to UTF-8. Caller frees *out with free().
 * Understands UTF-8, UTF-16 BOM, and windows-1251, including files that
 * declare utf-8 but actually store cp1251. Returns 0 on success. */
int pt_decode_markup(const char *in, size_t len, char **out, size_t *out_len);

#ifdef __cplusplus
}
#endif

#endif
