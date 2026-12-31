#ifndef PT_SYNC_CLIENT_H
#define PT_SYNC_CLIENT_H

#include "pt_progress.h"
#include "pt_settings.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Register+login; stores token into settings. Returns 0 on success,
 * -1 on network/protocol error, 1 when sync is not configured. */
int pt_sync_register_login(PtSettings *s, const char *password);

/* Reachability check against /v1/health (no auth). 0 ok, 1 not configured, -1 error. */
int pt_sync_health(const PtSettings *s);

/* Push/pull progress. Returns 0 on success, -1 network/error, 1 not configured. */
int pt_sync_push(const PtSettings *s, const PtProgress *prog);
int pt_sync_pull(const PtSettings *s, const char *document_id, PtProgress *out);

/* Download missing server books into books_root and upload local books that
 * the server does not have yet. Returns 0 ok, 1 not configured, -1 error. */
int pt_sync_library(const PtSettings *s, const char *books_root);

#define PT_SYNC_BOOKS_MAX 4096

typedef struct PtRemoteBook {
    char document_id[80];
    char filename[260];
    double percentage;
    long long opened_at;
    long long updated_at;
    int finished;
} PtRemoteBook;

/* GET /v1/books into out[0..*count). Returns 0 ok, 1 not configured, -1 error. */
int pt_sync_books(const PtSettings *s, PtRemoteBook *out, int cap, int *count);

#ifdef __cplusplus
}
#endif

#endif
