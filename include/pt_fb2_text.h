#ifndef PT_FB2_TEXT_H
#define PT_FB2_TEXT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Extract readable plain text (UTF-8) from FB2 into malloc'd buffer.
 * Caller frees with free(). Returns 0 on success. */
int pt_fb2_extract_text(const char *xml, size_t len, char **out_text, size_t *out_len);

/* Load file and extract. */
int pt_fb2_extract_text_file(const char *path, char **out_text, size_t *out_len);

#ifdef __cplusplus
}
#endif

#endif
