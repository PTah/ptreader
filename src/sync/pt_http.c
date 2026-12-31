/*
 * HTTP(S) transport for ptsync.
 *
 * TLS is mandatory by default: plain http:// is rejected unless the caller
 * passes allow_plain (settings key sync_allow_plain_http).
 *
 * Backends:
 *   Windows  — WinHTTP (TLS + system trust store, no extra DLLs)
 *   libcurl  — PocketBook firmware ships libcurl built against OpenSSL
 *   sockets  — plain HTTP only, last-resort fallback
 */
#include "pt_http.h"

#include "pt_fs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(PT_HTTP_CURL)
#include <curl/curl.h>
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#define PT_HTTP_SOCKETS 1
#endif

static void copy_str(char *dst, size_t cap, const char *src, size_t n) {
    if (n >= cap) {
        n = cap - 1;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

int pt_http_parse_url(const char *url, int allow_plain, PtUrl *out) {
    const char *p;
    const char *slash;
    const char *colon;
    if (!url || !out) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    p = url;
    if (strncmp(p, "https://", 8) == 0) {
        out->is_tls = 1;
        out->port = 443;
        p += 8;
    } else if (strncmp(p, "http://", 7) == 0) {
        if (!allow_plain) {
            return -1; /* TLS required */
        }
        out->is_tls = 0;
        out->port = 80;
        p += 7;
    } else {
        return -1;
    }
    slash = strchr(p, '/');
    colon = strchr(p, ':');
    if (colon && (!slash || colon < slash)) {
        size_t hn = (size_t)(colon - p);
        copy_str(out->host, sizeof(out->host), p, hn);
        out->port = atoi(colon + 1);
    } else {
        size_t hn = slash ? (size_t)(slash - p) : strlen(p);
        copy_str(out->host, sizeof(out->host), p, hn);
    }
    if (!out->host[0]) {
        return -1;
    }
    if (slash) {
        copy_str(out->path, sizeof(out->path), slash, strlen(slash));
    }
    return 0;
}

#if defined(_WIN32) && !defined(PT_HTTP_CURL)

static void ascii_to_wide(const char *s, wchar_t *w, int cap) {
    MultiByteToWideChar(CP_ACP, 0, s, -1, w, cap);
}

int pt_http_request(const PtUrl *base, const char *method, const char *rel_path,
                    const char *auth_user, const char *auth_key, const char *body,
                    int timeout_ms, char *resp, size_t resp_cap, int *out_status) {
    HINTERNET session = NULL;
    HINTERNET conn = NULL;
    HINTERNET req = NULL;
    wchar_t whost[PT_HTTP_HOST_MAX];
    wchar_t wpath[PT_HTTP_PATH_MAX + 256];
    wchar_t wmethod[16];
    int ok = -1;
    DWORD code = 0;
    DWORD size = sizeof(code);
    char full_path[PT_HTTP_PATH_MAX + 256];

    if (out_status) {
        *out_status = 0;
    }
    if (!resp || resp_cap < 2) {
        return -1;
    }
    resp[0] = '\0';
    snprintf(full_path, sizeof(full_path), "%s%s", base->path[0] ? base->path : "",
             rel_path ? rel_path : "/");
    ascii_to_wide(base->host, whost, PT_HTTP_HOST_MAX);
    ascii_to_wide(full_path, wpath, (int)(sizeof(wpath) / sizeof(wpath[0])));
    ascii_to_wide(method ? method : "GET", wmethod, 16);

    session = WinHttpOpen(L"ptreader/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                          WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        goto done;
    }
    if (timeout_ms > 0) {
        WinHttpSetTimeouts(session, timeout_ms, timeout_ms, timeout_ms, timeout_ms);
    }
    conn = WinHttpConnect(session, whost, (INTERNET_PORT)base->port, 0);
    if (!conn) {
        goto done;
    }
    req = WinHttpOpenRequest(conn, wmethod, wpath, NULL, WINHTTP_NO_REFERER,
                             WINHTTP_DEFAULT_ACCEPT_TYPES,
                             base->is_tls ? WINHTTP_FLAG_SECURE : 0);
    if (!req) {
        goto done;
    }
    if (base->is_tls) {
        /* Test hook only: an integration test may point at a throwaway server
         * with a self-signed certificate. Off unless the variable is set. */
        char insecure[8];
        if (GetEnvironmentVariableA("PTREADER_TLS_INSECURE", insecure, sizeof(insecure)) > 0 &&
            insecure[0] == '1') {
            DWORD flags = SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_CN_INVALID |
                          SECURITY_FLAG_IGNORE_CERT_DATE_INVALID;
            WinHttpSetOption(req, WINHTTP_OPTION_SECURITY_FLAGS, &flags, sizeof(flags));
        }
    }
    if (auth_user && auth_user[0] && auth_key && auth_key[0]) {
        wchar_t wauth[512];
        char auth[400];
        snprintf(auth, sizeof(auth), "X-Auth-User: %s\r\nX-Auth-Key: %s", auth_user, auth_key);
        ascii_to_wide(auth, wauth, 512);
        WinHttpAddRequestHeaders(req, wauth, (DWORD)-1L,
                                 WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    }
    if (body && body[0]) {
        char clen[32];
        snprintf(clen, sizeof(clen), "%u", (unsigned)strlen(body));
        WinHttpAddRequestHeaders(req, L"Content-Type: application/json", (DWORD)-1L,
                                 WINHTTP_ADDREQ_FLAG_ADD);
        {
            wchar_t wclen[48];
            wchar_t hdr[80];
            ascii_to_wide(clen, wclen, 48);
            swprintf(hdr, 80, L"Content-Length: %s", wclen);
            WinHttpAddRequestHeaders(req, hdr, (DWORD)-1L, WINHTTP_ADDREQ_FLAG_ADD);
        }
    }
    if (!WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            body && body[0] ? (LPVOID)body : WINHTTP_NO_REQUEST_DATA,
                            body ? (DWORD)strlen(body) : 0, 0, 0)) {
        goto done;
    }
    if (!WinHttpReceiveResponse(req, NULL)) {
        goto done;
    }
    WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX);
    if (out_status) {
        *out_status = (int)code;
    }
    {
        size_t total = 0;
        for (;;) {
            DWORD avail = 0;
            DWORD got = 0;
            if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0) {
                break;
            }
            if (total + avail + 1 >= resp_cap) {
                avail = (DWORD)(resp_cap - 1 - total);
                if (avail == 0) {
                    break;
                }
            }
            if (!WinHttpReadData(req, resp + total, avail, &got) || got == 0) {
                break;
            }
            total += got;
            resp[total] = '\0';
            if (total + 1 >= resp_cap) {
                break;
            }
        }
    }
    ok = 0;

done:
    if (req) {
        WinHttpCloseHandle(req);
    }
    if (conn) {
        WinHttpCloseHandle(conn);
    }
    if (session) {
        WinHttpCloseHandle(session);
    }
    return ok;
}

static void utf8_to_wide(const char *s, wchar_t *w, int cap) {
    MultiByteToWideChar(CP_UTF8, 0, s ? s : "", -1, w, cap);
}

int pt_http_download(const PtUrl *base, const char *rel_path, const char *auth_user,
                     const char *auth_key, int timeout_ms, const char *dest_path,
                     int *out_status) {
    HINTERNET session = NULL, conn = NULL, req = NULL;
    wchar_t whost[PT_HTTP_HOST_MAX], wpath[PT_HTTP_PATH_MAX + 256];
    char full_path[PT_HTTP_PATH_MAX + 256];
    FILE *out = NULL;
    DWORD code = 0, size = sizeof(code);
    int ok = -1;

    if (out_status) {
        *out_status = 0;
    }
    if (!base || !dest_path) {
        return -1;
    }
    snprintf(full_path, sizeof(full_path), "%s%s", base->path[0] ? base->path : "",
             rel_path ? rel_path : "/");
    ascii_to_wide(base->host, whost, PT_HTTP_HOST_MAX);
    utf8_to_wide(full_path, wpath, (int)(sizeof(wpath) / sizeof(wpath[0])));
    session = WinHttpOpen(L"ptreader/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                          WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        goto done;
    }
    if (timeout_ms > 0) {
        WinHttpSetTimeouts(session, timeout_ms, timeout_ms, timeout_ms, timeout_ms);
    }
    conn = WinHttpConnect(session, whost, (INTERNET_PORT)base->port, 0);
    if (!conn) {
        goto done;
    }
    req = WinHttpOpenRequest(conn, L"GET", wpath, NULL, WINHTTP_NO_REFERER,
                             WINHTTP_DEFAULT_ACCEPT_TYPES,
                             base->is_tls ? WINHTTP_FLAG_SECURE : 0);
    if (!req) {
        goto done;
    }
    if (auth_user && auth_user[0] && auth_key && auth_key[0]) {
        wchar_t wauth[512];
        char auth[400];
        snprintf(auth, sizeof(auth), "X-Auth-User: %s\r\nX-Auth-Key: %s", auth_user, auth_key);
        utf8_to_wide(auth, wauth, 512);
        WinHttpAddRequestHeaders(req, wauth, (DWORD)-1L,
                                 WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    }
    if (!WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(req, NULL)) {
        goto done;
    }
    WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX);
    if (out_status) {
        *out_status = (int)code;
    }
    if (code != 200) {
        ok = 0;
        goto done;
    }
    out = pt_fopen(dest_path, "wb");
    if (!out) {
        goto done;
    }
    for (;;) {
        DWORD avail = 0, got = 0;
        char buf[8192];
        if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0) {
            break;
        }
        if (avail > sizeof(buf)) {
            avail = (DWORD)sizeof(buf);
        }
        if (!WinHttpReadData(req, buf, avail, &got) || got == 0) {
            break;
        }
        if (fwrite(buf, 1, got, out) != got) {
            goto done;
        }
    }
    ok = 0;
done:
    if (out) {
        fclose(out);
        if (ok != 0) {
            remove(dest_path);
        }
    }
    if (req) {
        WinHttpCloseHandle(req);
    }
    if (conn) {
        WinHttpCloseHandle(conn);
    }
    if (session) {
        WinHttpCloseHandle(session);
    }
    return ok;
}

int pt_http_upload(const PtUrl *base, const char *rel_path, const char *auth_user,
                   const char *auth_key, const char *extra_headers, const char *src_path,
                   int timeout_ms, char *resp, size_t resp_cap, int *out_status) {
    HINTERNET session = NULL, conn = NULL, req = NULL;
    wchar_t whost[PT_HTTP_HOST_MAX], wpath[PT_HTTP_PATH_MAX + 256];
    char full_path[PT_HTTP_PATH_MAX + 256];
    FILE *in = NULL;
    unsigned char *body = NULL;
    long sz = 0;
    DWORD code = 0, size = sizeof(code);
    int ok = -1;

    if (out_status) {
        *out_status = 0;
    }
    if (!resp || resp_cap < 2 || !src_path) {
        return -1;
    }
    resp[0] = '\0';
    in = pt_fopen(src_path, "rb");
    if (!in) {
        return -1;
    }
    fseek(in, 0, SEEK_END);
    sz = ftell(in);
    rewind(in);
    if (sz <= 0 || sz > 50 * 1024 * 1024) {
        fclose(in);
        return -1;
    }
    body = (unsigned char *)malloc((size_t)sz);
    if (!body || fread(body, 1, (size_t)sz, in) != (size_t)sz) {
        free(body);
        fclose(in);
        return -1;
    }
    fclose(in);

    snprintf(full_path, sizeof(full_path), "%s%s", base->path[0] ? base->path : "",
             rel_path ? rel_path : "/");
    ascii_to_wide(base->host, whost, PT_HTTP_HOST_MAX);
    utf8_to_wide(full_path, wpath, (int)(sizeof(wpath) / sizeof(wpath[0])));
    session = WinHttpOpen(L"ptreader/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                          WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        goto done;
    }
    if (timeout_ms > 0) {
        WinHttpSetTimeouts(session, timeout_ms, timeout_ms, timeout_ms, timeout_ms);
    }
    conn = WinHttpConnect(session, whost, (INTERNET_PORT)base->port, 0);
    if (!conn) {
        goto done;
    }
    req = WinHttpOpenRequest(conn, L"PUT", wpath, NULL, WINHTTP_NO_REFERER,
                             WINHTTP_DEFAULT_ACCEPT_TYPES,
                             base->is_tls ? WINHTTP_FLAG_SECURE : 0);
    if (!req) {
        goto done;
    }
    {
        wchar_t hdr[800];
        char line[700];
        snprintf(line, sizeof(line), "Content-Type: application/octet-stream\r\nContent-Length: %ld", sz);
        utf8_to_wide(line, hdr, 800);
        WinHttpAddRequestHeaders(req, hdr, (DWORD)-1L, WINHTTP_ADDREQ_FLAG_ADD);
        if (auth_user && auth_user[0] && auth_key && auth_key[0]) {
            snprintf(line, sizeof(line), "X-Auth-User: %s\r\nX-Auth-Key: %s", auth_user, auth_key);
            utf8_to_wide(line, hdr, 800);
            WinHttpAddRequestHeaders(req, hdr, (DWORD)-1L, WINHTTP_ADDREQ_FLAG_ADD);
        }
        if (extra_headers && extra_headers[0]) {
            utf8_to_wide(extra_headers, hdr, 800);
            WinHttpAddRequestHeaders(req, hdr, (DWORD)-1L, WINHTTP_ADDREQ_FLAG_ADD);
        }
    }
    if (!WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, body, (DWORD)sz, (DWORD)sz, 0) ||
        !WinHttpReceiveResponse(req, NULL)) {
        goto done;
    }
    WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX);
    if (out_status) {
        *out_status = (int)code;
    }
    {
        size_t total = 0;
        for (;;) {
            DWORD avail = 0, got = 0;
            if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0) {
                break;
            }
            if (total + avail + 1 >= resp_cap) {
                avail = (DWORD)(resp_cap - 1 - total);
                if (avail == 0) {
                    break;
                }
            }
            if (!WinHttpReadData(req, resp + total, avail, &got) || got == 0) {
                break;
            }
            total += got;
            resp[total] = '\0';
        }
    }
    ok = 0;
done:
    free(body);
    if (req) {
        WinHttpCloseHandle(req);
    }
    if (conn) {
        WinHttpCloseHandle(conn);
    }
    if (session) {
        WinHttpCloseHandle(session);
    }
    return ok;
}

#elif defined(PT_HTTP_CURL)

typedef struct {
    char *buf;
    size_t cap;
    size_t len;
} CurlSink;

static size_t curl_write_cb(char *ptr, size_t size, size_t nmemb, void *userdata) {
    CurlSink *sink = (CurlSink *)userdata;
    size_t n = size * nmemb;
    if (!sink || sink->cap < 2) {
        return 0;
    }
    if (sink->len + n >= sink->cap) {
        n = sink->cap - 1 - sink->len;
    }
    if (n > 0) {
        memcpy(sink->buf + sink->len, ptr, n);
        sink->len += n;
        sink->buf[sink->len] = '\0';
    }
    return size * nmemb;
}

int pt_http_request(const PtUrl *base, const char *method, const char *rel_path,
                    const char *auth_user, const char *auth_key, const char *body,
                    int timeout_ms, char *resp, size_t resp_cap, int *out_status) {
    CURL *curl;
    CURLcode rc;
    struct curl_slist *headers = NULL;
    char url[600];
    char auth_user_hdr[256];
    char auth_key_hdr[256];
    CurlSink sink;
    long status = 0;

    if (out_status) {
        *out_status = 0;
    }
    if (!resp || resp_cap < 2) {
        return -1;
    }
    resp[0] = '\0';
    snprintf(url, sizeof(url), "%s://%s:%d%s%s", base->is_tls ? "https" : "http", base->host,
             base->port, base->path, rel_path ? rel_path : "/");

    curl = curl_easy_init();
    if (!curl) {
        return -1;
    }
    sink.buf = resp;
    sink.cap = resp_cap;
    sink.len = 0;

    headers = curl_slist_append(headers, "Content-Type: application/json");
    if (auth_user && auth_user[0] && auth_key && auth_key[0]) {
        snprintf(auth_user_hdr, sizeof(auth_user_hdr), "X-Auth-User: %s", auth_user);
        snprintf(auth_key_hdr, sizeof(auth_key_hdr), "X-Auth-Key: %s", auth_key);
        headers = curl_slist_append(headers, auth_user_hdr);
        headers = curl_slist_append(headers, auth_key_hdr);
    }

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "ptreader/1.0");
    if (timeout_ms > 0) {
        curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, (long)timeout_ms);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, (long)timeout_ms);
    }
    if (base->is_tls) {
        /* Firmware ships a CA bundle; verify when present, otherwise
         * tolerate the device's own trust store. */
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    }
    if (body && body[0]) {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)strlen(body));
    }
    if (method && strcmp(method, "PUT") == 0) {
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "PUT");
    } else if (method && strcmp(method, "POST") == 0) {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
    } else if (method && strcmp(method, "GET") != 0) {
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method);
    }

    rc = curl_easy_perform(curl);
    if (rc == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
        if (out_status) {
            *out_status = (int)status;
        }
    }
    curl_easy_cleanup(curl);
    if (headers) {
        curl_slist_free_all(headers);
    }
    return rc == CURLE_OK ? 0 : -1;
}

typedef struct {
    FILE *fp;
} CurlFileSink;

static size_t curl_file_cb(char *ptr, size_t size, size_t nmemb, void *userdata) {
    CurlFileSink *sink = (CurlFileSink *)userdata;
    return fwrite(ptr, size, nmemb, sink->fp);
}

int pt_http_download(const PtUrl *base, const char *rel_path, const char *auth_user,
                     const char *auth_key, int timeout_ms, const char *dest_path,
                     int *out_status) {
    CURL *curl;
    CURLcode rc;
    struct curl_slist *headers = NULL;
    char url[600];
    char auth_user_hdr[256];
    char auth_key_hdr[256];
    CurlFileSink sink;
    long status = 0;
    FILE *fp;

    if (out_status) {
        *out_status = 0;
    }
    if (!base || !dest_path) {
        return -1;
    }
    snprintf(url, sizeof(url), "%s://%s:%d%s%s", base->is_tls ? "https" : "http", base->host,
             base->port, base->path, rel_path ? rel_path : "/");
    fp = pt_fopen(dest_path, "wb");
    if (!fp) {
        return -1;
    }
    sink.fp = fp;
    curl = curl_easy_init();
    if (!curl) {
        fclose(fp);
        remove(dest_path);
        return -1;
    }
    if (auth_user && auth_user[0] && auth_key && auth_key[0]) {
        snprintf(auth_user_hdr, sizeof(auth_user_hdr), "X-Auth-User: %s", auth_user);
        snprintf(auth_key_hdr, sizeof(auth_key_hdr), "X-Auth-Key: %s", auth_key);
        headers = curl_slist_append(headers, auth_user_hdr);
        headers = curl_slist_append(headers, auth_key_hdr);
    }
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_file_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "ptreader/1.0");
    if (timeout_ms > 0) {
        curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, (long)timeout_ms);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, (long)timeout_ms);
    }
    if (base->is_tls) {
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    }
    rc = curl_easy_perform(curl);
    if (rc == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
        if (out_status) {
            *out_status = (int)status;
        }
    }
    curl_easy_cleanup(curl);
    if (headers) {
        curl_slist_free_all(headers);
    }
    fclose(fp);
    if (rc != CURLE_OK || status != 200) {
        remove(dest_path);
        return rc == CURLE_OK ? 0 : -1;
    }
    return 0;
}

int pt_http_upload(const PtUrl *base, const char *rel_path, const char *auth_user,
                   const char *auth_key, const char *extra_headers, const char *src_path,
                   int timeout_ms, char *resp, size_t resp_cap, int *out_status) {
    CURL *curl;
    CURLcode rc;
    struct curl_slist *headers = NULL;
    char url[600];
    char auth_user_hdr[256];
    char auth_key_hdr[256];
    CurlSink sink;
    long status = 0;
    FILE *in;
    unsigned char *body = NULL;
    long sz = 0;

    if (out_status) {
        *out_status = 0;
    }
    if (!resp || resp_cap < 2 || !src_path) {
        return -1;
    }
    resp[0] = '\0';
    in = pt_fopen(src_path, "rb");
    if (!in) {
        return -1;
    }
    fseek(in, 0, SEEK_END);
    sz = ftell(in);
    rewind(in);
    if (sz <= 0 || sz > 50 * 1024 * 1024) {
        fclose(in);
        return -1;
    }
    body = (unsigned char *)malloc((size_t)sz);
    if (!body || fread(body, 1, (size_t)sz, in) != (size_t)sz) {
        free(body);
        fclose(in);
        return -1;
    }
    fclose(in);
    snprintf(url, sizeof(url), "%s://%s:%d%s%s", base->is_tls ? "https" : "http", base->host,
             base->port, base->path, rel_path ? rel_path : "/");
    curl = curl_easy_init();
    if (!curl) {
        free(body);
        return -1;
    }
    sink.buf = resp;
    sink.cap = resp_cap;
    sink.len = 0;
    headers = curl_slist_append(headers, "Content-Type: application/octet-stream");
    if (auth_user && auth_user[0] && auth_key && auth_key[0]) {
        snprintf(auth_user_hdr, sizeof(auth_user_hdr), "X-Auth-User: %s", auth_user);
        snprintf(auth_key_hdr, sizeof(auth_key_hdr), "X-Auth-Key: %s", auth_key);
        headers = curl_slist_append(headers, auth_user_hdr);
        headers = curl_slist_append(headers, auth_key_hdr);
    }
    if (extra_headers && extra_headers[0]) {
        char tmp[512];
        const char *p = extra_headers;
        while (*p) {
            size_t n = 0;
            while (p[n] && !(p[n] == '\r' && p[n + 1] == '\n')) {
                n++;
            }
            if (n > 0 && n < sizeof(tmp)) {
                memcpy(tmp, p, n);
                tmp[n] = '\0';
                headers = curl_slist_append(headers, tmp);
            }
            p += n;
            if (p[0] == '\r' && p[1] == '\n') {
                p += 2;
            } else if (*p) {
                p++;
            }
        }
    }
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "PUT");
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, sz);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "ptreader/1.0");
    if (timeout_ms > 0) {
        curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, (long)timeout_ms);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, (long)timeout_ms);
    }
    if (base->is_tls) {
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    }
    rc = curl_easy_perform(curl);
    if (rc == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
        if (out_status) {
            *out_status = (int)status;
        }
    }
    curl_easy_cleanup(curl);
    if (headers) {
        curl_slist_free_all(headers);
    }
    free(body);
    return rc == CURLE_OK ? 0 : -1;
}

#elif defined(PT_HTTP_SOCKETS)

typedef int pt_sock_t;
#define PT_INVALID_SOCK (-1)

static pt_sock_t connect_host(const PtUrl *u) {
    char portstr[16];
    struct addrinfo hints, *res = NULL, *rp;
    pt_sock_t s = PT_INVALID_SOCK;
    snprintf(portstr, sizeof(portstr), "%d", u->port);
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(u->host, portstr, &hints, &res) != 0) {
        return PT_INVALID_SOCK;
    }
    for (rp = res; rp; rp = rp->ai_next) {
        s = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
        if (s == PT_INVALID_SOCK) {
            continue;
        }
        if (connect(s, rp->ai_addr, (int)rp->ai_addrlen) == 0) {
            break;
        }
        close(s);
        s = PT_INVALID_SOCK;
    }
    freeaddrinfo(res);
    return s;
}

int pt_http_request(const PtUrl *base, const char *method, const char *rel_path,
                    const char *auth_user, const char *auth_key, const char *body,
                    int timeout_ms, char *resp, size_t resp_cap, int *out_status) {
    pt_sock_t s;
    char req[2048];
    char auth[300] = "";
    char buf[4096];
    size_t body_len = body ? strlen(body) : 0;
    int n, total = 0;
    char *hdr_end;
    int status = 0;
    (void)timeout_ms;

    if (out_status) {
        *out_status = 0;
    }
    if (!resp || resp_cap < 2) {
        return -1;
    }
    resp[0] = '\0';
    if (base->is_tls) {
        return -1; /* no TLS in this backend */
    }
    s = connect_host(base);
    if (s == PT_INVALID_SOCK) {
        return -1;
    }
    if (auth_user && auth_user[0] && auth_key && auth_key[0]) {
        snprintf(auth, sizeof(auth), "X-Auth-User: %s\r\nX-Auth-Key: %s\r\n", auth_user, auth_key);
    }
    snprintf(req, sizeof(req),
             "%s %s%s HTTP/1.0\r\n"
             "Host: %s\r\n"
             "Connection: close\r\n"
             "Content-Type: application/json\r\n"
             "Content-Length: %u\r\n"
             "%s"
             "\r\n"
             "%s",
             method ? method : "GET", base->path, rel_path ? rel_path : "/", base->host,
             (unsigned)body_len, auth, body ? body : "");
    if (send(s, req, (int)strlen(req), 0) < 0) {
        close(s);
        return -1;
    }
    while ((n = (int)recv(s, buf, sizeof(buf), 0)) > 0) {
        if ((size_t)total + (size_t)n >= resp_cap) {
            n = (int)(resp_cap - 1 - (size_t)total);
            if (n <= 0) {
                break;
            }
        }
        memcpy(resp + total, buf, (size_t)n);
        total += n;
    }
    resp[total] = '\0';
    close(s);
    if (strncmp(resp, "HTTP/", 5) == 0) {
        sscanf(resp, "HTTP/%*s %d", &status);
    }
    if (out_status) {
        *out_status = status;
    }
    hdr_end = strstr(resp, "\r\n\r\n");
    if (hdr_end) {
        memmove(resp, hdr_end + 4, strlen(hdr_end + 4) + 1);
    }
    return 0;
}

int pt_http_download(const PtUrl *base, const char *rel_path, const char *auth_user,
                     const char *auth_key, int timeout_ms, const char *dest_path,
                     int *out_status) {
    pt_sock_t s;
    char req[2048];
    char auth[300] = "";
    char buf[4096];
    char head[8192];
    int n, total = 0, status = 0;
    char *hdr_end;
    FILE *out;
    (void)timeout_ms;
    if (out_status) {
        *out_status = 0;
    }
    if (!base || !dest_path || base->is_tls) {
        return -1;
    }
    s = connect_host(base);
    if (s == PT_INVALID_SOCK) {
        return -1;
    }
    if (auth_user && auth_user[0] && auth_key && auth_key[0]) {
        snprintf(auth, sizeof(auth), "X-Auth-User: %s\r\nX-Auth-Key: %s\r\n", auth_user, auth_key);
    }
    snprintf(req, sizeof(req),
             "GET %s%s HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n%s\r\n",
             base->path, rel_path ? rel_path : "/", base->host, auth);
    if (send(s, req, (int)strlen(req), 0) < 0) {
        close(s);
        return -1;
    }
    while (total < (int)sizeof(head) - 1 && (n = (int)recv(s, head + total, sizeof(head) - 1 - total, 0)) > 0) {
        total += n;
        head[total] = '\0';
        if (strstr(head, "\r\n\r\n")) {
            break;
        }
    }
    head[total] = '\0';
    if (strncmp(head, "HTTP/", 5) == 0) {
        sscanf(head, "HTTP/%*s %d", &status);
    }
    if (out_status) {
        *out_status = status;
    }
    hdr_end = strstr(head, "\r\n\r\n");
    if (status != 200 || !hdr_end) {
        close(s);
        return 0;
    }
    out = pt_fopen(dest_path, "wb");
    if (!out) {
        close(s);
        return -1;
    }
    {
        size_t already = (size_t)(total - (int)((hdr_end + 4) - head));
        if (already > 0) {
            fwrite(hdr_end + 4, 1, already, out);
        }
    }
    while ((n = (int)recv(s, buf, sizeof(buf), 0)) > 0) {
        fwrite(buf, 1, (size_t)n, out);
    }
    fclose(out);
    close(s);
    return 0;
}

int pt_http_upload(const PtUrl *base, const char *rel_path, const char *auth_user,
                   const char *auth_key, const char *extra_headers, const char *src_path,
                   int timeout_ms, char *resp, size_t resp_cap, int *out_status) {
    pt_sock_t s;
    char req[2048];
    char auth[300] = "";
    char buf[4096];
    FILE *in;
    long sz;
    int n, total = 0, status = 0;
    char *hdr_end;
    (void)timeout_ms;
    if (out_status) {
        *out_status = 0;
    }
    if (!resp || resp_cap < 2 || !base || !src_path || base->is_tls) {
        return -1;
    }
    resp[0] = '\0';
    in = pt_fopen(src_path, "rb");
    if (!in) {
        return -1;
    }
    fseek(in, 0, SEEK_END);
    sz = ftell(in);
    rewind(in);
    s = connect_host(base);
    if (s == PT_INVALID_SOCK) {
        fclose(in);
        return -1;
    }
    if (auth_user && auth_user[0] && auth_key && auth_key[0]) {
        snprintf(auth, sizeof(auth), "X-Auth-User: %s\r\nX-Auth-Key: %s\r\n", auth_user, auth_key);
    }
    snprintf(req, sizeof(req),
             "PUT %s%s HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n"
             "Content-Type: application/octet-stream\r\nContent-Length: %ld\r\n%s%s\r\n",
             base->path, rel_path ? rel_path : "/", base->host, sz, auth,
             extra_headers ? extra_headers : "");
    if (send(s, req, (int)strlen(req), 0) < 0) {
        fclose(in);
        close(s);
        return -1;
    }
    while ((n = (int)fread(buf, 1, sizeof(buf), in)) > 0) {
        if (send(s, buf, n, 0) < 0) {
            fclose(in);
            close(s);
            return -1;
        }
    }
    fclose(in);
    while ((n = (int)recv(s, buf, sizeof(buf), 0)) > 0) {
        if ((size_t)total + (size_t)n >= resp_cap) {
            n = (int)(resp_cap - 1 - (size_t)total);
            if (n <= 0) {
                break;
            }
        }
        memcpy(resp + total, buf, (size_t)n);
        total += n;
    }
    resp[total] = '\0';
    close(s);
    if (strncmp(resp, "HTTP/", 5) == 0) {
        sscanf(resp, "HTTP/%*s %d", &status);
    }
    if (out_status) {
        *out_status = status;
    }
    hdr_end = strstr(resp, "\r\n\r\n");
    if (hdr_end) {
        memmove(resp, hdr_end + 4, strlen(hdr_end + 4) + 1);
    }
    return 0;
}

#else

int pt_http_request(const PtUrl *base, const char *method, const char *rel_path,
                    const char *auth_user, const char *auth_key, const char *body,
                    int timeout_ms, char *resp, size_t resp_cap, int *out_status) {
    (void)base;
    (void)method;
    (void)rel_path;
    (void)auth_user;
    (void)auth_key;
    (void)body;
    (void)timeout_ms;
    (void)resp;
    (void)resp_cap;
    if (out_status) {
        *out_status = 0;
    }
    return -1;
}

int pt_http_download(const PtUrl *base, const char *rel_path, const char *auth_user,
                     const char *auth_key, int timeout_ms, const char *dest_path,
                     int *out_status) {
    (void)base;
    (void)rel_path;
    (void)auth_user;
    (void)auth_key;
    (void)timeout_ms;
    (void)dest_path;
    if (out_status) {
        *out_status = 0;
    }
    return -1;
}

int pt_http_upload(const PtUrl *base, const char *rel_path, const char *auth_user,
                   const char *auth_key, const char *extra_headers, const char *src_path,
                   int timeout_ms, char *resp, size_t resp_cap, int *out_status) {
    (void)base;
    (void)rel_path;
    (void)auth_user;
    (void)auth_key;
    (void)extra_headers;
    (void)src_path;
    (void)timeout_ms;
    (void)resp;
    (void)resp_cap;
    if (out_status) {
        *out_status = 0;
    }
    return -1;
}

#endif
