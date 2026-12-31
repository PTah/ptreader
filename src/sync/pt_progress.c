#include "pt_progress.h"

#include <stdio.h>
#include <string.h>

int pt_progress_should_take_remote(const PtProgress *local, const PtProgress *remote) {
    if (!local || !remote) {
        return -1;
    }
    if (remote->updated_at > local->updated_at) {
        return 1;
    }
    if (remote->updated_at < local->updated_at) {
        return 0;
    }
    /* equal timestamp: prefer higher percentage as weak tie-break */
    if (remote->percentage > local->percentage + 1e-6) {
        return 1;
    }
    if (remote->percentage + 1e-6 < local->percentage) {
        return 0;
    }
    return -1;
}

int pt_progress_to_json(const PtProgress *p, char *buf, size_t buflen) {
    int n;
    if (!p || !buf || buflen < 32) {
        return -1;
    }
    n = snprintf(buf, buflen,
                 "{\"document_id\":\"%s\",\"percentage\":%.6f,\"progress\":\"%s\","
                 "\"device\":\"%s\",\"device_id\":\"%s\",\"updated_at\":%lld,\"finished\":%s}",
                 p->document_id, p->percentage, p->progress, p->device, p->device_id,
                 (long long)p->updated_at, p->finished ? "true" : "false");
    if (n < 0 || (size_t)n >= buflen) {
        return -1;
    }
    return n;
}
