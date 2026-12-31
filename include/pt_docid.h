#ifndef PT_DOCID_H
#define PT_DOCID_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PT_DOCID_MAX 80

/* Compute document_id into out (NUL-terminated). Returns 0 on success.
 * Prefer content-based id when path is readable; else basename+size fallback.
 * Host/device: uses a simple FNV-1a over sampled file bytes (not crypto MD5 yet).
 */
int pt_docid_from_file(const char *path, char *out, size_t outsz);

#ifdef __cplusplus
}
#endif

#endif
