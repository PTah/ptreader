#ifndef PT_ZIP_H
#define PT_ZIP_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct PtZip PtZip;

int pt_zip_is(const void *data, size_t len);
int pt_zip_open_mem(const void *data, size_t len, PtZip **out);
int pt_zip_count(const PtZip *z);
const char *pt_zip_name(const PtZip *z, int index);
/* Extract one entry. Caller frees *out with free(). */
int pt_zip_read(const PtZip *z, int index, unsigned char **out, size_t *out_len);
int pt_zip_find(const PtZip *z, const char *name);
void pt_zip_close(PtZip *z);

/* First .fb2 inside a .fb2.zip / .fbz. Caller frees *out. */
int pt_zip_extract_fb2(const void *data, size_t len, unsigned char **out, size_t *out_len);

#ifdef __cplusplus
}
#endif

#endif
