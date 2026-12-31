#include "pt_zip.h"

#include <stdlib.h>
#include <string.h>

#define PT_ZIP_MAX_ENTRIES 4096
#define PT_ZIP_MAX_NAME 512

typedef struct {
    char name[PT_ZIP_MAX_NAME];
    unsigned method;
    unsigned flags;
    unsigned crc;
    unsigned comp_size;
    unsigned uncomp_size;
    unsigned local_off;
} PtZipEntry;

struct PtZip {
    const unsigned char *data;
    size_t len;
    PtZipEntry *entries;
    int count;
};

static unsigned rd16(const unsigned char *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static unsigned rd32(const unsigned char *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

static int name_eq_ci(const char *a, const char *b) {
    while (*a && *b) {
        char ca = *a, cb = *b;
        if (ca == '\\') {
            ca = '/';
        }
        if (cb == '\\') {
            cb = '/';
        }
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

static int ends_with_ci(const char *name, const char *suf) {
    size_t n = strlen(name), s = strlen(suf), i;
    if (n < s) {
        return 0;
    }
    for (i = 0; i < s; ++i) {
        char a = name[n - s + i], b = suf[i];
        if (a >= 'A' && a <= 'Z') {
            a = (char)(a - 'A' + 'a');
        }
        if (b >= 'A' && b <= 'Z') {
            b = (char)(b - 'A' + 'a');
        }
        if (a != b) {
            return 0;
        }
    }
    return 1;
}

/* --- inflate (RFC 1951) ------------------------------------------------ */

typedef struct {
    const unsigned char *in;
    size_t in_len;
    size_t in_pos;
    unsigned bitbuf;
    int bitcnt;
    unsigned char *out;
    size_t out_len;
    size_t out_pos;
} Inf;

static int inf_bits(Inf *s, int n, unsigned *out) {
    unsigned v;
    while (s->bitcnt < n) {
        if (s->in_pos >= s->in_len) {
            return -1;
        }
        s->bitbuf |= (unsigned)s->in[s->in_pos++] << s->bitcnt;
        s->bitcnt += 8;
    }
    v = s->bitbuf & ((1u << n) - 1u);
    s->bitbuf >>= n;
    s->bitcnt -= n;
    *out = v;
    return 0;
}

static int inf_put(Inf *s, unsigned char b) {
    if (s->out_pos >= s->out_len) {
        return -1;
    }
    s->out[s->out_pos++] = b;
    return 0;
}

typedef struct {
    unsigned count[16];
    unsigned symbol[288];
} Huff;

static int huff_build(Huff *h, const unsigned char *lens, int n) {
    unsigned offs[16];
    int i, left;
    memset(h, 0, sizeof(*h));
    for (i = 0; i < n; ++i) {
        if (lens[i] > 15) {
            return -1;
        }
        h->count[lens[i]]++;
    }
    if (h->count[0] == (unsigned)n) {
        return 0;
    }
    left = 1;
    for (i = 1; i <= 15; ++i) {
        left <<= 1;
        left -= (int)h->count[i];
        if (left < 0) {
            return -1;
        }
    }
    offs[1] = 0;
    for (i = 1; i < 15; ++i) {
        offs[i + 1] = offs[i] + h->count[i];
    }
    for (i = 0; i < n; ++i) {
        if (lens[i]) {
            h->symbol[offs[lens[i]]++] = (unsigned)i;
        }
    }
    return 0;
}

static int huff_decode(Inf *s, const Huff *h, unsigned *sym) {
    int len;
    unsigned code = 0, first = 0, index = 0;
    for (len = 1; len <= 15; ++len) {
        unsigned bit;
        if (inf_bits(s, 1, &bit) != 0) {
            return -1;
        }
        code |= bit;
        if (code < first + h->count[len]) {
            *sym = h->symbol[index + (code - first)];
            return 0;
        }
        index += h->count[len];
        first = (first + h->count[len]) << 1;
        code <<= 1;
    }
    return -1;
}

static int inf_codes(Inf *s, const Huff *lit, const Huff *dist) {
    static const unsigned len_base[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11, 13,
                                          15, 17, 19, 23, 27, 31, 35, 43, 51, 59,
                                          67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const unsigned len_extra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                           2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const unsigned dist_base[30] = {
        1,    2,    3,    4,    5,    7,    9,    13,    17,    25,    33,    49,    65,    97,    129,
        193,  257,  385,  513,  769,  1025, 1537, 2049,  3073,  4097,  6145,  8193,  12289, 16385, 24577};
    static const unsigned dist_extra[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                            6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    for (;;) {
        unsigned sym;
        if (huff_decode(s, lit, &sym) != 0) {
            return -1;
        }
        if (sym < 256) {
            if (inf_put(s, (unsigned char)sym) != 0) {
                return -1;
            }
        } else if (sym == 256) {
            return 0;
        } else {
            unsigned len, dsym, distance, extra, i;
            if (sym > 285) {
                return -1;
            }
            sym -= 257;
            extra = len_extra[sym];
            len = len_base[sym];
            if (extra) {
                unsigned bits;
                if (inf_bits(s, (int)extra, &bits) != 0) {
                    return -1;
                }
                len += bits;
            }
            if (huff_decode(s, dist, &dsym) != 0 || dsym > 29) {
                return -1;
            }
            extra = dist_extra[dsym];
            distance = dist_base[dsym];
            if (extra) {
                unsigned bits;
                if (inf_bits(s, (int)extra, &bits) != 0) {
                    return -1;
                }
                distance += bits;
            }
            if (distance == 0 || distance > s->out_pos) {
                return -1;
            }
            for (i = 0; i < len; ++i) {
                if (inf_put(s, s->out[s->out_pos - distance]) != 0) {
                    return -1;
                }
            }
        }
    }
}

static int inf_fixed(Inf *s) {
    unsigned char ll[288], dl[30];
    Huff lit, dst;
    int i;
    for (i = 0; i < 144; ++i) {
        ll[i] = 8;
    }
    for (; i < 256; ++i) {
        ll[i] = 9;
    }
    for (; i < 280; ++i) {
        ll[i] = 7;
    }
    for (; i < 288; ++i) {
        ll[i] = 8;
    }
    for (i = 0; i < 30; ++i) {
        dl[i] = 5;
    }
    if (huff_build(&lit, ll, 288) != 0 || huff_build(&dst, dl, 30) != 0) {
        return -1;
    }
    return inf_codes(s, &lit, &dst);
}

static int inf_dynamic(Inf *s) {
    static const unsigned order[19] = {16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                       11, 4,  12, 3, 13, 2, 14, 1, 15};
    unsigned hlit, hdist, hclen, i;
    unsigned char clen[19], lens[288 + 30];
    Huff ch, lit, dst;
    unsigned nlit, ndist, total, filled;
    if (inf_bits(s, 5, &hlit) != 0 || inf_bits(s, 5, &hdist) != 0 || inf_bits(s, 4, &hclen) != 0) {
        return -1;
    }
    nlit = hlit + 257;
    ndist = hdist + 1;
    if (nlit > 286 || ndist > 30) {
        return -1;
    }
    memset(clen, 0, sizeof(clen));
    for (i = 0; i < hclen + 4; ++i) {
        unsigned v;
        if (inf_bits(s, 3, &v) != 0) {
            return -1;
        }
        clen[order[i]] = (unsigned char)v;
    }
    if (huff_build(&ch, clen, 19) != 0) {
        return -1;
    }
    total = nlit + ndist;
    filled = 0;
    while (filled < total) {
        unsigned sym;
        if (huff_decode(s, &ch, &sym) != 0) {
            return -1;
        }
        if (sym < 16) {
            lens[filled++] = (unsigned char)sym;
        } else if (sym == 16) {
            unsigned rep, prev;
            if (filled == 0 || inf_bits(s, 2, &rep) != 0) {
                return -1;
            }
            prev = lens[filled - 1];
            rep += 3;
            while (rep--) {
                if (filled >= total) {
                    return -1;
                }
                lens[filled++] = (unsigned char)prev;
            }
        } else if (sym == 17) {
            unsigned rep;
            if (inf_bits(s, 3, &rep) != 0) {
                return -1;
            }
            rep += 3;
            while (rep--) {
                if (filled >= total) {
                    return -1;
                }
                lens[filled++] = 0;
            }
        } else if (sym == 18) {
            unsigned rep;
            if (inf_bits(s, 7, &rep) != 0) {
                return -1;
            }
            rep += 11;
            while (rep--) {
                if (filled >= total) {
                    return -1;
                }
                lens[filled++] = 0;
            }
        } else {
            return -1;
        }
    }
    if (huff_build(&lit, lens, (int)nlit) != 0 || huff_build(&dst, lens + nlit, (int)ndist) != 0) {
        return -1;
    }
    return inf_codes(s, &lit, &dst);
}

static int pt_inflate(const unsigned char *in, size_t in_len, unsigned char *out, size_t out_len) {
    Inf s;
    memset(&s, 0, sizeof(s));
    s.in = in;
    s.in_len = in_len;
    s.out = out;
    s.out_len = out_len;
    for (;;) {
        unsigned last, type;
        if (inf_bits(&s, 1, &last) != 0 || inf_bits(&s, 2, &type) != 0) {
            return -1;
        }
        if (type == 0) {
            unsigned len, nlen, i;
            s.bitbuf = 0;
            s.bitcnt = 0;
            if (s.in_pos + 4 > s.in_len) {
                return -1;
            }
            len = rd16(s.in + s.in_pos);
            nlen = rd16(s.in + s.in_pos + 2);
            s.in_pos += 4;
            if ((len ^ 0xFFFFu) != nlen || s.in_pos + len > s.in_len) {
                return -1;
            }
            for (i = 0; i < len; ++i) {
                if (inf_put(&s, s.in[s.in_pos++]) != 0) {
                    return -1;
                }
            }
        } else if (type == 1) {
            if (inf_fixed(&s) != 0) {
                return -1;
            }
        } else if (type == 2) {
            if (inf_dynamic(&s) != 0) {
                return -1;
            }
        } else {
            return -1;
        }
        if (last) {
            break;
        }
    }
    return s.out_pos == out_len ? 0 : -1;
}

/* --- zip --------------------------------------------------------------- */

int pt_zip_is(const void *data, size_t len) {
    const unsigned char *p = (const unsigned char *)data;
    return data && len >= 4 && p[0] == 'P' && p[1] == 'K' && (p[2] == 3 || p[2] == 5 || p[2] == 7);
}

static int find_eocd(const unsigned char *data, size_t len, size_t *off) {
    size_t i, maxback;
    if (len < 22) {
        return -1;
    }
    maxback = len < 22 + 65535 ? len : 22 + 65535;
    for (i = 22; i <= maxback; ++i) {
        const unsigned char *p = data + (len - i);
        if (rd32(p) == 0x06054b50u) {
            *off = len - i;
            return 0;
        }
    }
    return -1;
}

int pt_zip_open_mem(const void *data, size_t len, PtZip **out) {
    const unsigned char *p = (const unsigned char *)data;
    size_t eocd, cd, cd_size, i;
    unsigned entries;
    PtZip *z;
    if (!data || !out || !pt_zip_is(data, len)) {
        return -1;
    }
    *out = NULL;
    if (find_eocd(p, len, &eocd) != 0) {
        return -1;
    }
    entries = rd16(p + eocd + 10);
    cd_size = rd32(p + eocd + 12);
    cd = rd32(p + eocd + 16);
    if (entries > PT_ZIP_MAX_ENTRIES || cd + cd_size > len) {
        return -1;
    }
    z = (PtZip *)calloc(1, sizeof(*z));
    if (!z) {
        return -1;
    }
    z->data = p;
    z->len = len;
    z->entries = (PtZipEntry *)calloc(entries ? entries : 1, sizeof(PtZipEntry));
    if (!z->entries) {
        free(z);
        return -1;
    }
    i = cd;
    z->count = 0;
    while (z->count < (int)entries && i + 46 <= len) {
        unsigned nlen, xlen, clen;
        PtZipEntry *e;
        if (rd32(p + i) != 0x02014b50u) {
            break;
        }
        e = &z->entries[z->count];
        e->flags = rd16(p + i + 8);
        e->method = rd16(p + i + 10);
        e->crc = rd32(p + i + 16);
        e->comp_size = rd32(p + i + 20);
        e->uncomp_size = rd32(p + i + 24);
        nlen = rd16(p + i + 28);
        xlen = rd16(p + i + 30);
        clen = rd16(p + i + 32);
        e->local_off = rd32(p + i + 42);
        if (i + 46 + nlen > len) {
            break;
        }
        if (nlen >= PT_ZIP_MAX_NAME) {
            nlen = PT_ZIP_MAX_NAME - 1;
        }
        memcpy(e->name, p + i + 46, nlen);
        e->name[nlen] = '\0';
        z->count++;
        i += 46 + rd16(p + i + 28) + xlen + clen;
    }
    *out = z;
    return z->count > 0 ? 0 : -1;
}

int pt_zip_count(const PtZip *z) {
    return z ? z->count : 0;
}

const char *pt_zip_name(const PtZip *z, int index) {
    if (!z || index < 0 || index >= z->count) {
        return "";
    }
    return z->entries[index].name;
}

int pt_zip_find(const PtZip *z, const char *name) {
    int i;
    char want[PT_ZIP_MAX_NAME];
    size_t n, k;
    if (!z || !name) {
        return -1;
    }
    n = strlen(name);
    if (n >= sizeof(want)) {
        n = sizeof(want) - 1;
    }
    memcpy(want, name, n);
    want[n] = '\0';
    for (k = 0; want[k]; ++k) {
        if (want[k] == '\\') {
            want[k] = '/';
        }
    }
    while (want[0] == '.' && want[1] == '/') {
        memmove(want, want + 2, strlen(want + 2) + 1);
    }
    for (i = 0; i < z->count; ++i) {
        char have[PT_ZIP_MAX_NAME];
        size_t m = strlen(z->entries[i].name);
        if (m >= sizeof(have)) {
            m = sizeof(have) - 1;
        }
        memcpy(have, z->entries[i].name, m);
        have[m] = '\0';
        for (k = 0; have[k]; ++k) {
            if (have[k] == '\\') {
                have[k] = '/';
            }
        }
        if (name_eq_ci(have, want)) {
            return i;
        }
    }
    return -1;
}

int pt_zip_read(const PtZip *z, int index, unsigned char **out, size_t *out_len) {
    const PtZipEntry *e;
    const unsigned char *p;
    unsigned nlen, xlen;
    size_t data_off;
    unsigned char *buf;
    if (!z || !out || index < 0 || index >= z->count) {
        return -1;
    }
    *out = NULL;
    if (out_len) {
        *out_len = 0;
    }
    e = &z->entries[index];
    if (e->flags & 1u) {
        return -1; /* encrypted */
    }
    if (e->local_off + 30 > z->len || rd32(z->data + e->local_off) != 0x04034b50u) {
        return -1;
    }
    p = z->data + e->local_off;
    nlen = rd16(p + 26);
    xlen = rd16(p + 28);
    data_off = (size_t)e->local_off + 30 + nlen + xlen;
    if (data_off + e->comp_size > z->len) {
        return -1;
    }
    if (e->uncomp_size > 64u * 1024u * 1024u) {
        return -1;
    }
    buf = (unsigned char *)malloc((size_t)e->uncomp_size + 1);
    if (!buf) {
        return -1;
    }
    if (e->method == 0) {
        if (e->comp_size != e->uncomp_size) {
            free(buf);
            return -1;
        }
        memcpy(buf, z->data + data_off, e->uncomp_size);
    } else if (e->method == 8) {
        if (pt_inflate(z->data + data_off, e->comp_size, buf, e->uncomp_size) != 0) {
            free(buf);
            return -1;
        }
    } else {
        free(buf);
        return -1;
    }
    buf[e->uncomp_size] = 0;
    *out = buf;
    if (out_len) {
        *out_len = e->uncomp_size;
    }
    return 0;
}

void pt_zip_close(PtZip *z) {
    if (!z) {
        return;
    }
    free(z->entries);
    free(z);
}

int pt_zip_extract_fb2(const void *data, size_t len, unsigned char **out, size_t *out_len) {
    PtZip *z = NULL;
    int i;
    if (pt_zip_open_mem(data, len, &z) != 0) {
        return -1;
    }
    for (i = 0; i < z->count; ++i) {
        const char *name = z->entries[i].name;
        size_t n = strlen(name);
        if (n == 0 || name[n - 1] == '/' || name[n - 1] == '\\') {
            continue;
        }
        if (strstr(name, "..")) {
            continue;
        }
        if (ends_with_ci(name, ".fb2")) {
            int rc = pt_zip_read(z, i, out, out_len);
            pt_zip_close(z);
            return rc;
        }
    }
    pt_zip_close(z);
    return -1;
}
