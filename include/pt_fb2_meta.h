#ifndef PT_FB2_META_H
#define PT_FB2_META_H

#include "pt_author.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PT_FB2_TITLE_MAX 256
#define PT_FB2_AUTHORS_MAX 8

typedef struct PtFb2Meta {
    char title[PT_FB2_TITLE_MAX];
    char series[PT_FB2_TITLE_MAX]; /* <sequence name="..."> */
    int series_number;
    PtAuthor authors[PT_FB2_AUTHORS_MAX];
    int author_count;
} PtFb2Meta;

/* Parse title-info authors/title from FB2 XML buffer (UTF-8). Best-effort, no full XML DOM.
 * Returns 0 if at least one author or title found. */
int pt_fb2_meta_parse(const char *xml, size_t len, PtFb2Meta *out);

#ifdef __cplusplus
}
#endif

#endif
