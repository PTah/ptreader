#ifndef PT_PAGER_H
#define PT_PAGER_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PT_PAGER_PAGES_MAX 8192

typedef struct PtPager {
    const char *text; /* not owned */
    size_t text_len;
    int chars_per_page; /* approximate UTF-8 bytes budget per page */
    size_t page_off[PT_PAGER_PAGES_MAX]; /* byte offset of page start */
    int page_count;
    int page; /* current 0-based */
} PtPager;

void pt_pager_init(PtPager *p, const char *text, size_t text_len, int chars_per_page);
int pt_pager_goto(PtPager *p, int page);
int pt_pager_delta(PtPager *p, int delta);
/* Re-paginate with a new budget, keeping the reading position (by percentage).
 * Returns the new page index. */
int pt_pager_reflow(PtPager *p, int chars_per_page);
/* Approximate bytes-per-page for a text size and viewport, so font changes
 * actually move page boundaries. */
int pt_pager_budget_for(int font_size, int view_w, int view_h);
/* Pointer/length of current page slice (not NUL-terminated beyond len). */
int pt_pager_current(const PtPager *p, const char **out_ptr, size_t *out_len);
double pt_pager_percentage(const PtPager *p);

#ifdef __cplusplus
}
#endif

#endif
