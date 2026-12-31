#include "pt_codec.h"

#include <stdlib.h>
#include <string.h>

/* windows-1251 → Unicode for bytes 0x80..0xFF. */
static const unsigned short CP1251[128] = {
    0x0402, 0x0403, 0x201A, 0x0453, 0x201E, 0x2026, 0x2020, 0x2021, 0x20AC, 0x2030, 0x0409,
    0x2039, 0x040A, 0x040C, 0x040B, 0x040F, 0x0452, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
    0x2013, 0x2014, 0x0098, 0x2122, 0x0459, 0x203A, 0x045A, 0x045C, 0x045B, 0x045F, 0x00A0,
    0x040E, 0x045E, 0x0408, 0x00A4, 0x0490, 0x00A6, 0x00A7, 0x0401, 0x00A9, 0x0404, 0x00AB,
    0x00AC, 0x00AD, 0x00AE, 0x0407, 0x00B0, 0x00B1, 0x0406, 0x0456, 0x0491, 0x00B5, 0x00B6,
    0x00B7, 0x0451, 0x2116, 0x0454, 0x00BB, 0x0458, 0x0405, 0x0455, 0x0457, 0x0410, 0x0411,
    0x0412, 0x0413, 0x0414, 0x0415, 0x0416, 0x0417, 0x0418, 0x0419, 0x041A, 0x041B, 0x041C,
    0x041D, 0x041E, 0x041F, 0x0420, 0x0421, 0x0422, 0x0423, 0x0424, 0x0425, 0x0426, 0x0427,
    0x0428, 0x0429, 0x042A, 0x042B, 0x042C, 0x042D, 0x042E, 0x042F, 0x0430, 0x0431, 0x0432,
    0x0433, 0x0434, 0x0435, 0x0436, 0x0437, 0x0438, 0x0439, 0x043A, 0x043B, 0x043C, 0x043D,
    0x043E, 0x043F, 0x0440, 0x0441, 0x0442, 0x0443, 0x0444, 0x0445, 0x0446, 0x0447, 0x0448,
    0x0449, 0x044A, 0x044B, 0x044C, 0x044D, 0x044E, 0x044F};

static int utf8_put(char **buf, size_t *len, size_t *cap, unsigned int cp) {
    unsigned char tmp[4];
    int n;
    if (cp < 0x80) {
        tmp[0] = (unsigned char)cp;
        n = 1;
    } else if (cp < 0x800) {
        tmp[0] = (unsigned char)(0xC0 | (cp >> 6));
        tmp[1] = (unsigned char)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp < 0x10000) {
        tmp[0] = (unsigned char)(0xE0 | (cp >> 12));
        tmp[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[2] = (unsigned char)(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        tmp[0] = (unsigned char)(0xF0 | (cp >> 18));
        tmp[1] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
        tmp[2] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[3] = (unsigned char)(0x80 | (cp & 0x3F));
        n = 4;
    }
    if (*len + (size_t)n + 1 > *cap) {
        size_t nc = *cap ? *cap * 2 : 4096;
        char *nb;
        while (nc < *len + (size_t)n + 1) {
            nc *= 2;
        }
        nb = (char *)realloc(*buf, nc);
        if (!nb) {
            return -1;
        }
        *buf = nb;
        *cap = nc;
    }
    memcpy(*buf + *len, tmp, (size_t)n);
    *len += (size_t)n;
    (*buf)[*len] = '\0';
    return 0;
}

static int is_valid_utf8(const unsigned char *s, size_t n) {
    size_t i = 0;
    while (i < n) {
        unsigned char c = s[i];
        int need, k;
        if (c < 0x80) {
            i++;
            continue;
        }
        if ((c & 0xE0) == 0xC0) {
            need = 1;
            if (c < 0xC2) {
                return 0;
            }
        } else if ((c & 0xF0) == 0xE0) {
            need = 2;
        } else if ((c & 0xF8) == 0xF0) {
            need = 3;
            if (c > 0xF4) {
                return 0;
            }
        } else {
            return 0;
        }
        if (i + (size_t)need >= n) {
            return 0;
        }
        for (k = 1; k <= need; ++k) {
            if ((s[i + (size_t)k] & 0xC0) != 0x80) {
                return 0;
            }
        }
        i += (size_t)need + 1;
    }
    return 1;
}

static int ascii_ieq(const char *a, const char *b) {
    while (*a && *b) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') {
            ca = (char)(ca - 'A' + 'a');
        }
        if (cb >= 'A' && cb <= 'Z') {
            cb = (char)(cb - 'A' + 'a');
        }
        if (ca != cb) {
            return 0;
        }
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static int declared_charset(const unsigned char *data, size_t len, char *out, size_t cap) {
    size_t n = len < 280 ? len : 280;
    size_t i;
    out[0] = '\0';
    for (i = 0; i + 8 < n; ++i) {
        const char *p;
        char quote;
        size_t o = 0;
        if (!((data[i] == 'e' || data[i] == 'E') && (data[i + 1] == 'n' || data[i + 1] == 'N'))) {
            continue;
        }
        p = (const char *)data + i;
        if (!(p[0] == 'e' || p[0] == 'E') || !((p[1] == 'n' || p[1] == 'N') &&
                                              (p[2] == 'c' || p[2] == 'C') &&
                                              (p[3] == 'o' || p[3] == 'O') &&
                                              (p[4] == 'd' || p[4] == 'D') &&
                                              (p[5] == 'i' || p[5] == 'I') &&
                                              (p[6] == 'n' || p[6] == 'N') &&
                                              (p[7] == 'g' || p[7] == 'G'))) {
            /* also accept charset= */
            if (!((p[0] == 'c' || p[0] == 'C') && (p[1] == 'h' || p[1] == 'H') &&
                  (p[2] == 'a' || p[2] == 'A') && (p[3] == 'r' || p[3] == 'R') &&
                  (p[4] == 's' || p[4] == 'S') && (p[5] == 'e' || p[5] == 'E') &&
                  (p[6] == 't' || p[6] == 'T'))) {
                continue;
            }
            p += 7;
        } else {
            p += 8;
        }
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (*p != '=') {
            continue;
        }
        p++;
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        quote = 0;
        if (*p == '"' || *p == '\'') {
            quote = *p;
            p++;
        }
        while (*p && o + 1 < cap) {
            if (quote) {
                if (*p == quote) {
                    break;
                }
            } else if (*p == ' ' || *p == '\t' || *p == '?' || *p == '>' || *p == ';' ||
                       *p == '"' || *p == '\'') {
                break;
            }
            out[o++] = *p++;
        }
        out[o] = '\0';
        return o > 0 ? 0 : -1;
    }
    return -1;
}

static int decode_cp1251(const unsigned char *in, size_t len, char **out, size_t *out_len) {
    char *buf = NULL;
    size_t n = 0, cap = 0, i;
    for (i = 0; i < len; ++i) {
        unsigned int cp = in[i] < 0x80 ? in[i] : CP1251[in[i] - 0x80];
        if (utf8_put(&buf, &n, &cap, cp) != 0) {
            free(buf);
            return -1;
        }
    }
    if (!buf) {
        buf = (char *)malloc(1);
        if (!buf) {
            return -1;
        }
        buf[0] = '\0';
    }
    *out = buf;
    if (out_len) {
        *out_len = n;
    }
    return 0;
}

static int decode_utf16(const unsigned char *in, size_t len, int be, char **out, size_t *out_len) {
    char *buf = NULL;
    size_t n = 0, cap = 0, i;
    for (i = 0; i + 1 < len; i += 2) {
        unsigned int cp = be ? ((unsigned int)in[i] << 8) | in[i + 1]
                             : ((unsigned int)in[i + 1] << 8) | in[i];
        if (utf8_put(&buf, &n, &cap, cp) != 0) {
            free(buf);
            return -1;
        }
    }
    if (!buf) {
        buf = (char *)malloc(1);
        if (!buf) {
            return -1;
        }
        buf[0] = '\0';
    }
    *out = buf;
    if (out_len) {
        *out_len = n;
    }
    return 0;
}

static int copy_bytes(const char *in, size_t len, char **out, size_t *out_len) {
    char *buf = (char *)malloc(len + 1);
    if (!buf) {
        return -1;
    }
    memcpy(buf, in, len);
    buf[len] = '\0';
    *out = buf;
    if (out_len) {
        *out_len = len;
    }
    return 0;
}

int pt_decode_markup(const char *in, size_t len, char **out, size_t *out_len) {
    const unsigned char *data = (const unsigned char *)in;
    char charset[64];
    if (!in || !out) {
        return -1;
    }
    *out = NULL;
    if (out_len) {
        *out_len = 0;
    }
    if (len >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) {
        return copy_bytes(in + 3, len - 3, out, out_len);
    }
    if (len >= 2 && data[0] == 0xFF && data[1] == 0xFE) {
        return decode_utf16(data + 2, len - 2, 0, out, out_len);
    }
    if (len >= 2 && data[0] == 0xFE && data[1] == 0xFF) {
        return decode_utf16(data + 2, len - 2, 1, out, out_len);
    }
    if (declared_charset(data, len, charset, sizeof(charset)) == 0) {
        if (ascii_ieq(charset, "utf-8") || ascii_ieq(charset, "utf8")) {
            if (is_valid_utf8(data, len)) {
                return copy_bytes(in, len, out, out_len);
            }
            return decode_cp1251(data, len, out, out_len);
        }
        if (ascii_ieq(charset, "windows-1251") || ascii_ieq(charset, "cp1251") ||
            ascii_ieq(charset, "cp-1251")) {
            return decode_cp1251(data, len, out, out_len);
        }
        if (ascii_ieq(charset, "utf-16") || ascii_ieq(charset, "utf-16le")) {
            return decode_utf16(data, len, 0, out, out_len);
        }
        if (ascii_ieq(charset, "utf-16be")) {
            return decode_utf16(data, len, 1, out, out_len);
        }
    }
    if (is_valid_utf8(data, len)) {
        return copy_bytes(in, len, out, out_len);
    }
    return decode_cp1251(data, len, out, out_len);
}
