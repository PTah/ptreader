#include "pt_docid.h"

#include "pt_fs.h"

#include <stdio.h>
#include <string.h>

/* snprintf */

static unsigned long long fnv1a_update(unsigned long long h, const unsigned char *p, size_t n) {
    size_t i;
    for (i = 0; i < n; ++i) {
        h ^= (unsigned long long)p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static const char *base_name(const char *path) {
    const char *s = path;
    const char *p;
    for (p = path; *p; ++p) {
        if (*p == '/' || *p == '\\') {
            s = p + 1;
        }
    }
    return s;
}

int pt_docid_from_file(const char *path, char *out, size_t outsz) {
    FILE *f;
    unsigned char buf[4096];
    unsigned long long h = 14695981039346656037ULL;
    long long size = 0;
    size_t n;
    const char *bn;

    if (!path || !out || outsz < 17) {
        return -1;
    }
    f = pt_fopen(path, "rb");
    if (!f) {
        return -1;
    }
    if (fseek(f, 0, SEEK_END) == 0) {
        size = (long long)ftell(f);
    }
    /* sample head */
    rewind(f);
    n = fread(buf, 1, sizeof(buf), f);
    h = fnv1a_update(h, buf, n);
    /* sample mid */
    if (size > (long long)sizeof(buf) * 2) {
        fseek(f, (long)(size / 2), SEEK_SET);
        n = fread(buf, 1, sizeof(buf), f);
        h = fnv1a_update(h, buf, n);
    }
    /* sample tail */
    if (size > (long long)sizeof(buf)) {
        fseek(f, (long)(size - (long long)sizeof(buf)), SEEK_SET);
        n = fread(buf, 1, sizeof(buf), f);
        h = fnv1a_update(h, buf, n);
    }
    fclose(f);

    bn = base_name(path);
    /* mix basename length for path-independent-ish identity when content sampled */
    h = fnv1a_update(h, (const unsigned char *)bn, strlen(bn));
    h ^= (unsigned long long)size;

    snprintf(out, outsz, "fnv1a-%016llx", (unsigned long long)h);
    return 0;
}
