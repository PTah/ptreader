#include "pt_pager.h"

#include <string.h>

static size_t utf8_next(const char *s, size_t len, size_t i) {
    unsigned char c;
    if (i >= len) {
        return len;
    }
    c = (unsigned char)s[i];
    if ((c & 0x80) == 0) {
        return i + 1;
    }
    if ((c & 0xE0) == 0xC0 && i + 1 < len) {
        return i + 2;
    }
    if ((c & 0xF0) == 0xE0 && i + 2 < len) {
        return i + 3;
    }
    if ((c & 0xF8) == 0xF0 && i + 3 < len) {
        return i + 4;
    }
    return i + 1;
}

void pt_pager_init(PtPager *p, const char *text, size_t text_len, int chars_per_page) {
    size_t i = 0;
    if (!p) {
        return;
    }
    memset(p, 0, sizeof(*p));
    p->text = text ? text : "";
    p->text_len = text ? text_len : 0;
    p->chars_per_page = chars_per_page > 64 ? chars_per_page : 800;
    p->page_off[0] = 0;
    p->page_count = 1;
    while (i < p->text_len && p->page_count < PT_PAGER_PAGES_MAX) {
        size_t budget = (size_t)p->chars_per_page;
        size_t start = i;
        while (i < p->text_len && (i - start) < budget) {
            i = utf8_next(p->text, p->text_len, i);
        }
        /* prefer break at newline/space */
        if (i < p->text_len) {
            size_t j = i;
            while (j > start + budget / 2) {
                if (p->text[j] == '\n' || p->text[j] == ' ') {
                    i = j + 1;
                    break;
                }
                j--;
            }
        }
        if (i >= p->text_len) {
            break;
        }
        p->page_off[p->page_count++] = i;
    }
    p->page = 0;
}

int pt_pager_goto(PtPager *p, int page) {
    if (!p || p->page_count <= 0) {
        return -1;
    }
    if (page < 0) {
        page = 0;
    }
    if (page >= p->page_count) {
        page = p->page_count - 1;
    }
    p->page = page;
    return p->page;
}

int pt_pager_delta(PtPager *p, int delta) {
    if (!p) {
        return -1;
    }
    return pt_pager_goto(p, p->page + delta);
}

int pt_pager_current(const PtPager *p, const char **out_ptr, size_t *out_len) {
    size_t start, end;
    if (!p || !out_ptr || !out_len || p->page_count <= 0) {
        return -1;
    }
    start = p->page_off[p->page];
    end = (p->page + 1 < p->page_count) ? p->page_off[p->page + 1] : p->text_len;
    *out_ptr = p->text + start;
    *out_len = end - start;
    return 0;
}

double pt_pager_percentage(const PtPager *p) {
    if (!p || p->page_count <= 1) {
        return 0.0;
    }
    return (double)p->page / (double)(p->page_count - 1);
}

int pt_pager_reflow(PtPager *p, int chars_per_page) {
    double at;
    int before;
    if (!p || p->page_count <= 0) {
        return -1;
    }
    before = p->page;
    at = pt_pager_percentage(p);
    pt_pager_init(p, p->text, p->text_len, chars_per_page);
    if (p->page_count > 1) {
        int target = (int)(at * (double)(p->page_count - 1) + 0.5);
        pt_pager_goto(p, target);
    } else {
        p->page = 0;
    }
    (void)before;
    return p->page;
}

int pt_pager_budget_for(int font_size, int view_w, int view_h) {
    int fs = font_size > 0 ? font_size : 18;
    int w = view_w > 0 ? view_w : 1404;
    int h = view_h > 0 ? view_h : 1872;
    int line_h = fs + 8;
    int cols = (w - 80) / (fs / 2 > 1 ? fs / 2 : 1); /* Cyrillic in UTF-8 ≈ fs/2 px per char */
    int rows = (h - 100) / line_h;
    int budget;
    if (cols < 10) {
        cols = 10;
    }
    if (rows < 3) {
        rows = 3;
    }
    budget = cols * rows;
    if (budget < 400) {
        budget = 400;
    }
    if (budget > 12000) {
        budget = 12000;
    }
    return budget;
}
