#include "pt_sync_client.h"

#include "pt_book.h"
#include "pt_fs.h"
#include "pt_http.h"
#include "pt_library.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#endif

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
             "\"device\":\"%s\",\"device_id\":\"%s\",\"updated_at\":%lld,\"finished\":%s}",
             esc_doc, prog->percentage, esc_pos, esc_dev, esc_devid, (long long)prog->updated_at,
             prog->finished || prog->percentage >= 0.99 ? "true" : "false");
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
    p = strstr(resp, "\"finished\"");
    if (p) {
        p = strchr(p, ':');
        if (p) {
            while (*p == ':' || *p == ' ') {
                p++;
            }
            out->finished = (*p == 't' || *p == '1') ? 1 : 0;
        }
    }
    if (out->percentage >= 0.99) {
        out->finished = 1;
    }
    return 0;
}

static int pct_encode(const char *in, char *out, size_t cap) {
    static const char *hex = "0123456789ABCDEF";
    size_t o = 0;
    const unsigned char *p = (const unsigned char *)in;
    if (!in || !out || cap < 2) {
        return -1;
    }
    for (; *p; ++p) {
        unsigned char c = *p;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            if (o + 1 >= cap) {
                return -1;
            }
            out[o++] = (char)c;
        } else {
            if (o + 3 >= cap) {
                return -1;
            }
            out[o++] = '%';
            out[o++] = hex[c >> 4];
            out[o++] = hex[c & 15];
        }
    }
    out[o] = '\0';
    return (int)o;
}

static const char *base_name(const char *path) {
    const char *s = path;
    const char *p;
    for (p = path; p && *p; ++p) {
        if (*p == '/' || *p == '\\') {
            s = p + 1;
        }
    }
    return s;
}

static int file_exists(const char *path) {
    FILE *f = pt_fopen(path, "rb");
    if (!f) {
        return 0;
    }
    fclose(f);
    return 1;
}

static int has_doc(const PtLibrary *lib, const char *doc) {
    int i;
    for (i = 0; i < lib->book_count; ++i) {
        if (strcmp(lib->books[i].doc_id, doc) == 0) {
            return 1;
        }
    }
    return 0;
}

static void safe_filename(char *name, size_t cap) {
    char tmp[260];
    const char *base = name ? name : "";
    const char *p;
    size_t o = 0;
    if (!name || cap < 2) {
        return;
    }
    for (p = name; *p; ++p) {
        if (*p == '/' || *p == '\\') {
            base = p + 1;
        }
    }
    for (p = base; *p && o + 1 < sizeof(tmp); ++p) {
        unsigned char c = (unsigned char)*p;
        if (c < 32 || *p == '<' || *p == '>' || *p == ':' || *p == '"' || *p == '|' || *p == '?' ||
            *p == '*') {
            tmp[o++] = '_';
        } else {
            tmp[o++] = *p;
        }
    }
    tmp[o] = '\0';
    while (tmp[0] && strstr(tmp, "..")) {
        char *hit = strstr(tmp, "..");
        hit[0] = '_';
        hit[1] = '_';
    }
    if (!tmp[0]) {
        strncpy(tmp, "book.fb2", sizeof(tmp) - 1);
        tmp[sizeof(tmp) - 1] = '\0';
    }
    strncpy(name, tmp, cap - 1);
    name[cap - 1] = '\0';
}

static int json_next_book(const char **cursor, char *doc, size_t doc_cap, char *filename,
                          size_t name_cap) {
    const char *p = strstr(*cursor, "\"document_id\"");
    const char *obj_end;
    const char *fn;
    if (!p) {
        return 0;
    }
    obj_end = strchr(p, '}');
    if (!obj_end) {
        return 0;
    }
    if (json_str(p, "document_id", doc, doc_cap) != 0) {
        return 0;
    }
    fn = strstr(p, "\"filename\"");
    filename[0] = '\0';
    if (fn && fn < obj_end) {
        (void)json_str(fn, "filename", filename, name_cap);
    }
    *cursor = obj_end + 1;
    return 1;
}

int pt_sync_library(const PtSettings *s, const char *books_root) {
    PtUrl url;
    char *resp;
    int code = 0;
    const char *cursor;
    char (*remote_ids)[80];
    int remote_count = 0;
    PtLibrary *lib;
    int timeout;
    int i;

    if (!s || !books_root || !books_root[0]) {
        return -1;
    }
    if (!sync_ready(s)) {
        return 1;
    }
    if (pt_http_parse_url(s->sync_url, s->sync_allow_plain_http, &url) != 0) {
        return -1;
    }
    resp = (char *)malloc(4 * 1024 * 1024);
    if (!resp) {
        return -1;
    }
    timeout = s->sync_timeout_ms > 15000 ? s->sync_timeout_ms : 15000;
    if (pt_http_request(&url, "GET", "/v1/books", s->sync_user, s->sync_token, NULL, timeout, resp,
                        4 * 1024 * 1024, &code) != 0 ||
        code != 200) {
        free(resp);
        return -1;
    }

    lib = (PtLibrary *)calloc(1, sizeof(*lib));
    remote_ids = (char (*)[80])calloc(PT_LIB_BOOKS_MAX, 80);
    if (!lib || !remote_ids) {
        free(lib);
        free(remote_ids);
        free(resp);
        return -1;
    }
    pt_library_init(lib, books_root);
    (void)pt_library_scan(lib);

    cursor = resp;
    remote_count = 0;
    for (;;) {
        char doc[80];
        char filename[260];
        char dest[PT_LIB_PATH_MAX];
        char rel[160];
        if (!json_next_book(&cursor, doc, sizeof(doc), filename, sizeof(filename))) {
            break;
        }
        if (remote_count < PT_LIB_BOOKS_MAX) {
            strncpy(remote_ids[remote_count], doc, 79);
            remote_ids[remote_count][79] = '\0';
            remote_count++;
        }
        if (has_doc(lib, doc)) {
            continue;
        }
        if (!filename[0]) {
            snprintf(filename, sizeof(filename), "%s.fb2", doc);
        }
        safe_filename(filename, sizeof(filename));
        if (!pt_book_supported(filename)) {
            continue;
        }
        snprintf(dest, sizeof(dest), "%s/%s", books_root, filename);
#ifdef _WIN32
        snprintf(dest, sizeof(dest), "%s\\%s", books_root, filename);
#endif
        if (file_exists(dest)) {
            continue;
        }
        snprintf(rel, sizeof(rel), "/v1/books/%s", doc);
        (void)pt_http_download(&url, rel, s->sync_user, s->sync_token, timeout, dest, &code);
    }

    for (i = 0; i < lib->book_count; ++i) {
        int found = 0;
        int r;
        char headers[400];
        char enc[360];
        char reply[1024];
        for (r = 0; r < remote_count; ++r) {
            if (strcmp(lib->books[i].doc_id, remote_ids[r]) == 0) {
                found = 1;
                break;
            }
        }
        if (found) {
            continue;
        }
        if (pct_encode(base_name(lib->books[i].path), enc, sizeof(enc)) < 0) {
            continue;
        }
        snprintf(headers, sizeof(headers), "X-Filename: %s\r\n", enc);
        (void)pt_http_upload(&url, "/v1/books", s->sync_user, s->sync_token, headers,
                             lib->books[i].path, timeout, reply, sizeof(reply), &code);
    }

    free(remote_ids);
    free(lib);
    free(resp);
    return 0;
}

static double json_num_in(const char *obj, const char *key, double fallback) {
    char pat[64];
    const char *p;
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    p = strstr(obj, pat);
    if (!p) {
        return fallback;
    }
    p = strchr(p + strlen(pat), ':');
    if (!p) {
        return fallback;
    }
    return atof(p + 1);
}

int pt_sync_books(const PtSettings *s, PtRemoteBook *out, int cap, int *count) {
    PtUrl url;
    char *resp;
    int code = 0;
    const char *cursor;
    int n = 0;
    int timeout;

    if (count) {
        *count = 0;
    }
    if (!s || !out || cap <= 0) {
        return -1;
    }
    if (!sync_ready(s)) {
        return 1;
    }
    if (pt_http_parse_url(s->sync_url, s->sync_allow_plain_http, &url) != 0) {
        return -1;
    }
    resp = (char *)malloc(4 * 1024 * 1024);
    if (!resp) {
        return -1;
    }
    timeout = s->sync_timeout_ms > 15000 ? s->sync_timeout_ms : 15000;
    if (pt_http_request(&url, "GET", "/v1/books", s->sync_user, s->sync_token, NULL, timeout, resp,
                        4 * 1024 * 1024, &code) != 0 ||
        code != 200) {
        free(resp);
        return -1;
    }
    cursor = resp;
    while (n < cap) {
        const char *p = strstr(cursor, "\"document_id\"");
        const char *obj_end;
        char slice[4096];
        size_t slen;
        if (!p) {
            break;
        }
        obj_end = strchr(p, '}');
        if (!obj_end) {
            break;
        }
        slen = (size_t)(obj_end - p + 1);
        if (slen >= sizeof(slice)) {
            slen = sizeof(slice) - 1;
        }
        memcpy(slice, p, slen);
        slice[slen] = '\0';
        memset(&out[n], 0, sizeof(out[n]));
        if (json_str(slice, "document_id", out[n].document_id, sizeof(out[n].document_id)) == 0) {
            (void)json_str(slice, "filename", out[n].filename, sizeof(out[n].filename));
            out[n].percentage = json_num_in(slice, "percentage", 0.0);
            out[n].opened_at = (long long)json_num_in(slice, "opened_at", 0.0);
            out[n].updated_at = (long long)json_num_in(slice, "updated_at", 0.0);
            out[n].finished = json_num_in(slice, "finished", 0.0) != 0.0 ||
                              strstr(slice, "\"finished\": true") ||
                              strstr(slice, "\"finished\":true") || out[n].percentage >= 0.99;
            n++;
        }
        cursor = obj_end + 1;
    }
    free(resp);
    if (count) {
        *count = n;
    }
    return 0;
}
