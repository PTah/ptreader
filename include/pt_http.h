#ifndef PT_HTTP_H
#define PT_HTTP_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PT_HTTP_HOST_MAX 192
#define PT_HTTP_PATH_MAX 256

typedef struct PtUrl {
    int is_tls;
    char host[PT_HTTP_HOST_MAX];
    int port;
    char path[PT_HTTP_PATH_MAX]; /* base path, "" for none */
} PtUrl;

/* Parse "http://host[:port][/base]" or "https://...".
 * Returns 0 on success, -1 on malformed or on plain HTTP when allow_plain is 0. */
int pt_http_parse_url(const char *url, int allow_plain, PtUrl *out);

/* Perform one request. Returns 0 when a response was received (any status),
 * -1 on transport error. Body is NUL-terminated in resp. */
int pt_http_request(const PtUrl *base, const char *method, const char *rel_path,
                    const char *auth_user, const char *auth_key, const char *body,
                    int timeout_ms, char *resp, size_t resp_cap, int *out_status);

/* Download response body into dest_path. Returns 0 on transport success. */
int pt_http_download(const PtUrl *base, const char *rel_path, const char *auth_user,
                     const char *auth_key, int timeout_ms, const char *dest_path,
                     int *out_status);

/* PUT file bytes. extra_headers is "Name: value\r\n..." or NULL. */
int pt_http_upload(const PtUrl *base, const char *rel_path, const char *auth_user,
                   const char *auth_key, const char *extra_headers, const char *src_path,
                   int timeout_ms, char *resp, size_t resp_cap, int *out_status);

#ifdef __cplusplus
}
#endif

#endif
