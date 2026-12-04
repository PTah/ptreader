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

#ifdef __cplusplus
}
#endif

#endif
