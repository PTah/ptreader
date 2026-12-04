#include "pt_sync_client.h"

#include "pt_http.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Escape a value for a JSON string literal. Returns bytes written or -1. */
static int json_escape(const char *in, char *out, size_t cap) {
    size_t o = 0;
    const unsigned char *p = (const unsigned char *)in;
    if (!out || cap < 4) {
        return -1;
    }
    for (; p && *p; ++p) {
        const char *rep = NULL;
        char tmp[8];
        switch (*p) {
        case '"':
            rep = "\\\"";
            break;
        case '\\':
            rep = "\\\\";
            break;
        case '\n':
            rep = "\\n";
            break;
        case '\r':
            rep = "\\r";
            break;
        case '\t':
            rep = "\\t";
            break;
        default:
            break;
        }
        if (rep) {
            if (o + 2 >= cap) {
                return -1;
            }
            out[o++] = rep[0];
            out[o++] = rep[1];
        } else if (*p < 0x20) {
            snprintf(tmp, sizeof(tmp), "\\u%04x", *p);
            if (o + 6 >= cap) {
                return -1;
            }
            memcpy(out + o, tmp, 6);
            o += 6;
        } else {
            if (o + 1 >= cap) {
                return -1;
            }
            out[o++] = (char)*p;
        }
    }
    out[o] = '\0';
    return (int)o;
}

static int json_str(const char *json, const char *key, char *out, size_t outsz) {
    char pat[64];
    const char *p, *q;
    size_t n, o = 0;
    if (!json || !key || !out || outsz < 2) {
        return -1;
    }
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    p = strstr(json, pat);
    if (!p) {
        return -1;
    }
    p = strchr(p + strlen(pat), '"');
    if (!p) {
        return -1;
    }
    p++;
    for (q = p; *q && *q != '"'; ++q) {
        if (*q == '\\' && q[1]) {
            ++q;
        }
    }
    n = (size_t)(q - p);
    if (n >= outsz) {
        n = outsz - 1;
    }
    /* unescape the common cases */
    for (p = p; n > 0; ++p, --n) {
        if (*p == '\\' && n > 1) {
            ++p;
            --n;
            switch (*p) {
            case 'n':
                out[o++] = '\n';
                break;
            case 'r':
                out[o++] = '\r';
                break;
            case 't':
                out[o++] = '\t';
                break;
            default:
                out[o++] = *p;
                break;
            }
        } else {
            out[o++] = *p;
        }
    }
    out[o] = '\0';
    return 0;
}

static int sync_ready(const PtSettings *s) {
    return s && s->sync_url[0] && s->sync_user[0] && s->sync_token[0];
}

static int sync_call(const PtSettings *s, const char *method, const char *rel,
                     const char *auth_user, const char *auth_key, const char *body,
                     char *resp, size_t resp_cap, int *status) {
    PtUrl url;
    if (pt_http_parse_url(s->sync_url, s->sync_allow_plain_http, &url) != 0) {
        return -1;
    }
    return pt_http_request(&url, method, rel, auth_user, auth_key, body, s->sync_timeout_ms,
                           resp, resp_cap, status);
}

int pt_sync_register_login(PtSettings *s, const char *password) {
    char body[512], esc_user[256], esc_pass[256], resp[1024];
    int code = 0;
    if (!s || !s->sync_url[0] || !s->sync_user[0] || !password) {
        return 1;
    }
    if (json_escape(s->sync_user, esc_user, sizeof(esc_user)) < 0 ||
        json_escape(password, esc_pass, sizeof(esc_pass)) < 0) {
        return -1;
    }
    snprintf(body, sizeof(body), "{\"username\":\"%s\",\"password\":\"%s\"}", esc_user, esc_pass);
    (void)sync_call(s, "POST", "/v1/users/register", NULL, NULL, body, resp, sizeof(resp), &code);
    if (sync_call(s, "POST", "/v1/auth/login", NULL, NULL, body, resp, sizeof(resp), &code) != 0 ||
        code != 200) {
        return -1;
    }
    if (json_str(resp, "token", s->sync_token, sizeof(s->sync_token)) != 0) {
        return -1;
    }
    return 0;
}

int pt_sync_health(const PtSettings *s) {
    char resp[512];
    int code = 0;
    if (!s || !s->sync_url[0]) {
        return 1;
    }
    if (sync_call(s, "GET", "/v1/health", NULL, NULL, NULL, resp, sizeof(resp), &code) != 0) {
        return -1;
    }
    return code == 200 ? 0 : -1;
}

int pt_sync_push(const PtSettings *s, const PtProgress *prog) {
    char body[2048], resp[1024];
    char esc_doc[256], esc_pos[600], esc_dev[160], esc_devid[160];
    int code = 0;
    if (!s || !prog) {
        return -1;
    }
    if (!sync_ready(s)) {
        return 1;
    }
    if (json_escape(prog->document_id, esc_doc, sizeof(esc_doc)) < 0 ||
        json_escape(prog->progress, esc_pos, sizeof(esc_pos)) < 0 ||
        json_escape(prog->device, esc_dev, sizeof(esc_dev)) < 0 ||
        json_escape(prog->device_id, esc_devid, sizeof(esc_devid)) < 0) {
        return -1;
    }
    snprintf(body, sizeof(body),
             "{\"document_id\":\"%s\",\"percentage\":%.6f,\"progress\":\"%s\","
             "\"device\":\"%s\",\"device_id\":\"%s\",\"updated_at\":%lld}",
             esc_doc, prog->percentage, esc_pos, esc_dev, esc_devid, (long long)prog->updated_at);
    if (sync_call(s, "POST", "/v1/sync/progress", s->sync_user, s->sync_token, body, resp,
                  sizeof(resp), &code) != 0) {
        return -1;
    }
    return (code >= 200 && code < 300) ? 0 : -1;
}

int pt_sync_pull(const PtSettings *s, const char *document_id, PtProgress *out) {
    char resp[2048], path[400];
    char esc_doc[256];
    int code = 0;
    const char *p;
    if (!s || !document_id || !out) {
        return -1;
    }
    if (!sync_ready(s)) {
        return 1;
    }
    if (json_escape(document_id, esc_doc, sizeof(esc_doc)) < 0) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    snprintf(path, sizeof(path), "/v1/sync/progress/%s", esc_doc);
    if (sync_call(s, "GET", path, s->sync_user, s->sync_token, NULL, resp, sizeof(resp), &code) !=
        0) {
        return -1;
    }
    if (code == 404) {
        return 1;
    }
    if (code != 200) {
        return -1;
    }
    (void)json_str(resp, "document_id", out->document_id, sizeof(out->document_id));
    (void)json_str(resp, "progress", out->progress, sizeof(out->progress));
    (void)json_str(resp, "device", out->device, sizeof(out->device));
    (void)json_str(resp, "device_id", out->device_id, sizeof(out->device_id));
    p = strstr(resp, "\"percentage\"");
    if (p) {
        p = strchr(p, ':');
        if (p) {
            out->percentage = atof(p + 1);
        }
    }
    p = strstr(resp, "\"updated_at\"");
    if (p) {
        p = strchr(p, ':');
        if (p) {
            out->updated_at = (long long)atoll(p + 1);
        }
    }
    return 0;
}
