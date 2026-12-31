#ifndef PT_PROGRESS_H
#define PT_PROGRESS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PT_PROGRESS_ID_MAX 80
#define PT_PROGRESS_POS_MAX 512
#define PT_PROGRESS_DEV_MAX 64

typedef struct PtProgress {
    char document_id[PT_PROGRESS_ID_MAX];
    char progress[PT_PROGRESS_POS_MAX];
    char device[PT_PROGRESS_DEV_MAX];
    char device_id[PT_PROGRESS_DEV_MAX];
    double percentage; /* 0.0 .. 1.0 */
    long long updated_at; /* unix seconds */
    int finished; /* 1 — книга отмечена прочитанной */
} PtProgress;

/* LWW: returns 1 if remote should replace local, 0 if keep local, -1 if equal/undecided. */
int pt_progress_should_take_remote(const PtProgress *local, const PtProgress *remote);

/* Very small JSON object serializer (no escaping beyond ASCII progress strings).
 * Returns bytes written (excl NUL) or -1. */
int pt_progress_to_json(const PtProgress *p, char *buf, size_t buflen);

#ifdef __cplusplus
}
#endif

#endif
