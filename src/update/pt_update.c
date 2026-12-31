/*
 * Self-update for the Windows reader, modelled on NotCursor:
 *   GitHub releases/latest → pick ptreader-win-X.Y.Z.zip
 *   sha256 sidecar of the exe inside the zip
 *   download, extract, spawn the same binary with --apply-update
 *   helper waits for the old PID, renames exe to .old, copies, relaunches
 *
 * Network errors on the quiet start check are ignored by the UI.
 */
#include "pt_update.h"

#include "pt_fs.h"
#include "pt_http.h"
#include "pt_version.h"
#include "pt_zip.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#include <shellapi.h>
#else
#include <unistd.h>
#endif

#define PT_UPDATE_REPO "PTah/ptreader"
#define PT_UPDATE_API "https://api.github.com/repos/" PT_UPDATE_REPO "/releases/latest"
#define PT_UPDATE_PAGE "https://github.com/" PT_UPDATE_REPO "/releases/latest"
#define PT_UPDATE_JSON_CAP (1024 * 1024)
#define PT_UPDATE_API_TIMEOUT 45000
#define PT_UPDATE_DL_TIMEOUT 120000

/* --- sha256 ----------------------------------------------------------- */

typedef struct {
    unsigned int h[8];
    unsigned long long bits;
    unsigned char buf[64];
    size_t n;
} Sha256;

static unsigned int rotr32(unsigned int x, int n) {
    return (x >> n) | (x << (32 - n));
}

static void sha256_init(Sha256 *s) {
    s->h[0] = 0x6a09e667u;
    s->h[1] = 0xbb67ae85u;
    s->h[2] = 0x3c6ef372u;
    s->h[3] = 0xa54ff53au;
    s->h[4] = 0x510e527fu;
    s->h[5] = 0x9b05688cu;
    s->h[6] = 0x1f83d9abu;
    s->h[7] = 0x5be0cd19u;
    s->bits = 0;
    s->n = 0;
}

static void sha256_block(Sha256 *s, const unsigned char *p) {
    static const unsigned int K[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u,
        0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
        0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u,
        0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
        0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
        0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
        0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au,
        0x5b9cca4fu, 0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
        0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
    unsigned int w[64];
    unsigned int a, b, c, d, e, f, g, h;
    int i;
    for (i = 0; i < 16; ++i) {
        w[i] = ((unsigned int)p[i * 4] << 24) | ((unsigned int)p[i * 4 + 1] << 16) |
               ((unsigned int)p[i * 4 + 2] << 8) | (unsigned int)p[i * 4 + 3];
    }
    for (i = 16; i < 64; ++i) {
        unsigned int s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        unsigned int s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = s->h[0];
    b = s->h[1];
    c = s->h[2];
    d = s->h[3];
    e = s->h[4];
    f = s->h[5];
    g = s->h[6];
    h = s->h[7];
    for (i = 0; i < 64; ++i) {
        unsigned int S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        unsigned int ch = (e & f) ^ ((~e) & g);
        unsigned int t1 = h + S1 + ch + K[i] + w[i];
        unsigned int S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        unsigned int maj = (a & b) ^ (a & c) ^ (b & c);
        unsigned int t2 = S0 + maj;
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }
    s->h[0] += a;
    s->h[1] += b;
    s->h[2] += c;
    s->h[3] += d;
    s->h[4] += e;
    s->h[5] += f;
    s->h[6] += g;
    s->h[7] += h;
}

static void sha256_update(Sha256 *s, const unsigned char *data, size_t len) {
    s->bits += (unsigned long long)len * 8ull;
    while (len > 0) {
        size_t take = 64 - s->n;
        if (take > len) {
            take = len;
        }
        memcpy(s->buf + s->n, data, take);
        s->n += take;
        data += take;
        len -= take;
        if (s->n == 64) {
            sha256_block(s, s->buf);
            s->n = 0;
        }
    }
}

static void sha256_final(Sha256 *s, unsigned char out[32]) {
    unsigned long long bits = s->bits;
    int i;
    s->buf[s->n++] = 0x80;
    if (s->n > 56) {
        while (s->n < 64) {
            s->buf[s->n++] = 0;
        }
        sha256_block(s, s->buf);
        s->n = 0;
    }
    while (s->n < 56) {
        s->buf[s->n++] = 0;
    }
    for (i = 7; i >= 0; --i) {
        s->buf[s->n++] = (unsigned char)((bits >> (i * 8)) & 0xff);
    }
    sha256_block(s, s->buf);
    for (i = 0; i < 8; ++i) {
        out[i * 4] = (unsigned char)(s->h[i] >> 24);
        out[i * 4 + 1] = (unsigned char)(s->h[i] >> 16);
        out[i * 4 + 2] = (unsigned char)(s->h[i] >> 8);
        out[i * 4 + 3] = (unsigned char)s->h[i];
    }
}

static void hex32(const unsigned char in[32], char *out) {
    static const char *hexd = "0123456789abcdef";
    int i;
    for (i = 0; i < 32; ++i) {
        out[i * 2] = hexd[(in[i] >> 4) & 0xf];
        out[i * 2 + 1] = hexd[in[i] & 0xf];
    }
    out[64] = '\0';
}

int pt_update_sha256_file(const char *path, char *out, size_t cap) {
    FILE *f;
    Sha256 s;
    unsigned char buf[4096];
    unsigned char digest[32];
    size_t n;
    if (!path || !out || cap < 65) {
        return -1;
    }
    f = pt_fopen(path, "rb");
    if (!f) {
        return -1;
    }
    sha256_init(&s);
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        sha256_update(&s, buf, n);
    }
    fclose(f);
    sha256_final(&s, digest);
    hex32(digest, out);
    return 0;
}

int pt_update_parse_sha256(const char *text, char *out, size_t cap) {
    const char *p;
    if (!text || !out || cap < 65) {
        return -1;
    }
    for (p = text; *p; ++p) {
        int i;
        int ok = 1;
        for (i = 0; i < 64; ++i) {
            unsigned char c = (unsigned char)p[i];
            if (!isxdigit(c)) {
                ok = 0;
                break;
            }
        }
        if (!ok) {
            continue;
        }
        if (p[64] && isxdigit((unsigned char)p[64])) {
            continue;
        }
        if (p > text && isxdigit((unsigned char)p[-1])) {
            continue;
        }
        for (i = 0; i < 64; ++i) {
            unsigned char c = (unsigned char)p[i];
            out[i] = (char)((c >= 'A' && c <= 'F') ? (c - 'A' + 'a') : c);
        }
        out[64] = '\0';
        return 0;
    }
    return -1;
}

/* --- versions --------------------------------------------------------- */

const char *pt_update_current_version(void) {
    return PT_VERSION;
}

static int parse_version(const char *s, int *out, int cap) {
    int n = 0;
    if (!s) {
        return 0;
    }
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    if (*s == 'v' || *s == 'V') {
        s++;
    }
    while (*s && n < cap) {
        int v = 0;
        if (!isdigit((unsigned char)*s)) {
            break;
        }
        while (isdigit((unsigned char)*s)) {
            v = v * 10 + (*s - '0');
            s++;
        }
        out[n++] = v;
        if (*s == '.') {
            s++;
            continue;
        }
        break;
    }
    return n;
}

int pt_update_compare_versions(const char *a, const char *b) {
    int av[8], bv[8];
    int an, bn, n, i;
    memset(av, 0, sizeof(av));
    memset(bv, 0, sizeof(bv));
    an = parse_version(a, av, 8);
    bn = parse_version(b, bv, 8);
    n = an > bn ? an : bn;
    for (i = 0; i < n; ++i) {
        int x = i < an ? av[i] : 0;
        int y = i < bn ? bv[i] : 0;
        if (x < y) {
            return -1;
        }
        if (x > y) {
            return 1;
        }
    }
    return 0;
}

/* --- http helpers ----------------------------------------------------- */

static void copy_str(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) {
        return;
    }
    if (!src) {
        dst[0] = '\0';
        return;
    }
    strncpy(dst, src, cap - 1);
    dst[cap - 1] = '\0';
}

static int http_get_body(const char *url, int timeout_ms, char *resp, size_t cap, int *status) {
    PtUrl u;
    int attempt;
    if (status) {
        *status = 0;
    }
    if (pt_http_parse_url(url, 0, &u) != 0) {
        return -1;
    }
    for (attempt = 0; attempt < 3; ++attempt) {
        int st = 0;
        if (attempt > 0) {
#ifdef _WIN32
            Sleep((DWORD)(attempt * 700));
#else
            sleep((unsigned int)attempt);
#endif
        }
        if (pt_http_request(&u, "GET", "", NULL, NULL, NULL, timeout_ms, resp, cap, &st) != 0) {
            continue;
        }
        if (status) {
            *status = st;
        }
        if (st >= 500) {
            continue;
        }
        return 0;
    }
    return -1;
}

static int http_download(const char *url, const char *dest, int timeout_ms, int *status) {
    PtUrl u;
    int st = 0;
    if (status) {
        *status = 0;
    }
    if (pt_http_parse_url(url, 0, &u) != 0) {
        return -1;
    }
    if (pt_http_download(&u, "", NULL, NULL, timeout_ms, dest, &st) != 0) {
        return -1;
    }
    if (status) {
        *status = st;
    }
    return st == 200 ? 0 : -1;
}

static int json_quoted(const char *json, const char *key, char *out, size_t cap) {
    char pat[64];
    const char *p;
    size_t n;
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    p = strstr(json, pat);
    if (!p) {
        return -1;
    }
    p = strchr(p + strlen(pat), ':');
    if (!p) {
        return -1;
    }
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') {
        p++;
    }
    if (*p != '"') {
        return -1;
    }
    p++;
    n = 0;
    while (*p && *p != '"' && n + 1 < cap) {
        if (*p == '\\' && p[1]) {
            p++;
        }
        out[n++] = *p++;
    }
    out[n] = '\0';
    return n > 0 ? 0 : -1;
}

static int json_bool_true(const char *json, const char *key) {
    char pat[64];
    const char *p;
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    p = strstr(json, pat);
    if (!p) {
        return 0;
    }
    p = strchr(p + strlen(pat), ':');
    if (!p) {
        return 0;
    }
    p++;
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    return strncmp(p, "true", 4) == 0;
}

static int ends_with_ci(const char *s, const char *suf) {
    size_t n, m, i;
    if (!s || !suf) {
        return 0;
    }
    n = strlen(s);
    m = strlen(suf);
    if (m > n) {
        return 0;
    }
    for (i = 0; i < m; ++i) {
        unsigned char a = (unsigned char)s[n - m + i];
        unsigned char b = (unsigned char)suf[i];
        if (a >= 'A' && a <= 'Z') {
            a = (unsigned char)(a - 'A' + 'a');
        }
        if (b >= 'A' && b <= 'Z') {
            b = (unsigned char)(b - 'A' + 'a');
        }
        if (a != b) {
            return 0;
        }
    }
    return 1;
}

static int pick_named_asset(const char *json, const char *want_name, char *url, size_t cap) {
    const char *p = json;
    char name[PT_UPDATE_NAME_MAX];
    while ((p = strstr(p, "\"name\"")) != NULL) {
        const char *obj = p;
        const char *next;
        if (json_quoted(obj, "name", name, sizeof(name)) == 0 && strcmp(name, want_name) == 0) {
            if (json_quoted(obj, "browser_download_url", url, cap) == 0) {
                return 0;
            }
        }
        next = strstr(p + 6, "\"name\"");
        (void)next;
        p += 6;
    }
    return -1;
}

static int pick_zip_asset(const char *json, char *name, size_t name_cap, char *url, size_t url_cap) {
    const char *p = json;
    while ((p = strstr(p, "\"name\"")) != NULL) {
        char got[PT_UPDATE_NAME_MAX];
        if (json_quoted(p, "name", got, sizeof(got)) == 0 &&
            strncmp(got, "ptreader-win-", 13) == 0 && ends_with_ci(got, ".zip")) {
            if (json_quoted(p, "browser_download_url", url, url_cap) == 0) {
                copy_str(name, name_cap, got);
                return 0;
            }
        }
        p += 6;
    }
    return -1;
}

#ifdef _WIN32
static int utf8_to_wide(const char *u8, wchar_t *w, int cap) {
    return MultiByteToWideChar(CP_UTF8, 0, u8 ? u8 : "", -1, w, cap) > 0 ? 0 : -1;
}

static int wide_to_utf8(const wchar_t *w, char *u8, int cap) {
    return WideCharToMultiByte(CP_UTF8, 0, w ? w : L"", -1, u8, cap, NULL, NULL) > 0 ? 0 : -1;
}

static int latest_tag_from_redirect(char *tag, size_t cap) {
    HINTERNET session = NULL, conn = NULL, req = NULL;
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    DWORD code = 0, size = sizeof(code);
    wchar_t loc[512];
    DWORD loc_len = sizeof(loc);
    char loc8[512];
    const char *base;
    int ok = -1;

    session = WinHttpOpen(L"ptreader/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                          WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        goto done;
    }
    WinHttpSetTimeouts(session, PT_UPDATE_API_TIMEOUT, PT_UPDATE_API_TIMEOUT, PT_UPDATE_API_TIMEOUT,
                       PT_UPDATE_API_TIMEOUT);
    conn = WinHttpConnect(session, L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!conn) {
        goto done;
    }
    req = WinHttpOpenRequest(conn, L"GET", L"/PTah/ptreader/releases/latest", NULL,
                             WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!req) {
        goto done;
    }
    WinHttpSetOption(req, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
    if (!WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(req, NULL)) {
        goto done;
    }
    WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX);
    if (code < 300 || code >= 400) {
        goto done;
    }
    if (!WinHttpQueryHeaders(req, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, loc, &loc_len,
                             WINHTTP_NO_HEADER_INDEX)) {
        goto done;
    }
    if (wide_to_utf8(loc, loc8, (int)sizeof(loc8)) != 0) {
        goto done;
    }
    base = strrchr(loc8, '/');
    base = base ? base + 1 : loc8;
    if (base[0] != 'v' && base[0] != 'V') {
        goto done;
    }
    {
        int parts[8];
        if (parse_version(base, parts, 8) <= 0) {
            goto done;
        }
    }
    copy_str(tag, cap, base);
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
#endif

static void fill_synthetic(PtUpdateInfo *info, const char *tag) {
    const char *ver = tag;
    if (ver[0] == 'v' || ver[0] == 'V') {
        ver++;
    }
    copy_str(info->latest, sizeof(info->latest), ver);
    snprintf(info->asset_name, sizeof(info->asset_name), "ptreader-win-%s.zip", ver);
    snprintf(info->asset_url, sizeof(info->asset_url),
             "https://github.com/" PT_UPDATE_REPO "/releases/download/%s/%s", tag, info->asset_name);
    snprintf(info->sidecar_url, sizeof(info->sidecar_url), "%s.sha256", info->asset_url);
    info->asset_found = 1;
}

static void local_exe_path(char *out, size_t cap) {
    out[0] = '\0';
#ifdef _WIN32
    {
        wchar_t w[MAX_PATH];
        DWORD n = GetModuleFileNameW(NULL, w, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            wide_to_utf8(w, out, (int)cap);
        }
    }
#else
    (void)cap;
#endif
}

static void decide(PtUpdateInfo *info) {
    int cmp = pt_update_compare_versions(info->latest, info->current);
    info->available = 0;
    info->same_version = 0;
    if (cmp > 0) {
        info->available = 1;
    } else if (cmp == 0 && info->build_differs) {
        info->available = 1;
        info->same_version = 1;
    }
}

int pt_update_check(PtUpdateInfo *out) {
    char *json = NULL;
    int status = 0;
    char tag[PT_UPDATE_VER_MAX];
    char sidecar_name[PT_UPDATE_NAME_MAX];
    char sidecar_body[256];
    int used_fallback = 0;

    if (!out) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    copy_str(out->current, sizeof(out->current), PT_VERSION);
    {
        char exe[512];
        local_exe_path(exe, sizeof(exe));
        if (exe[0]) {
            (void)pt_update_sha256_file(exe, out->local_hash, sizeof(out->local_hash));
        }
    }

    json = (char *)malloc(PT_UPDATE_JSON_CAP);
    if (!json) {
        copy_str(out->error, sizeof(out->error), "нет памяти");
        return -1;
    }
    json[0] = '\0';
    if (http_get_body(PT_UPDATE_API, PT_UPDATE_API_TIMEOUT, json, PT_UPDATE_JSON_CAP, &status) != 0 ||
        status != 200 || json_quoted(json, "tag_name", tag, sizeof(tag)) != 0 ||
        json_bool_true(json, "draft") || json_bool_true(json, "prerelease")) {
#ifdef _WIN32
        if (latest_tag_from_redirect(tag, sizeof(tag)) == 0) {
            used_fallback = 1;
        } else
#endif
        {
            snprintf(out->error, sizeof(out->error), "GitHub недоступен (HTTP %d)", status);
            free(json);
            return -1;
        }
    }

    if (used_fallback) {
        fill_synthetic(out, tag);
    } else {
        const char *ver = tag;
        if (ver[0] == 'v' || ver[0] == 'V') {
            ver++;
        }
        copy_str(out->latest, sizeof(out->latest), ver);
        if (pick_zip_asset(json, out->asset_name, sizeof(out->asset_name), out->asset_url,
                           sizeof(out->asset_url)) == 0) {
            out->asset_found = 1;
            snprintf(sidecar_name, sizeof(sidecar_name), "%s.sha256", out->asset_name);
            (void)pick_named_asset(json, sidecar_name, out->sidecar_url, sizeof(out->sidecar_url));
        } else {
            fill_synthetic(out, tag);
        }
    }
    free(json);

    if (pt_update_compare_versions(out->latest, out->current) == 0 && out->sidecar_url[0]) {
        int st = 0;
        sidecar_body[0] = '\0';
        if (http_get_body(out->sidecar_url, 20000, sidecar_body, sizeof(sidecar_body), &st) == 0 &&
            st == 200 && pt_update_parse_sha256(sidecar_body, out->build_hash, sizeof(out->build_hash)) == 0) {
            out->build_differs =
                out->local_hash[0] && strcmp(out->local_hash, out->build_hash) != 0;
        }
    }
    decide(out);
    return 0;
}

/* --- install / apply -------------------------------------------------- */

static int write_all(const char *path, const unsigned char *data, size_t len) {
    FILE *f = pt_fopen(path, "wb");
    if (!f) {
        return -1;
    }
    if (len > 0 && fwrite(data, 1, len, f) != len) {
        fclose(f);
        return -1;
    }
    fclose(f);
    return 0;
}

static int zip_extract_exe(const char *zip_path, const char *dest_exe) {
    char *buf = NULL;
    size_t len = 0;
    PtZip *z = NULL;
    int i, n, found = -1;
    unsigned char *exe = NULL;
    size_t exe_len = 0;
    int rc = -1;
    if (pt_file_read_all_fs(zip_path, &buf, &len) != 0) {
        return -1;
    }
    if (pt_zip_open_mem(buf, len, &z) != 0) {
        free(buf);
        return -1;
    }
    n = pt_zip_count(z);
    for (i = 0; i < n; ++i) {
        const char *name = pt_zip_name(z, i);
        const char *base = name;
        const char *slash = strrchr(name, '/');
        const char *bslash = strrchr(name, '\\');
        if (slash && slash + 1 > base) {
            base = slash + 1;
        }
        if (bslash && bslash + 1 > base) {
            base = bslash + 1;
        }
        if (ends_with_ci(base, "ptreader-win.exe")) {
            found = i;
            break;
        }
    }
    if (found >= 0 && pt_zip_read(z, found, &exe, &exe_len) == 0 && exe_len > 0) {
        rc = write_all(dest_exe, exe, exe_len);
    }
    free(exe);
    pt_zip_close(z);
    free(buf);
    return rc;
}

#ifdef _WIN32
static int process_alive(DWORD pid) {
    HANDLE h;
    DWORD code = 0;
    if (pid == 0) {
        return 0;
    }
    h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) {
        return 0;
    }
    if (!GetExitCodeProcess(h, &code)) {
        CloseHandle(h);
        return 0;
    }
    CloseHandle(h);
    return code == STILL_ACTIVE;
}

static void apply_note(const char *log_path, const char *msg) {
    FILE *f;
    if (!log_path || !log_path[0]) {
        return;
    }
    f = pt_fopen(log_path, "ab");
    if (!f) {
        return;
    }
    fprintf(f, "%s\n", msg ? msg : "");
    fclose(f);
}

static int copy_file_utf8(const char *src, const char *dst) {
    FILE *in, *out;
    char buf[8192];
    size_t n;
    in = pt_fopen(src, "rb");
    if (!in) {
        return -1;
    }
    out = pt_fopen(dst, "wb");
    if (!out) {
        fclose(in);
        return -1;
    }
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) {
            fclose(in);
            fclose(out);
            return -1;
        }
    }
    fclose(in);
    fclose(out);
    return 0;
}

static int apply_update(DWORD wait_pid, const char *new_exe, const char *target, const char *log_path) {
    char old_path[1024];
    char line[1200];
    int replaced = 0;
    int i;
    DWORD start;
    snprintf(line, sizeof(line), "apply start waitPid=%lu", (unsigned long)wait_pid);
    apply_note(log_path, line);
    if (!new_exe || !new_exe[0] || !target || !target[0]) {
        apply_note(log_path, "missing --new/--target");
        return 2;
    }
    start = GetTickCount();
    while (wait_pid && process_alive(wait_pid) && GetTickCount() - start < 45000) {
        Sleep(150);
    }
    if (wait_pid && process_alive(wait_pid)) {
        HANDLE h;
        apply_note(log_path, "old process still alive, terminating");
        h = OpenProcess(PROCESS_TERMINATE, FALSE, wait_pid);
        if (h) {
            TerminateProcess(h, 1);
            CloseHandle(h);
        }
    }
    Sleep(800);
    snprintf(old_path, sizeof(old_path), "%s.old", target);
    {
        wchar_t wold[1024], wtgt[1024], wnew[1024];
        utf8_to_wide(old_path, wold, 1024);
        utf8_to_wide(target, wtgt, 1024);
        utf8_to_wide(new_exe, wnew, 1024);
        DeleteFileW(wold);
        if (!MoveFileW(wtgt, wold)) {
            apply_note(log_path, "move to .old failed");
        }
        if (copy_file_utf8(new_exe, target) == 0) {
            replaced = 1;
            apply_note(log_path, "exe replaced");
        } else {
            apply_note(log_path, "copy new exe failed");
        }
        if (!replaced) {
            MoveFileW(wold, wtgt);
            apply_note(log_path, "restored previous exe");
        } else {
            DeleteFileW(wold);
        }
        if (GetFileAttributesW(wtgt) == INVALID_FILE_ATTRIBUTES) {
            apply_note(log_path, "FATAL: target missing after swap");
            return 1;
        }
        {
            wchar_t wdir[1024];
            wchar_t *slash;
            int started = 0;
            wcsncpy(wdir, wtgt, 1023);
            wdir[1023] = L'\0';
            slash = wcsrchr(wdir, L'\\');
            if (slash) {
                *slash = L'\0';
            }
            for (i = 0; i < 3 && !started; ++i) {
                STARTUPINFOW si;
                PROCESS_INFORMATION pi;
                memset(&si, 0, sizeof(si));
                memset(&pi, 0, sizeof(pi));
                si.cb = sizeof(si);
                if (CreateProcessW(wtgt, NULL, NULL, NULL, FALSE,
                                   CREATE_NEW_PROCESS_GROUP | CREATE_BREAKAWAY_FROM_JOB, NULL, wdir,
                                   &si, &pi)) {
                    CloseHandle(pi.hThread);
                    CloseHandle(pi.hProcess);
                    started = 1;
                    apply_note(log_path, "relaunched");
                } else {
                    apply_note(log_path, "relaunch failed");
                    Sleep(1000);
                }
            }
            if (!started) {
                apply_note(log_path, "FATAL: could not relaunch application");
            }
        }
    }
    Sleep(2000);
    return 0;
}

int pt_update_apply_if_requested(int *exit_code) {
    int argc = 0;
    LPWSTR *argv;
    int apply = 0;
    DWORD wait_pid = 0;
    char new_exe[1024] = "";
    char target[1024] = "";
    char log_path[1024] = "";
    int i;
    argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) {
        return 0;
    }
    for (i = 0; i < argc; ++i) {
        if (wcscmp(argv[i], L"--apply-update") == 0) {
            apply = 1;
        } else if (wcscmp(argv[i], L"--wait-pid") == 0 && i + 1 < argc) {
            wait_pid = (DWORD)_wtoi(argv[++i]);
        } else if (wcscmp(argv[i], L"--new") == 0 && i + 1 < argc) {
            wide_to_utf8(argv[++i], new_exe, (int)sizeof(new_exe));
        } else if (wcscmp(argv[i], L"--target") == 0 && i + 1 < argc) {
            wide_to_utf8(argv[++i], target, (int)sizeof(target));
        } else if (wcscmp(argv[i], L"--log") == 0 && i + 1 < argc) {
            wide_to_utf8(argv[++i], log_path, (int)sizeof(log_path));
        }
    }
    LocalFree(argv);
    if (!apply) {
        return 0;
    }
    if (exit_code) {
        *exit_code = apply_update(wait_pid, new_exe, target, log_path);
    } else {
        (void)apply_update(wait_pid, new_exe, target, log_path);
    }
    return 1;
}

static int spawn_swap(const char *stage, const char *new_exe, const char *target) {
    wchar_t wnew[1024], wtgt[1024], wlog[1024], wstage[1024], wcmd[4096];
    char log_path[1024];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    DWORD flags = CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | CREATE_BREAKAWAY_FROM_JOB;
    DWORD start;
    snprintf(log_path, sizeof(log_path), "%s\\apply.log", stage);
    if (utf8_to_wide(new_exe, wnew, 1024) != 0 || utf8_to_wide(target, wtgt, 1024) != 0 ||
        utf8_to_wide(log_path, wlog, 1024) != 0 || utf8_to_wide(stage, wstage, 1024) != 0) {
        return -1;
    }
    _snwprintf(wcmd, 4096,
               L"\"%s\" --apply-update --wait-pid %lu --new \"%s\" --target \"%s\" --log \"%s\"",
               wnew, (unsigned long)GetCurrentProcessId(), wnew, wtgt, wlog);
    wcmd[4095] = L'\0';
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    if (!CreateProcessW(wnew, wcmd, NULL, NULL, FALSE, flags, NULL, wstage, &si, &pi)) {
        flags = CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP;
        if (!CreateProcessW(wnew, wcmd, NULL, NULL, FALSE, flags, NULL, wstage, &si, &pi)) {
            return -1;
        }
    }
    start = GetTickCount();
    while (GetTickCount() - start < 5000) {
        if (pt_file_exists(log_path)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return 0;
        }
        if (!process_alive(pi.dwProcessId)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return -1;
        }
        Sleep(150);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
}
#endif

int pt_update_install(const PtUpdateInfo *info, char *err, size_t err_cap) {
#ifndef _WIN32
    (void)info;
    copy_str(err, err_cap, "самообновление есть только в Windows-сборке");
    return -1;
#else
    wchar_t wtemp[MAX_PATH];
    char stage[1024];
    char zip_path[1024];
    char new_dir[1024];
    char new_exe[1024];
    char target[1024];
    char sidecar_body[256];
    char want_hash[PT_UPDATE_HASH_MAX];
    char got_hash[PT_UPDATE_HASH_MAX];
    int st = 0;

    if (err && err_cap) {
        err[0] = '\0';
    }
    if (!info || !info->available) {
        copy_str(err, err_cap, "обновление не требуется");
        return -1;
    }
    if (!info->asset_found || !info->asset_url[0]) {
        copy_str(err, err_cap, "в релизе нет файла для Windows — скачайте вручную");
        return -1;
    }
    if (!info->sidecar_url[0]) {
        copy_str(err, err_cap, "в релизе нет подписи sha256");
        return -1;
    }
    sidecar_body[0] = '\0';
    if (http_get_body(info->sidecar_url, 20000, sidecar_body, sizeof(sidecar_body), &st) != 0 ||
        st != 200 || pt_update_parse_sha256(sidecar_body, want_hash, sizeof(want_hash)) != 0) {
        copy_str(err, err_cap, "не удалось прочитать подпись обновления");
        return -1;
    }

    GetTempPathW(MAX_PATH, wtemp);
    {
        char temp[MAX_PATH];
        wide_to_utf8(wtemp, temp, MAX_PATH);
        snprintf(stage, sizeof(stage), "%spt-update-%s-%lu", temp, info->latest,
                 (unsigned long)GetCurrentProcessId());
    }
    {
        wchar_t wstage[1024], wnew[1024];
        utf8_to_wide(stage, wstage, 1024);
        CreateDirectoryW(wstage, NULL);
        snprintf(new_dir, sizeof(new_dir), "%s\\new", stage);
        utf8_to_wide(new_dir, wnew, 1024);
        CreateDirectoryW(wnew, NULL);
    }
    snprintf(zip_path, sizeof(zip_path), "%s\\%s", stage, info->asset_name);
    snprintf(new_exe, sizeof(new_exe), "%s\\ptreader-win.exe", new_dir);

    if (http_download(info->asset_url, zip_path, PT_UPDATE_DL_TIMEOUT, &st) != 0) {
        copy_str(err, err_cap, "не удалось скачать архив обновления");
        return -1;
    }
    if (zip_extract_exe(zip_path, new_exe) != 0) {
        copy_str(err, err_cap, "в архиве нет ptreader-win.exe");
        return -1;
    }
    if (pt_update_sha256_file(new_exe, got_hash, sizeof(got_hash)) != 0 ||
        strcmp(got_hash, want_hash) != 0) {
        copy_str(err, err_cap, "хеш скачанной сборки не совпал с подписью");
        return -1;
    }
    local_exe_path(target, sizeof(target));
    if (!target[0]) {
        copy_str(err, err_cap, "не удалось определить путь к программе");
        return -1;
    }
    if (spawn_swap(stage, new_exe, target) != 0) {
        copy_str(err, err_cap, "подменщик не запустился");
        return -1;
    }
    return 0;
#endif
}
