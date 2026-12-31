/*
 * ptreader Windows — библиотека, чтение и настройки (Win32 + GDI).
 *
 * Экраны:
 *   0 — главный: последняя открытая книга крупно, ниже — последние добавленные
 *   1 — чтение: текст вёрстан по ширине окна, страницы считаются по высоте
 *   2 — настройки: шрифт, поля, папка книг, синхронизация
 *
 * Build: see scripts/build-windows.ps1
 */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <oleauto.h>
#include <olectl.h>
#include <windowsx.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "pt_author.h"

#ifndef IDI_APPICON
#define IDI_APPICON 101
#endif
#include "pt_book.h"
#include "pt_cover.h"
#include "pt_fb2_text.h"
#include "pt_fs.h"
#include "pt_layout.h"
#include "pt_library.h"
#include "pt_progress.h"
#include "pt_settings.h"
#include "pt_sync_client.h"
#include "pt_update.h"
#include "pt_version.h"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "winhttp.lib")

#define PT_FS_MIN 10
#define PT_FS_MAX 72
#define PT_FS_STEP 2

#define PT_VIEW_HOME 0
#define PT_VIEW_READ 1
#define PT_VIEW_SETTINGS 2
#define PT_VIEW_LIBRARY 3

#define PT_MAX_LINES 40000
#define PT_MAX_PAGES 4000
/* Обложки при прокрутке библиотеки: раньше кэш на 8 слотов + без учёта промахов
 * → каждый WM_PAINT заново открывал FB2 и декодировал base64. */
#define PT_COVER_CACHE 256

/* OLE measures pictures in 0.01 mm units. */
#define HIMETRIC_INCH 2540

/* --- theme ------------------------------------------------------------- */
#define C_BG RGB(30, 32, 36)
#define C_PANEL RGB(40, 43, 48)
#define C_PANEL_HI RGB(52, 56, 62)
#define C_TEXT RGB(228, 230, 234)
#define C_TEXT_DIM RGB(150, 155, 163)
#define C_ACCENT RGB(0, 206, 209)
#define C_ACCENT_DIM RGB(0, 140, 145)
#define C_LINE RGB(60, 64, 70)

/* --- state ------------------------------------------------------------- */
typedef struct {
    PtLibrary lib;
    PtSettings settings;
    int indices[PT_LIB_BOOKS_MAX];
    int index_count;

    int view;

    /* reading */
    char *text;
    size_t text_len;
    size_t *line_offsets;
    int line_count;
    size_t *page_offsets;
    int page_count;
    int page;
    int cur_book; /* index into lib.books */
    int layout_width;
    int layout_height;
    int layout_font;
    int line_h;
    int lines_per_page;

    /* home */
    int last_book; /* -1 when none */
    int recent[12];
    int recent_count;
    int scroll_home;
    double last_progress; /* кэш % для карточки; не тянуть sync в WM_PAINT */
    char last_progress_doc[PT_PROGRESS_ID_MAX];
    int book_finished;
    PtRemoteBook remote[PT_SYNC_BOOKS_MAX];
    int remote_count;

    HFONT font_ui;
    HFONT font_small;
    HFONT font_title;
    HFONT font_read;
    HBRUSH brush_bg;
    HWND hwnd;
    char conf_path[MAX_PATH];
    char base_dir[MAX_PATH];
    char ui_report[MAX_PATH];
    char toast[256];
    DWORD toast_until;
} AppState;

static AppState g;

/* --- cover cache ------------------------------------------------------- */
typedef struct {
    char doc_id[PT_PROGRESS_ID_MAX];
    HBITMAP bmp; /* NULL + tried=1 → в файле нет обложки, не читать снова */
    int w, h;
    int box_w, box_h; /* размер бокса, под который декодировали */
    int tried;
} CoverEntry;

static CoverEntry g_covers[PT_COVER_CACHE];
static int g_cover_next;

static void cover_cache_clear(void) {
    int i;
    for (i = 0; i < PT_COVER_CACHE; ++i) {
        if (g_covers[i].bmp) {
            DeleteObject(g_covers[i].bmp);
        }
        memset(&g_covers[i], 0, sizeof(g_covers[i]));
    }
    g_cover_next = 0;
}

/* Decode JPEG/PNG bytes into a DIB via IPicture (OLE), scaled to fit max_w/max_h. */
static HBITMAP bitmap_from_bytes(const unsigned char *data, size_t len, int max_w, int max_h,
                                 int *out_w, int *out_h) {
    HGLOBAL mem;
    IStream *stream = NULL;
    IPicture *pic = NULL;
    HBITMAP result = NULL;
    HRESULT hr;

    if (!data || len == 0) {
        return NULL;
    }
    mem = GlobalAlloc(GMEM_MOVEABLE, len);
    if (!mem) {
        return NULL;
    }
    memcpy(GlobalLock(mem), data, len);
    GlobalUnlock(mem);
    if (CreateStreamOnHGlobal(mem, TRUE, &stream) != S_OK) {
        GlobalFree(mem);
        return NULL;
    }
    hr = OleLoadPicture(stream, (LONG)len, FALSE, &IID_IPicture, (void **)&pic);
    if (hr != S_OK || !pic) {
        stream->lpVtbl->Release(stream);
        return NULL;
    }
    {
        OLE_XSIZE_HIMETRIC w_hm, h_hm;
        int src_w, src_h;
        double scale;
        int dst_w, dst_h;
        HDC screen = GetDC(NULL);
        HDC memdc = CreateCompatibleDC(screen);

        pic->lpVtbl->get_Width(pic, &w_hm);
        pic->lpVtbl->get_Height(pic, &h_hm);
        src_w = MulDiv((int)w_hm, 96, HIMETRIC_INCH);
        src_h = MulDiv((int)h_hm, 96, HIMETRIC_INCH);
        if (src_w <= 0 || src_h <= 0) {
            src_w = max_w;
            src_h = max_h;
        }
        scale = (double)max_w / (double)src_w;
        if ((double)max_h / (double)src_h < scale) {
            scale = (double)max_h / (double)src_h;
        }
        dst_w = (int)(src_w * scale + 0.5);
        dst_h = (int)(src_h * scale + 0.5);
        if (dst_w < 1) {
            dst_w = 1;
        }
        if (dst_h < 1) {
            dst_h = 1;
        }

        {
            BITMAPINFO bi;
            void *bits = NULL;
            memset(&bi, 0, sizeof(bi));
            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = dst_w;
            bi.bmiHeader.biHeight = -dst_h; /* top-down */
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            result = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
            if (result && bits) {
                HGDIOBJ old = SelectObject(memdc, result);
                RECT rc;
                SetRect(&rc, 0, 0, dst_w, dst_h);
                pic->lpVtbl->Render(pic, memdc, 0, 0, dst_w, dst_h, 0, (LONG)h_hm, (LONG)w_hm,
                                    -(LONG)h_hm, &rc);
                SelectObject(memdc, old);
                /* IPicture renders with alpha 0; force opaque so it shows on GDI */
                {
                    unsigned char *px = (unsigned char *)bits;
                    int i;
                    for (i = 0; i < dst_w * dst_h; ++i) {
                        px[i * 4 + 3] = 255;
                    }
                }
                if (out_w) {
                    *out_w = dst_w;
                }
                if (out_h) {
                    *out_h = dst_h;
                }
            }
        }
        DeleteDC(memdc);
        ReleaseDC(NULL, screen);
    }
    pic->lpVtbl->Release(pic);
    stream->lpVtbl->Release(stream);
    return result;
}

/* Cover for a book, scaled to box. Returns NULL when the FB2 has no image.
 * Негативный кэш обязателен: иначе книги без обложки снова парсятся на каждый кадр. */
static HBITMAP cover_for(const PtLibBook *b, int max_w, int max_h, int *w, int *h) {
    int i;
    unsigned char *data = NULL;
    size_t dlen = 0;
    HBITMAP bmp = NULL;
    CoverEntry *slot;

    for (i = 0; i < PT_COVER_CACHE; ++i) {
        if (g_covers[i].tried && strcmp(g_covers[i].doc_id, b->doc_id) == 0 &&
            g_covers[i].box_w == max_w && g_covers[i].box_h == max_h) {
            if (w) {
                *w = g_covers[i].w;
            }
            if (h) {
                *h = g_covers[i].h;
            }
            return g_covers[i].bmp;
        }
    }
    if (pt_book_cover(b->path, &data, &dlen) == 0) {
        bmp = bitmap_from_bytes(data, dlen, max_w, max_h, w, h);
        free(data);
    }
    slot = &g_covers[g_cover_next];
    if (slot->bmp) {
        DeleteObject(slot->bmp);
    }
    memset(slot, 0, sizeof(*slot));
    strncpy(slot->doc_id, b->doc_id, sizeof(slot->doc_id) - 1);
    slot->bmp = bmp;
    slot->tried = 1;
    slot->box_w = max_w;
    slot->box_h = max_h;
    if (bmp) {
        if (w) {
            slot->w = *w;
        }
        if (h) {
            slot->h = *h;
        }
    }
    g_cover_next = (g_cover_next + 1) % PT_COVER_CACHE;
    return bmp;
}

/* --- helpers ----------------------------------------------------------- */
static void utf8_to_wide(const char *u8, wchar_t *w, int wcap) {
    if (!u8 || !w || wcap <= 0) {
        w[0] = 0;
        return;
    }
    MultiByteToWideChar(CP_UTF8, 0, u8, -1, w, wcap);
}

static void wide_to_utf8(const wchar_t *w, char *u8, int cap) {
    if (!w || !u8 || cap <= 0) {
        u8[0] = 0;
        return;
    }
    WideCharToMultiByte(CP_UTF8, 0, w, -1, u8, cap, NULL, NULL);
}

static void save_settings(void) {
    if (g.conf_path[0]) {
        (void)pt_settings_save(&g.settings, g.conf_path);
    }
}

static void toast(const char *msg) {
    snprintf(g.toast, sizeof(g.toast), "%s", msg ? msg : "");
    g.toast_until = GetTickCount() + 4000;
    if (g.hwnd) {
        SetTimer(g.hwnd, 1, 400, NULL);
    }
}

static int measure_ctx_ok;

/* Text measurement through the current reader font, used by the layout engine. */
static int measure_text(void *ctx, const char *text, size_t len) {
    HDC dc = (HDC)ctx;
    wchar_t wbuf[2048];
    int wn;
    SIZE sz;
    if (!dc || len == 0) {
        return 0;
    }
    if (len > 2000) {
        len = 2000;
    }
    wn = MultiByteToWideChar(CP_UTF8, 0, text, (int)len, wbuf, 2047);
    if (wn <= 0) {
        return -1;
    }
    wbuf[wn] = 0;
    if (!GetTextExtentPoint32W(dc, wbuf, wn, &sz) || sz.cx <= 0) {
        return -1;
    }
    measure_ctx_ok = 1;
    return sz.cx;
}

static void make_fonts(void) {
    if (g.font_ui) {
        DeleteObject(g.font_ui);
    }
    if (g.font_small) {
        DeleteObject(g.font_small);
    }
    if (g.font_title) {
        DeleteObject(g.font_title);
    }
    if (g.font_read) {
        DeleteObject(g.font_read);
    }
    g.font_ui = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g.font_small = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g.font_title = CreateFontW(-26, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g.font_read = CreateFontW(-g.settings.font_size, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
}

static void draw_text(HDC dc, const wchar_t *s, RECT *rc, HFONT font, COLORREF color, UINT fmt) {
    HGDIOBJ old = SelectObject(dc, font);
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    /* Без DT_NOPREFIX DrawText глотает '&' как акселератор: "&quot;" → "quot;". */
    DrawTextW(dc, s, -1, rc, fmt | DT_NOPREFIX);
    SelectObject(dc, old);
}

static void fill_rect(HDC dc, RECT *rc, COLORREF color) {
    HBRUSH b = CreateSolidBrush(color);
    FillRect(dc, rc, b);
    DeleteObject(b);
}

static void round_rect(HDC dc, RECT *rc, int radius, COLORREF fill, COLORREF border) {
    HBRUSH b = CreateSolidBrush(fill);
    HPEN p = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ ob = SelectObject(dc, b);
    HGDIOBJ op = SelectObject(dc, p);
    RoundRect(dc, rc->left, rc->top, rc->right, rc->bottom, radius, radius);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
    DeleteObject(p);
}

static const char *book_author_line(const PtLibBook *b, char *buf, size_t cap) {
    int a;
    buf[0] = '\0';
    for (a = 0; a < b->author_count; ++a) {
        char one[PT_AUTHOR_MAX];
        if (a) {
            strncat(buf, ", ", cap - strlen(buf) - 1);
        }
        if (pt_author_format(&b->authors[a], g.settings.author_display, one, sizeof(one)) > 0) {
            strncat(buf, one, cap - strlen(buf) - 1);
        }
    }
    if (!buf[0]) {
        snprintf(buf, cap, "Неизвестный автор");
    }
    return buf;
}

/* --- library views ----------------------------------------------------- */
#define PT_LIB_VIEW_MODE_ALL 0
#define PT_LIB_VIEW_MODE_AUTHORS 1
#define PT_LIB_VIEW_MODE_SERIES 2
#define PT_LIB_VIEW_MODE_RECENT 3
#define PT_LIB_VIEW_MODE_UNREAD 4
#define PT_LIB_VIEW_MODE_COUNT 5

/* Порядок книг для каждого вида библиотеки: индексы в lib.books. */
static int g_lib_sorted[PT_LIB_BOOKS_MAX]; /* полный порядок вида */
static int g_lib_sorted_count;
static int g_lib_order[PT_LIB_BOOKS_MAX]; /* после фильтра поиска */
static int g_lib_order_count;
static int g_lib_mode = PT_LIB_VIEW_MODE_ALL;
static int g_lib_scroll;
static char g_lib_filter[96]; /* UTF-8: сужает список при наборе */
static int g_lib_page_rows = 8; /* видимых строк, для PgUp/PgDn */

static void apply_library_filter(void);
static const char *book_author_line(const PtLibBook *b, char *buf, size_t cap);

static void refresh_indices(void) {
    g.index_count = pt_library_list(&g.lib, PT_LIB_VIEW_TITLES, g.indices, PT_LIB_BOOKS_MAX);
}

/* Сравнение по названию без учёта регистра (для UTF-8 достаточно байтового). */
static int title_cmp(const PtLibBook *a, const PtLibBook *b) {
    const unsigned char *x = (const unsigned char *)a->title;
    const unsigned char *y = (const unsigned char *)b->title;
    while (*x && *y) {
        unsigned char cx = *x;
        unsigned char cy = *y;
        if (cx >= 'A' && cx <= 'Z') {
            cx = (unsigned char)(cx - 'A' + 'a');
        }
        if (cy >= 'A' && cy <= 'Z') {
            cy = (unsigned char)(cy - 'A' + 'a');
        }
        if (cx != cy) {
            return (int)cx - (int)cy;
        }
        ++x;
        ++y;
    }
    return (int)*x - (int)*y;
}

static const char *first_author_key(const PtLibBook *b) {
    if (b->author_count > 0 && b->authors[0].match_key[0]) {
        return b->authors[0].match_key;
    }
    return "яяяя|";
}

/* Заполняет g_lib_order для выбранного вида. */
static void build_library_order(int mode) {
    int i, j;
    int n = g.lib.book_count;
    if (n > PT_LIB_BOOKS_MAX) {
        n = PT_LIB_BOOKS_MAX;
    }
    for (i = 0; i < n; ++i) {
        g_lib_order[i] = i;
    }
    g_lib_order_count = n;

    for (i = 0; i < n; ++i) {
        for (j = i + 1; j < n; ++j) {
            const PtLibBook *a = &g.lib.books[g_lib_order[i]];
            const PtLibBook *b = &g.lib.books[g_lib_order[j]];
            int swap = 0;
            switch (mode) {
            case PT_LIB_VIEW_MODE_AUTHORS: {
                int cmp = strcmp(first_author_key(a), first_author_key(b));
                swap = cmp > 0 || (cmp == 0 && title_cmp(a, b) > 0);
                break;
            }
            case PT_LIB_VIEW_MODE_SERIES: {
                const char *sa = a->series[0] ? a->series : "\xff\xff";
                const char *sb = b->series[0] ? b->series : "\xff\xff";
                int cmp = strcmp(sa, sb);
                if (cmp == 0) {
                    if (a->series_num != b->series_num) {
                        swap = a->series_num > b->series_num;
                    } else {
                        swap = title_cmp(a, b) > 0;
                    }
                } else {
                    swap = cmp > 0;
                }
                break;
            }
            case PT_LIB_VIEW_MODE_RECENT:
                swap = b->mtime > a->mtime;
                break;
            case PT_LIB_VIEW_MODE_UNREAD:
                /* сначала то, что ещё не открывали: по дате файла */
                swap = b->mtime > a->mtime;
                break;
            default:
                swap = title_cmp(a, b) > 0;
                break;
            }
            if (swap) {
                int t = g_lib_order[i];
                g_lib_order[i] = g_lib_order[j];
                g_lib_order[j] = t;
            }
        }
    }

    if (mode == PT_LIB_VIEW_MODE_UNREAD) {
        /* неоткрытые — те, чего нет в last_book; остальные в конце */
        int out = 0;
        int tmp[PT_LIB_BOOKS_MAX];
        for (i = 0; i < n; ++i) {
            if (strcmp(g.lib.books[g_lib_order[i]].doc_id, g.settings.last_book) != 0) {
                tmp[out++] = g_lib_order[i];
            }
        }
        for (i = 0; i < n; ++i) {
            if (strcmp(g.lib.books[g_lib_order[i]].doc_id, g.settings.last_book) == 0) {
                tmp[out++] = g_lib_order[i];
            }
        }
        for (i = 0; i < n; ++i) {
            g_lib_order[i] = tmp[i];
        }
    }

    g_lib_sorted_count = g_lib_order_count;
    for (i = 0; i < g_lib_sorted_count; ++i) {
        g_lib_sorted[i] = g_lib_order[i];
    }
    apply_library_filter();
}

static int utf8_contains_ci(const char *hay, const char *needle) {
    wchar_t wh[512];
    wchar_t wn[128];
    if (!needle || !needle[0]) {
        return 1;
    }
    if (!hay || !hay[0]) {
        return 0;
    }
    utf8_to_wide(hay, wh, 512);
    utf8_to_wide(needle, wn, 128);
    CharLowerW(wh);
    CharLowerW(wn);
    return wcsstr(wh, wn) != NULL;
}

static int book_matches_filter(const PtLibBook *b) {
    char auth[256];
    if (!g_lib_filter[0]) {
        return 1;
    }
    if (utf8_contains_ci(b->title, g_lib_filter)) {
        return 1;
    }
    if (utf8_contains_ci(b->series, g_lib_filter)) {
        return 1;
    }
    book_author_line(b, auth, sizeof(auth));
    return utf8_contains_ci(auth, g_lib_filter);
}

static void apply_library_filter(void) {
    int i;
    g_lib_order_count = 0;
    for (i = 0; i < g_lib_sorted_count; ++i) {
        const PtLibBook *b = &g.lib.books[g_lib_sorted[i]];
        if (book_matches_filter(b)) {
            g_lib_order[g_lib_order_count++] = g_lib_sorted[i];
        }
    }
    if (g_lib_scroll < 0) {
        g_lib_scroll = 0;
    }
    if (g_lib_scroll > 0 && g_lib_scroll >= g_lib_order_count) {
        g_lib_scroll = g_lib_order_count > 0 ? g_lib_order_count - 1 : 0;
    }
}

static void lib_scroll_by(int delta) {
    g_lib_scroll += delta;
    if (g_lib_scroll < 0) {
        g_lib_scroll = 0;
    }
    if (g_lib_scroll > g_lib_order_count - 1) {
        g_lib_scroll = g_lib_order_count > 0 ? g_lib_order_count - 1 : 0;
    }
}

static void lib_filter_clear(void) {
    g_lib_filter[0] = '\0';
    apply_library_filter();
    g_lib_scroll = 0;
}

static void lib_filter_backspace(void) {
    size_t n = strlen(g_lib_filter);
    if (n == 0) {
        return;
    }
    while (n > 0 && (unsigned char)g_lib_filter[n - 1] >= 0x80 &&
           ((unsigned char)g_lib_filter[n - 1] & 0xC0) == 0x80) {
        --n;
    }
    if (n > 0) {
        --n;
    }
    g_lib_filter[n] = '\0';
    apply_library_filter();
    g_lib_scroll = 0;
}

static void lib_filter_append_wchar(wchar_t ch) {
    char utf8[8];
    wchar_t one[2];
    int n;
    size_t cur;
    if (ch < 32) {
        return;
    }
    one[0] = ch;
    one[1] = 0;
    n = WideCharToMultiByte(CP_UTF8, 0, one, 1, utf8, (int)sizeof(utf8) - 1, NULL, NULL);
    if (n <= 0) {
        return;
    }
    utf8[n] = '\0';
    cur = strlen(g_lib_filter);
    if (cur + (size_t)n >= sizeof(g_lib_filter)) {
        return;
    }
    memcpy(g_lib_filter + cur, utf8, (size_t)n + 1);
    apply_library_filter();
    g_lib_scroll = 0;
}

/* Recently added: newest mtime first. */
static void refresh_recent(void) {
    int i, j;
    int order[PT_LIB_BOOKS_MAX];
    int n = g.lib.book_count > PT_LIB_BOOKS_MAX ? PT_LIB_BOOKS_MAX : g.lib.book_count;
    for (i = 0; i < n; ++i) {
        order[i] = i;
    }
    for (i = 0; i < n; ++i) {
        for (j = i + 1; j < n; ++j) {
            if (g.lib.books[order[j]].mtime > g.lib.books[order[i]].mtime) {
                int t = order[i];
                order[i] = order[j];
                order[j] = t;
            }
        }
    }
    g.recent_count = n < 12 ? n : 12;
    for (i = 0; i < g.recent_count; ++i) {
        g.recent[i] = order[i];
    }
    for (i = g.recent_count; i < 12; ++i) {
        g.recent[i] = -1;
    }
}

static int find_by_docid(const char *docid) {
    int i;
    if (!docid || !docid[0]) {
        return -1;
    }
    for (i = 0; i < g.lib.book_count; ++i) {
        if (strcmp(g.lib.books[i].doc_id, docid) == 0) {
            return i;
        }
    }
    return -1;
}

static const PtRemoteBook *remote_of(const char *doc_id) {
    int i;
    if (!doc_id || !doc_id[0]) {
        return NULL;
    }
    for (i = 0; i < g.remote_count; ++i) {
        if (strcmp(g.remote[i].document_id, doc_id) == 0) {
            return &g.remote[i];
        }
    }
    return NULL;
}

static double progress_of(const char *doc_id) {
    const PtRemoteBook *r = remote_of(doc_id);
    if (g.last_progress_doc[0] && doc_id && strcmp(g.last_progress_doc, doc_id) == 0) {
        return g.last_progress;
    }
    return r ? r->percentage : 0.0;
}

static void apply_remote_catalog(void) {
    int n = 0;
    int i;
    const char *best_id = NULL;
    long long best_at = 0;
    g.remote_count = 0;
    if (pt_sync_books(&g.settings, g.remote, PT_SYNC_BOOKS_MAX, &n) != 0) {
        return;
    }
    g.remote_count = n;
    for (i = 0; i < n; ++i) {
        long long at = g.remote[i].opened_at > g.remote[i].updated_at ? g.remote[i].opened_at
                                                                      : g.remote[i].updated_at;
        if (at > best_at) {
            best_at = at;
            best_id = g.remote[i].document_id;
        }
    }
    if (best_id && best_at > g.settings.last_book_at && find_by_docid(best_id) >= 0) {
        strncpy(g.settings.last_book, best_id, sizeof(g.settings.last_book) - 1);
        g.settings.last_book_at = best_at;
        save_settings();
    }
}

#define WM_PT_LIB_DONE (WM_APP + 23)

static int g_lib_busy;
static int g_lib_busy_frame;
static HANDLE g_lib_thread;

typedef struct LibRefresh {
    PtSettings settings;
    PtLibrary lib;
    PtRemoteBook *remote;
    int remote_count;
    int remote_ok;
    char done_toast[160];
} LibRefresh;

static void rescan(void) {
    pt_library_init(&g.lib, g.settings.books_root);
    g.lib.author_display = g.settings.author_display;
    (void)pt_library_scan(&g.lib);
    if (pt_sync_health(&g.settings) == 0 && pt_sync_library(&g.settings, g.settings.books_root) == 0) {
        pt_library_init(&g.lib, g.settings.books_root);
        g.lib.author_display = g.settings.author_display;
        (void)pt_library_scan(&g.lib);
    }
    apply_remote_catalog();
    refresh_indices();
    refresh_recent();
    g.last_book = find_by_docid(g.settings.last_book);
    cover_cache_clear();
}

static void apply_refresh_catalog(const LibRefresh *job) {
    int i;
    const char *best_id = NULL;
    long long best_at = 0;
    g.remote_count = 0;
    if (!job || !job->remote_ok || !job->remote) {
        return;
    }
    g.remote_count = job->remote_count;
    memcpy(g.remote, job->remote, sizeof(PtRemoteBook) * (size_t)job->remote_count);
    for (i = 0; i < g.remote_count; ++i) {
        long long at = g.remote[i].opened_at > g.remote[i].updated_at ? g.remote[i].opened_at
                                                                      : g.remote[i].updated_at;
        if (at > best_at) {
            best_at = at;
            best_id = g.remote[i].document_id;
        }
    }
    if (best_id && best_at > g.settings.last_book_at && find_by_docid(best_id) >= 0) {
        strncpy(g.settings.last_book, best_id, sizeof(g.settings.last_book) - 1);
        g.settings.last_book_at = best_at;
        save_settings();
    }
}

static DWORD WINAPI library_refresh_thread(LPVOID param) {
    LibRefresh *job = (LibRefresh *)param;
    int n = 0;
    if (!job) {
        return 1;
    }
    pt_library_init(&job->lib, job->settings.books_root);
    job->lib.author_display = job->settings.author_display;
    (void)pt_library_scan(&job->lib);
    if (pt_sync_health(&job->settings) == 0 &&
        pt_sync_library(&job->settings, job->settings.books_root) == 0) {
        pt_library_init(&job->lib, job->settings.books_root);
        job->lib.author_display = job->settings.author_display;
        (void)pt_library_scan(&job->lib);
    }
    job->remote = (PtRemoteBook *)calloc(PT_SYNC_BOOKS_MAX, sizeof(PtRemoteBook));
    if (job->remote && pt_sync_books(&job->settings, job->remote, PT_SYNC_BOOKS_MAX, &n) == 0) {
        job->remote_ok = 1;
        job->remote_count = n;
    }
    if (g.hwnd) {
        PostMessageW(g.hwnd, WM_PT_LIB_DONE, 0, (LPARAM)job);
    }
    return 0;
}

static void start_library_refresh(const char *done_toast) {
    LibRefresh *job;
    if (g_lib_busy) {
        return;
    }
    if (!g.hwnd) {
        rescan();
        return;
    }
    job = (LibRefresh *)calloc(1, sizeof(LibRefresh));
    if (!job) {
        rescan();
        return;
    }
    job->settings = g.settings;
    snprintf(job->done_toast, sizeof(job->done_toast), "%s",
             done_toast && done_toast[0] ? done_toast : "Библиотека обновлена");
    g_lib_busy = 1;
    g_lib_busy_frame = 0;
    SetCursor(LoadCursor(NULL, IDC_WAIT));
    SetTimer(g.hwnd, 2, 180, NULL);
    InvalidateRect(g.hwnd, NULL, FALSE);
    UpdateWindow(g.hwnd);
    g_lib_thread = CreateThread(NULL, 0, library_refresh_thread, job, 0, NULL);
    if (!g_lib_thread) {
        free(job);
        g_lib_busy = 0;
        KillTimer(g.hwnd, 2);
        rescan();
        InvalidateRect(g.hwnd, NULL, FALSE);
    }
}

static void finish_library_refresh(LibRefresh *job) {
    if (g_lib_thread) {
        CloseHandle(g_lib_thread);
        g_lib_thread = NULL;
    }
    if (job) {
        g.lib = job->lib;
        apply_refresh_catalog(job);
        refresh_indices();
        refresh_recent();
        g.last_book = find_by_docid(g.settings.last_book);
        cover_cache_clear();
        if (g.view == PT_VIEW_LIBRARY) {
            build_library_order(g_lib_mode);
        }
        toast(job->done_toast);
        free(job->remote);
        free(job);
    }
    g_lib_busy = 0;
    if (g.hwnd) {
        KillTimer(g.hwnd, 2);
        SetCursor(LoadCursor(NULL, IDC_ARROW));
        InvalidateRect(g.hwnd, NULL, FALSE);
    }
}

static void paint_home_button(HDC dc, RECT *rc, const wchar_t *label) {
    COLORREF fill = g_lib_busy ? RGB(34, 36, 40) : C_PANEL_HI;
    COLORREF text = g_lib_busy ? C_TEXT_DIM : C_TEXT;
    round_rect(dc, rc, 8, fill, C_LINE);
    draw_text(dc, label, rc, g.font_small, text, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static void paint_library_busy(HDC dc, RECT client) {
    RECT bar;
    wchar_t text[80];
    int dots;
    if (!g_lib_busy) {
        return;
    }
    bar.left = 0;
    bar.top = client.bottom - 36;
    bar.right = client.right;
    bar.bottom = client.bottom;
    fill_rect(dc, &bar, C_PANEL);
    dots = g_lib_busy_frame % 4;
    _snwprintf(text, 80, L"Обновляю библиотеку%.*s", dots, L"...");
    text[79] = L'\0';
    bar.left = 24;
    draw_text(dc, text, &bar, g.font_small, C_ACCENT, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
}

/* --- reading ----------------------------------------------------------- */
static void close_book(void) {
    free(g.text);
    g.text = NULL;
    g.text_len = 0;
    free(g.line_offsets);
    g.line_offsets = NULL;
    g.line_count = 0;
    free(g.page_offsets);
    g.page_offsets = NULL;
    g.page_count = 0;
    g.page = 0;
}

#define PT_MAX_READ_WIDTH 760 /* комфортная длина строки даже в развёрнутом окне */

static RECT reader_rect(void) {
    RECT rc, out;
    int width;
    GetClientRect(g.hwnd, &rc);
    width = rc.right - 112;
    if (width > PT_MAX_READ_WIDTH) {
        width = PT_MAX_READ_WIDTH;
    }
    out.left = (rc.right - width) / 2;
    out.right = out.left + width;
    out.top = 72;
    out.bottom = rc.bottom - 56; /* запас под футер и нижнее поле */
    if (width < 200) {
        out.left = 16;
        out.right = rc.right - 16;
    }
    return out;
}

/* Re-flow text for the current window size and font. Keeps the reading
 * position as a fraction of the book so a resize does not lose the place. */
static void layout_text(void) {
    RECT r;
    HDC dc;
    int lines_per_page;
    int line_h;
    double at;
    int target_page;

    if (!g.text || g.text_len == 0) {
        return;
    }
    r = reader_rect();
    if (r.right - r.left < 80 || r.bottom - r.top < 40) {
        return;
    }
    at = (g.page_count > 1) ? (double)g.page / (double)(g.page_count - 1) : 0.0;

    if (!g.line_offsets) {
        g.line_offsets = (size_t *)malloc(sizeof(size_t) * PT_MAX_LINES);
        if (!g.line_offsets) {
            return;
        }
    }
    if (!g.page_offsets) {
        g.page_offsets = (size_t *)malloc(sizeof(size_t) * PT_MAX_PAGES);
        if (!g.page_offsets) {
            return;
        }
    }

    dc = CreateCompatibleDC(NULL);
    if (!dc) {
        return;
    }
    SelectObject(dc, g.font_read);
    SetTextCharacterExtra(dc, 0);
    SetMapMode(dc, MM_TEXT);
    measure_ctx_ok = 0;
    g.line_count = pt_layout_lines(g.text, g.text_len, r.right - r.left, measure_text, dc,
                                   g.line_offsets, PT_MAX_LINES);
    DeleteDC(dc);
    if (g.line_count <= 0) {
        g.line_count = 0;
        g.page_count = 1;
        g.page = 0;
        return;
    }

    SelectObject(dc, g.font_read);
    line_h = g.settings.font_size + g.settings.font_size / 3;
    {
        TEXTMETRICW tm;
        if (GetTextMetricsW(dc, &tm)) {
            line_h = tm.tmHeight + tm.tmExternalLeading + 4;
        }
    }
    if (line_h < 12) {
        line_h = 12;
    }
    lines_per_page = (r.bottom - r.top) / line_h;
    if (lines_per_page < 3) {
        lines_per_page = 3;
    }
    g.line_h = line_h;
    g.page_count = pt_layout_pages(g.text, g.text_len, g.line_offsets, g.line_count, lines_per_page,
                                   measure_text, dc, g.page_offsets, PT_MAX_PAGES);
    if (g.page_count < 1) {
        g.page_count = 1;
        g.page_offsets[0] = 0;
        g.page_offsets[1] = g.text_len;
    }
    target_page = (int)(at * (double)(g.page_count > 1 ? g.page_count - 1 : 0) + 0.5);
    if (target_page < 0) {
        target_page = 0;
    }
    if (target_page >= g.page_count) {
        target_page = g.page_count - 1;
    }
    g.page = target_page;
    g.layout_width = r.right - r.left;
    g.layout_height = r.bottom - r.top;
    g.layout_font = g.settings.font_size;
    g.lines_per_page = lines_per_page;
}

static void push_progress(void);

static void open_book(int idx) {
    const PtLibBook *b;
    char *text = NULL;
    size_t tlen = 0;
    PtProgress remote;

    if (idx < 0 || idx >= g.lib.book_count) {
        return;
    }
    b = &g.lib.books[idx];
    close_book();
    if (pt_book_extract_text(b->path, &text, &tlen) != 0 || !text) {
        toast("Не удалось открыть книгу");
        return;
    }
    g.text = text;
    g.text_len = tlen;
    g.cur_book = idx;
    g.page = 0;
    g.page_count = 1;

    strncpy(g.settings.last_book, b->doc_id, sizeof(g.settings.last_book) - 1);
    g.settings.last_book_at = (long long)time(NULL);
    g.last_book = idx; /* карточка «последняя открытая» на главном */
    save_settings();

    layout_text();

    {
        double pct = progress_of(b->doc_id);
        if (pct > 0.0 && g.page_count > 1) {
            int page = (int)(pct * (double)(g.page_count - 1) + 0.5);
            if (page < 0) {
                page = 0;
            }
            if (page >= g.page_count) {
                page = g.page_count - 1;
            }
            g.page = page;
        }
        g.last_progress = pct;
        strncpy(g.last_progress_doc, b->doc_id, sizeof(g.last_progress_doc) - 1);
        g.book_finished = pct >= 0.99;
    }

    memset(&remote, 0, sizeof(remote));
    if (pt_sync_pull(&g.settings, b->doc_id, &remote) == 0) {
        if (remote.percentage > 0.0) {
            int page = (int)(remote.percentage *
                                 (double)(g.page_count > 1 ? g.page_count - 1 : 0) + 0.5);
            if (page > 0 && page < g.page_count) {
                g.page = page;
            }
        }
        g.last_progress = remote.percentage;
        strncpy(g.last_progress_doc, b->doc_id, sizeof(g.last_progress_doc) - 1);
        g.book_finished = remote.finished || remote.percentage >= 0.99;
    }
    g.view = PT_VIEW_READ;
    if (g.page_count > 0 && g.page >= g.page_count - 1) {
        g.book_finished = 1;
        push_progress();
    }
}

static void push_progress(void) {
    PtProgress prog;
    const PtLibBook *b;
    if (!g.text || g.cur_book < 0 || g.cur_book >= g.lib.book_count) {
        return;
    }
    b = &g.lib.books[g.cur_book];
    memset(&prog, 0, sizeof(prog));
    strncpy(prog.document_id, b->doc_id, sizeof(prog.document_id) - 1);
    snprintf(prog.progress, sizeof(prog.progress), "page:%d", g.page);
    strncpy(prog.device, g.settings.device_name, sizeof(prog.device) - 1);
    strncpy(prog.device_id, "win32", sizeof(prog.device_id) - 1);
    prog.percentage = (g.page_count > 1) ? (double)g.page / (double)(g.page_count - 1) : (g.text ? 1.0 : 0.0);
    if (g.page_count > 0 && g.page >= g.page_count - 1) {
        g.book_finished = 1;
        prog.percentage = 1.0;
    }
    prog.finished = g.book_finished;
    prog.updated_at = (long long)time(NULL);
    g.last_progress = prog.percentage;
    strncpy(g.last_progress_doc, b->doc_id, sizeof(g.last_progress_doc) - 1);
    (void)pt_sync_push(&g.settings, &prog);
}

static void turn_page(int delta) {
    int next = g.page + delta;
    if (next < 0 || next >= g.page_count) {
        return;
    }
    g.page = next;
    if (g.page >= g.page_count - 1) {
        g.book_finished = 1;
        push_progress();
    }
    InvalidateRect(g.hwnd, NULL, FALSE);
}

static void mark_finished(void) {
    if (!g.text || g.page_count < 1) {
        return;
    }
    g.page = g.page_count - 1;
    g.book_finished = 1;
    push_progress();
    toast("Книга отмечена прочитанной");
    InvalidateRect(g.hwnd, NULL, FALSE);
}

static void change_font(int delta) {
    int before = g.settings.font_size;
    g.settings.font_size += delta;
    if (g.settings.font_size < PT_FS_MIN) {
        g.settings.font_size = PT_FS_MIN;
    }
    if (g.settings.font_size > PT_FS_MAX) {
        g.settings.font_size = PT_FS_MAX;
    }
    if (g.settings.font_size == before) {
        return;
    }
    make_fonts();
    if (g.text) {
        layout_text();
    }
    save_settings();
    InvalidateRect(g.hwnd, NULL, FALSE);
}

/* --- painting: home ---------------------------------------------------- */
static int hit_last;
static int hit_recent[12];
static RECT last_rect;
static RECT btn_settings;
static RECT btn_library;
static RECT btn_rescan;
static RECT btn_app_update;
static RECT recent_strip_rect;
static PtUpdateInfo g_upd;
static int g_upd_busy;
static char g_upd_seen[PT_UPDATE_VER_MAX];

#define WM_PT_UPD_CHECK (WM_APP + 21)
#define WM_PT_UPD_INSTALL (WM_APP + 22)

static DWORD WINAPI update_check_thread(LPVOID param) {
    int quiet = (int)(INT_PTR)param;
    PtUpdateInfo *info = (PtUpdateInfo *)calloc(1, sizeof(PtUpdateInfo));
    if (!info) {
        PostMessageW(g.hwnd, WM_PT_UPD_CHECK, (WPARAM)quiet, 0);
        return 0;
    }
    (void)pt_update_check(info);
    if (!g.hwnd || !PostMessageW(g.hwnd, WM_PT_UPD_CHECK, (WPARAM)quiet, (LPARAM)info)) {
        free(info);
    }
    return 0;
}

static DWORD WINAPI update_install_thread(LPVOID param) {
    PtUpdateInfo *info = (PtUpdateInfo *)param;
    char err[PT_UPDATE_ERR_MAX];
    int rc;
    err[0] = '\0';
    rc = pt_update_install(info, err, sizeof(err));
    free(info);
    if (rc == 0) {
        PostMessageW(g.hwnd, WM_PT_UPD_INSTALL, 1, 0);
    } else {
        char *copy = (char *)malloc(PT_UPDATE_ERR_MAX);
        if (copy) {
            strncpy(copy, err[0] ? err : "не удалось установить обновление", PT_UPDATE_ERR_MAX - 1);
            copy[PT_UPDATE_ERR_MAX - 1] = '\0';
        }
        if (!PostMessageW(g.hwnd, WM_PT_UPD_INSTALL, 0, (LPARAM)copy)) {
            free(copy);
        }
    }
    return 0;
}

static void start_update_check(int quiet) {
    HANDLE th;
    if (g_upd_busy || !g.hwnd) {
        return;
    }
    g_upd_busy = 1;
    th = CreateThread(NULL, 0, update_check_thread, (LPVOID)(INT_PTR)quiet, 0, NULL);
    if (!th) {
        g_upd_busy = 0;
        return;
    }
    CloseHandle(th);
}

static void start_update_install(void) {
    HANDLE th;
    PtUpdateInfo *copy;
    if (g_upd_busy || !g_upd.available) {
        return;
    }
    copy = (PtUpdateInfo *)malloc(sizeof(PtUpdateInfo));
    if (!copy) {
        toast("Не удалось начать обновление");
        return;
    }
    *copy = g_upd;
    g_upd_busy = 1;
    toast("Скачиваю обновление…");
    if (g.hwnd) {
        InvalidateRect(g.hwnd, NULL, FALSE);
    }
    th = CreateThread(NULL, 0, update_install_thread, copy, 0, NULL);
    if (!th) {
        free(copy);
        g_upd_busy = 0;
        toast("Не удалось начать обновление");
        return;
    }
    CloseHandle(th);
}

static void offer_update_install(void) {
    wchar_t msg[512];
    wchar_t latest[64];
    if (!g_upd.available) {
        return;
    }
    utf8_to_wide(g_upd.latest, latest, 64);
    _snwprintf(msg, 512, L"Доступна версия %s. Установить сейчас и перезапустить программу?", latest);
    msg[511] = L'\0';
    if (MessageBoxW(g.hwnd, msg, L"ptreader", MB_YESNO | MB_ICONQUESTION) == IDYES) {
        start_update_install();
    }
}

static void paint_home(HDC dc, RECT client) {
    int pad = 40;
    int y = 28;
    wchar_t w[1024];
    char line[512];
    RECT rc;
    HBRUSH bg = CreateSolidBrush(C_BG);

    FillRect(dc, &client, bg);
    DeleteObject(bg);

    rc.left = pad;
    rc.top = y;
    rc.right = client.right - 220;
    rc.bottom = y + 34;
    draw_text(dc, L"ptreader", &rc, g.font_title, C_TEXT, DT_LEFT | DT_SINGLELINE);

    /* кнопки справа: широкие hit-зоны (раньше «Настройки» были ~64 px). */
    {
        int gap = 10;
        int bw_settings = 120;
        int bw_library = 120;
        int bw_rescan = 110;
        int x = client.right - pad;

        btn_settings.right = x;
        btn_settings.left = x - bw_settings;
        btn_settings.top = y;
        btn_settings.bottom = y + 40;
        x = btn_settings.left - gap;

        btn_library.right = x;
        btn_library.left = x - bw_library;
        btn_library.top = y;
        btn_library.bottom = y + 40;
        x = btn_library.left - gap;

        btn_rescan.right = x;
        btn_rescan.left = x - bw_rescan;
        btn_rescan.top = y;
        btn_rescan.bottom = y + 40;
        x = btn_rescan.left - gap;
        btn_app_update.left = btn_app_update.top = btn_app_update.right = btn_app_update.bottom = 0;
        if (g_upd.available) {
            int bw_upd = 150;
            btn_app_update.right = x;
            btn_app_update.left = x - bw_upd;
            btn_app_update.top = y;
            btn_app_update.bottom = y + 40;
        }
    }
    if (g_upd.available) {
        wchar_t label[80];
        wchar_t latest[32];
        utf8_to_wide(g_upd.latest, latest, 32);
        _snwprintf(label, 80, L"Версия %s", latest);
        label[79] = L'\0';
        round_rect(dc, &btn_app_update, 8, C_ACCENT_DIM, C_ACCENT);
        draw_text(dc, label, &btn_app_update, g.font_small, C_TEXT,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    paint_home_button(dc, &btn_rescan, L"Обновить");
    paint_home_button(dc, &btn_library, L"Библиотека");
    paint_home_button(dc, &btn_settings, L"Настройки");

    rc.left = pad;
    rc.right = client.right - pad;
    rc.top = y + 26;
    rc.bottom = rc.top + 20;
    {
        char sub[80];
        snprintf(sub, sizeof(sub), "Версия %s", PT_VERSION);
        utf8_to_wide(sub, w, 1024);
        draw_text(dc, w, &rc, g.font_small, C_ACCENT_DIM, DT_LEFT | DT_SINGLELINE);
    }
    y += 68;

    hit_last = 0;
    last_rect.left = last_rect.top = last_rect.right = last_rect.bottom = 0;

    if (g.last_book >= 0 && g.last_book < g.lib.book_count) {
        const PtLibBook *b = &g.lib.books[g.last_book];
        RECT card;
        int cover_w = 150;
        int cover_h = 220;
        HBITMAP bmp;
        int bw = 0, bh = 0;

        card.left = pad;
        card.top = y;
        card.right = client.right - pad;
        card.bottom = y + cover_h + 40;
        round_rect(dc, &card, 16, C_PANEL, C_LINE);
        last_rect = card;
        hit_last = 1;

        bmp = cover_for(b, cover_w, cover_h, &bw, &bh);
        {
            RECT cr;
            cr.left = card.left + 20;
            cr.top = card.top + 20;
            cr.right = cr.left + cover_w;
            cr.bottom = cr.top + cover_h;
            if (bmp) {
                HDC mdc = CreateCompatibleDC(dc);
                HGDIOBJ old = SelectObject(mdc, bmp);
                SetStretchBltMode(dc, HALFTONE);
                StretchBlt(dc, cr.left, cr.top, bw, bh, mdc, 0, 0, bw, bh, SRCCOPY);
                SelectObject(mdc, old);
                DeleteDC(mdc);
                cr.right = cr.left + bw;
                cr.bottom = cr.top + bh;
            } else {
                round_rect(dc, &cr, 10, C_PANEL_HI, C_LINE);
                draw_text(dc, L"нет обложки", &cr, g.font_small, C_TEXT_DIM,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
        }

        {
            int tx = card.left + cover_w + 44;
            RECT tr;
            char authbuf[256];
            tr.left = tx;
            tr.top = card.top + 28;
            tr.right = card.right - 24;
            tr.bottom = tr.top + 34;
            utf8_to_wide(b->title[0] ? b->title : "Без названия", w, 1024);
            draw_text(dc, w, &tr, g.font_title, C_TEXT,
                      DT_LEFT | DT_WORDBREAK | DT_END_ELLIPSIS);

            book_author_line(b, authbuf, sizeof(authbuf));
            utf8_to_wide(authbuf, w, 1024);
            tr.top = tr.bottom + 6;
            tr.bottom = tr.top + 22;
            draw_text(dc, w, &tr, g.font_ui, C_TEXT_DIM, DT_LEFT | DT_SINGLELINE);

            tr.top = tr.bottom + 26;
            tr.bottom = tr.top + 8;
            fill_rect(dc, &tr, C_PANEL_HI);
            {
                RECT fill = tr;
                double pct = 0.0;
                /* Нельзя звать sync из WM_PAINT: при недоступном сервере UI
                 * зависает на sync_timeout_ms и клики по «Настройки» «мёртвые». */
                pct = progress_of(b->doc_id);
                if (pct < 0.0) {
                    pct = 0.0;
                }
                if (pct > 1.0) {
                    pct = 1.0;
                }
                fill.right = fill.left + (int)((tr.right - tr.left) * pct);
                if (fill.right > fill.left) {
                    fill_rect(dc, &fill, C_ACCENT);
                }
                snprintf(line, sizeof(line), "%s   %.0f%%", pt_book_format_label(b->path),
                         pct * 100.0);
                utf8_to_wide(line, w, 1024);
                tr.top = tr.bottom + 10;
                tr.bottom = tr.top + 20;
                draw_text(dc, w, &tr, g.font_small, C_ACCENT, DT_LEFT | DT_SINGLELINE);
            }
        }
        y = card.bottom + 44;
    } else {
        RECT card;
        card.left = pad;
        card.top = y;
        card.right = client.right - pad;
        card.bottom = y + 120;
        round_rect(dc, &card, 16, C_PANEL, C_LINE);
        draw_text(dc, L"Откройте любую книгу — она появится здесь", &card, g.font_ui, C_TEXT_DIM,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        y = card.bottom + 44;
    }

    /* recent strip */
    {
        RECT tr;
        tr.left = pad;
        tr.top = y;
        tr.right = client.right - pad;
        tr.bottom = y + 26;
        draw_text(dc, L"Последние добавленные", &tr, g.font_ui, C_TEXT, DT_LEFT | DT_SINGLELINE);
        y = tr.bottom + 14;
    }
    {
        int i;
        int cw = 104, ch = 148, gap = 18;
        int x = pad;
        memset(hit_recent, 0, sizeof(hit_recent));
        recent_strip_rect.left = pad;
        recent_strip_rect.top = y;
        recent_strip_rect.right = client.right - pad;
        recent_strip_rect.bottom = y + ch;
        for (i = 0; i < g.recent_count; ++i) {
            int idx = g.recent[i];
            const PtLibBook *b = &g.lib.books[idx];
            RECT cr;
            HBITMAP bmp;
            int bw = 0, bh = 0;
            if (x + cw > client.right - pad) {
                break;
            }
            cr.left = x;
            cr.top = y;
            cr.right = x + cw;
            cr.bottom = y + ch;
            round_rect(dc, &cr, 8, C_PANEL, C_LINE);
            bmp = cover_for(b, cw - 12, ch - 12, &bw, &bh);
            if (bmp) {
                /* вписываем обложку по центру карточки, не растягивая */
                int ox = cr.left + (cw - bw) / 2;
                int oy = cr.top + 6;
                HDC mdc = CreateCompatibleDC(dc);
                HGDIOBJ old = SelectObject(mdc, bmp);
                SetStretchBltMode(dc, HALFTONE);
                StretchBlt(dc, ox, oy, bw, bh, mdc, 0, 0, bw, bh, SRCCOPY);
                SelectObject(mdc, old);
                DeleteDC(mdc);
            } else {
                RECT in = cr;
                in.left += 6;
                in.top += 6;
                in.right -= 6;
                in.bottom -= 6;
                round_rect(dc, &in, 6, C_PANEL_HI, C_PANEL_HI);
                utf8_to_wide(b->title[0] ? b->title : "?", w, 1024);
                draw_text(dc, w, &in, g.font_small, C_TEXT_DIM,
                          DT_CENTER | DT_WORDBREAK | DT_END_ELLIPSIS);
            }
            hit_recent[idx] = 1;
            x += cw + gap;
        }
        y += ch + 12;
    }

    if (g.toast[0] && GetTickCount() < g.toast_until) {
        RECT tr;
        utf8_to_wide(g.toast, w, 1024);
        tr.left = pad;
        tr.top = client.bottom - 40;
        tr.right = client.right - pad;
        tr.bottom = client.bottom - 14;
        draw_text(dc, w, &tr, g.font_small, C_ACCENT, DT_LEFT | DT_SINGLELINE);
    }
}

/* --- painting: reader -------------------------------------------------- */
static RECT btn_back;
static RECT btn_prev;
static RECT btn_next;
static RECT btn_done;

static void paint_reader(HDC dc, RECT client) {
    RECT r = reader_rect();
    int i;
    int y;
    int line_h;
    wchar_t w[2048];
    char st[200];
    const PtLibBook *b = (g.cur_book >= 0 && g.cur_book < g.lib.book_count)
                             ? &g.lib.books[g.cur_book]
                             : NULL;

    fill_rect(dc, &client, C_BG);

    /* top bar */
    {
        RECT top;
        top.left = 0;
        top.top = 0;
        top.right = client.right;
        top.bottom = 56;
        fill_rect(dc, &top, C_PANEL);

        btn_back.left = 16;
        btn_back.top = 12;
        btn_back.right = 116;
        btn_back.bottom = 44;
        round_rect(dc, &btn_back, 8, C_PANEL_HI, C_LINE);
        draw_text(dc, L"← Библиотека", &btn_back, g.font_small, C_TEXT,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        if (b) {
            RECT tr;
            char title[512];
            snprintf(title, sizeof(title), "%s", b->title[0] ? b->title : "Без названия");
            utf8_to_wide(title, w, 2048);
            tr.left = 132;
            tr.top = 8;
            tr.right = client.right - 400;
            tr.bottom = 34;
            draw_text(dc, w, &tr, g.font_ui, C_TEXT, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
            {
                char authbuf[256];
                book_author_line(b, authbuf, sizeof(authbuf));
                utf8_to_wide(authbuf, w, 2048);
                tr.top = 30;
                tr.bottom = 50;
                draw_text(dc, w, &tr, g.font_small, C_TEXT_DIM,
                          DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
            }
        }

        btn_done.left = client.right - 372;
        btn_done.top = 12;
        btn_done.right = client.right - 248;
        btn_done.bottom = 44;
        btn_prev.left = client.right - 236;
        btn_prev.top = 12;
        btn_prev.right = client.right - 140;
        btn_prev.bottom = 44;
        btn_next.left = client.right - 132;
        btn_next.top = 12;
        btn_next.right = client.right - 16;
        btn_next.bottom = 44;
        round_rect(dc, &btn_done, 8, C_PANEL_HI, C_LINE);
        round_rect(dc, &btn_prev, 8, C_PANEL_HI, C_LINE);
        round_rect(dc, &btn_next, 8, C_PANEL_HI, C_LINE);
        draw_text(dc, g.book_finished ? L"Прочитана" : L"Прочитанная", &btn_done, g.font_small, C_TEXT,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        draw_text(dc, L"◀ Назад", &btn_prev, g.font_small, C_TEXT,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        draw_text(dc, L"Далее ▶", &btn_next, g.font_small, C_TEXT,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    if (!g.text) {
        draw_text(dc, L"Книга не выбрана", &client, g.font_ui, C_TEXT_DIM,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }

    /* text: one laid-out line at a time, clipped strictly to the reader area */
    line_h = g.line_h > 0 ? g.line_h : g.settings.font_size + g.settings.font_size / 3;
    y = r.top;
    {
        int first_line = -1;
        int k;
        size_t page_start = g.page_offsets[g.page];
        size_t page_end = g.page_offsets[g.page + 1];

        for (k = 0; k < g.line_count; ++k) {
            if (g.line_offsets[k] >= page_start && g.line_offsets[k] < page_end) {
                first_line = k;
                break;
            }
        }
        if (first_line < 0) {
            first_line = g.line_count;
        }
        SelectObject(dc, g.font_read);
        SetTextColor(dc, C_TEXT);
        SetBkMode(dc, TRANSPARENT);
        {
            HRGN clip = CreateRectRgn(r.left, r.top, r.right, r.bottom);
            SelectClipRgn(dc, clip);
            for (i = 0; first_line + i < g.line_count; ++i) {
                int li = first_line + i;
                size_t a = g.line_offsets[li];
                size_t bnd = g.line_offsets[li + 1];
                int wn;
                if (a >= page_end || y + line_h > r.bottom) {
                    break; /* никогда не вылезаем за нижнюю границу */
                }
                if (bnd > page_end) {
                    bnd = page_end;
                }
                if (bnd > a) {
                    wn = MultiByteToWideChar(CP_UTF8, 0, g.text + a, (int)(bnd - a), w, 2047);
                    if (wn > 0) {
                        w[wn] = 0;
                        TextOutW(dc, r.left, y, w, wn);
                    }
                }
                y += line_h;
            }
            SelectClipRgn(dc, NULL);
            DeleteObject(clip);
        }
    }

    /* footer */
    {
        RECT f;
        f.left = r.left;
        f.right = r.right;
        f.bottom = client.bottom - 14;
        f.top = f.bottom - 22;
        snprintf(st, sizeof(st), "%d / %d", g.page + 1, g.page_count);
        utf8_to_wide(st, w, 2048);
        draw_text(dc, w, &f, g.font_small, C_TEXT_DIM, DT_LEFT | DT_SINGLELINE);

        f.left = r.right - 220;
        snprintf(st, sizeof(st), "шрифт %d   стрелки ← →", g.settings.font_size);
        utf8_to_wide(st, w, 2048);
        draw_text(dc, w, &f, g.font_small, C_TEXT_DIM, DT_RIGHT | DT_SINGLELINE);
    }
}

/* --- painting: library ------------------------------------------------- */
/* Геометрия интерактивных элементов для автоматических тестов.
 * Тесты не должны угадывать пиксели: они читают этот отчёт. */
static void write_ui_report(const char *path);
static RECT lib_tabs[PT_LIB_VIEW_MODE_COUNT];
static RECT lib_row_rects[PT_LIB_BOOKS_MAX];
static int lib_row_books[PT_LIB_BOOKS_MAX];
static int lib_row_count;
static RECT lib_back;
static int lib_rows_top;

/* Отладочный дамп геометрии: координаты вкладок и первых строк.
 * Нужен тестам, которые кликают по интерфейсу, — угадывать пиксели нельзя. */
static void lib_dump_geometry(const RECT *client, const char *report_path);

static const wchar_t *lib_mode_title(int mode) {
    switch (mode) {
    case PT_LIB_VIEW_MODE_AUTHORS:
        return L"По авторам";
    case PT_LIB_VIEW_MODE_SERIES:
        return L"По сериям";
    case PT_LIB_VIEW_MODE_RECENT:
        return L"Недавние";
    case PT_LIB_VIEW_MODE_UNREAD:
        return L"Не прочитанные";
    default:
        return L"Все книги";
    }
}

static const char *lib_mode_key(int mode) {
    switch (mode) {
    case PT_LIB_VIEW_MODE_AUTHORS:
        return "authors";
    case PT_LIB_VIEW_MODE_SERIES:
        return "series";
    case PT_LIB_VIEW_MODE_RECENT:
        return "recent";
    case PT_LIB_VIEW_MODE_UNREAD:
        return "unread";
    default:
        return "all";
    }
}

static void paint_library(HDC dc, RECT client) {
    int pad = 32;
    int y = 24;
    int i;
    int mode;
    wchar_t w[512];
    char authbuf[256];

    fill_rect(dc, &client, C_BG);
    lib_row_count = 0;

    /* шапка */
    {
        RECT tr;
        tr.left = pad;
        tr.top = y;
        tr.right = client.right - pad - 180;
        tr.bottom = y + 34;
        draw_text(dc, L"Библиотека", &tr, g.font_title, C_TEXT, DT_LEFT | DT_SINGLELINE);

        lib_back.left = client.right - pad - 168;
        lib_back.top = y + 2;
        lib_back.right = client.right - pad;
        lib_back.bottom = y + 34;
        round_rect(dc, &lib_back, 8, C_PANEL_HI, C_LINE);
        draw_text(dc, L"← На главный", &lib_back, g.font_small, C_TEXT,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        y = tr.bottom + 14;
    }

    /* вкладки видов */
    {
        int x = pad;
        int tab_w;
        for (mode = 0; mode < PT_LIB_VIEW_MODE_COUNT; ++mode) {
            int tw = 0;
            SIZE sz;
            SelectObject(dc, g.font_small);
            GetTextExtentPoint32W(dc, lib_mode_title(mode),
                                  (int)wcslen(lib_mode_title(mode)), &sz);
            tw = sz.cx + 28;
            tab_w = tw;
            lib_tabs[mode].left = x;
            lib_tabs[mode].top = y;
            lib_tabs[mode].right = x + tab_w;
            lib_tabs[mode].bottom = y + 30;
            if (mode == g_lib_mode) {
                round_rect(dc, &lib_tabs[mode], 15, C_ACCENT_DIM, C_ACCENT);
            } else {
                round_rect(dc, &lib_tabs[mode], 15, C_PANEL, C_LINE);
            }
            draw_text(dc, lib_mode_title(mode), &lib_tabs[mode], g.font_small, C_TEXT,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            x += tab_w + 8;
        }
        y = lib_tabs[0].bottom + 12;
    }

    /* строка поиска: печатаешь — список сужается */
    {
        RECT sr;
        char line[160];
        sr.left = pad;
        sr.top = y;
        sr.right = client.right - pad;
        sr.bottom = y + 28;
        round_rect(dc, &sr, 8, C_PANEL, C_LINE);
        if (g_lib_filter[0]) {
            snprintf(line, sizeof(line), "Поиск: %s", g_lib_filter);
        } else {
            snprintf(line, sizeof(line), "Поиск: начните вводить название, автора или серию…");
        }
        utf8_to_wide(line, w, 512);
        {
            RECT tr = sr;
            tr.left += 12;
            tr.right -= 12;
            draw_text(dc, w, &tr, g.font_small, g_lib_filter[0] ? C_ACCENT : C_TEXT_DIM,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
        y = sr.bottom + 12;
    }

    /* список */
    lib_rows_top = y;
    {
        int row_h = 74;
        int visible_bottom = client.bottom - 24;
        int idx = 0;
        const char *prev_group = "";
        g_lib_page_rows = (visible_bottom - lib_rows_top) / row_h;
        if (g_lib_page_rows < 1) {
            g_lib_page_rows = 1;
        }
        for (i = g_lib_scroll; i < g_lib_order_count; ++i) {
            const PtLibBook *b = &g.lib.books[g_lib_order[i]];
            const char *group = NULL;

            if (y + row_h > visible_bottom) {
                break;
            }

            /* Заголовок группы в режимах «по авторам» и «по сериям». */
            if (g_lib_mode == PT_LIB_VIEW_MODE_AUTHORS) {
                group = first_author_key(b);
            } else if (g_lib_mode == PT_LIB_VIEW_MODE_SERIES) {
                group = b->series[0] ? b->series : "Без серии";
            }
            if (group && strcmp(group, prev_group) != 0) {
                RECT gr;
                char gname[256];
                gr.left = pad;
                gr.top = y;
                gr.right = client.right - pad;
                gr.bottom = y + 24;
                if (g_lib_mode == PT_LIB_VIEW_MODE_AUTHORS && b->author_count > 0) {
                    pt_author_format(&b->authors[0], g.settings.author_display, gname,
                                     sizeof(gname));
                } else {
                    snprintf(gname, sizeof(gname), "%s", group);
                }
                utf8_to_wide(gname, w, 512);
                draw_text(dc, w, &gr, g.font_ui, C_ACCENT, DT_LEFT | DT_SINGLELINE);
                y = gr.bottom + 2;
                prev_group = group;
                if (y + row_h > visible_bottom) {
                    break;
                }
            }

            {
                RECT row;
                int cover_w = 34;
                int cover_h = 48;
                HBITMAP bmp;
                int bw = 0, bh = 0;

                row.left = pad;
                row.top = y;
                row.right = client.right - pad;
                row.bottom = y + row_h - 6;
                round_rect(dc, &row, 8, C_PANEL, C_PANEL);

                bmp = cover_for(b, cover_w, cover_h, &bw, &bh);
                {
                    RECT cr;
                    cr.left = row.left + 10;
                    cr.top = row.top + 4;
                    if (bmp) {
                        HDC mdc = CreateCompatibleDC(dc);
                        HGDIOBJ old = SelectObject(mdc, bmp);
                        SetStretchBltMode(dc, HALFTONE);
                        StretchBlt(dc, cr.left, cr.top, bw, bh, mdc, 0, 0, bw, bh, SRCCOPY);
                        SelectObject(mdc, old);
                        DeleteDC(mdc);
                    } else {
                        cr.right = cr.left + cover_w;
                        cr.bottom = cr.top + cover_h;
                        round_rect(dc, &cr, 4, C_PANEL_HI, C_PANEL_HI);
                    }
                }

                {
                    RECT tr;
                    tr.left = row.left + cover_w + 26;
                    tr.right = row.right - 12;
                    tr.top = row.top + 6;
                    tr.bottom = tr.top + 22;
                    utf8_to_wide(b->title[0] ? b->title : b->path, w, 512);
                    draw_text(dc, w, &tr, g.font_ui, C_TEXT,
                              DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);

                    book_author_line(b, authbuf, sizeof(authbuf));
                    if (b->series[0]) {
                        char both[320];
                        if (b->series_num > 0) {
                            snprintf(both, sizeof(both), "%s  •  %s #%d", authbuf, b->series,
                                     b->series_num);
                        } else {
                            snprintf(both, sizeof(both), "%s  •  %s", authbuf, b->series);
                        }
                        utf8_to_wide(both, w, 512);
                    } else {
                        utf8_to_wide(authbuf, w, 512);
                    }
                    tr.top = tr.bottom + 2;
                    tr.bottom = tr.top + 20;
                    draw_text(dc, w, &tr, g.font_small, C_TEXT_DIM,
                              DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);

                    {
                        char pctline[64];
                        snprintf(pctline, sizeof(pctline), "%s  %.0f%%",
                                 pt_book_format_label(b->path), progress_of(b->doc_id) * 100.0);
                        utf8_to_wide(pctline, w, 512);
                        tr.top = tr.bottom + 2;
                        tr.bottom = tr.top + 18;
                        draw_text(dc, w, &tr, g.font_small, C_ACCENT,
                                  DT_LEFT | DT_SINGLELINE);
                    }
                }

                lib_row_rects[lib_row_count] = row;
                lib_row_books[lib_row_count] = g_lib_order[i];
                lib_row_count++;
                y += row_h;
                idx++;
            }
        }
        if (lib_row_count == 0) {
            RECT er;
            er.left = pad;
            er.top = y + 20;
            er.right = client.right - pad;
            er.bottom = er.top + 26;
            draw_text(dc,
                      g_lib_filter[0] ? L"Ничего не найдено по запросу" : L"Книги не найдены", &er,
                      g.font_ui, C_TEXT_DIM, DT_LEFT | DT_SINGLELINE);
        }
        (void)idx;
    }

    if (g.toast[0] && GetTickCount() < g.toast_until) {
        RECT tr;
        utf8_to_wide(g.toast, w, 512);
        tr.left = pad;
        tr.right = client.right - pad;
        tr.bottom = client.bottom - 10;
        tr.top = tr.bottom - 20;
        draw_text(dc, w, &tr, g.font_small, C_ACCENT, DT_LEFT | DT_SINGLELINE);
    }
}

/* --- painting: settings ------------------------------------------------ */
static RECT set_font_minus;
static RECT set_font_plus;
static RECT set_folder;
static RECT set_sync;
static RECT set_sync_save;
static RECT set_upd_check;
static RECT set_upd_install;
static RECT set_back;
static HWND g_edit_url;
static HWND g_edit_user;
static HWND g_edit_token;
static HBRUSH g_edit_brush;
static int g_sync_edits_ready;

static void paint_settings(HDC dc, RECT client) {
    RECT rc;
    int pad = 48;
    int y = 28;
    wchar_t w[1024];
    char line[512];

    fill_rect(dc, &client, C_BG);

    rc.left = pad;
    rc.top = y;
    rc.right = client.right - pad;
    rc.bottom = y + 34;
    draw_text(dc, L"Настройки", &rc, g.font_title, C_TEXT, DT_LEFT | DT_SINGLELINE);
    y += 56;

    /* font size */
    {
        RECT row;
        row.left = pad;
        row.top = y;
        row.right = client.right - pad;
        row.bottom = y + 64;
        round_rect(dc, &row, 12, C_PANEL, C_LINE);
        rc = row;
        rc.left += 20;
        rc.right = rc.left + 260;
        draw_text(dc, L"Размер шрифта", &rc, g.font_ui, C_TEXT,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        set_font_minus.left = row.right - 190;
        set_font_minus.top = row.top + 14;
        set_font_minus.right = set_font_minus.left + 40;
        set_font_minus.bottom = row.bottom - 14;
        set_font_plus.left = row.right - 56;
        set_font_plus.top = set_font_minus.top;
        set_font_plus.right = row.right - 16;
        set_font_plus.bottom = set_font_minus.bottom;
        round_rect(dc, &set_font_minus, 8, C_PANEL_HI, C_LINE);
        round_rect(dc, &set_font_plus, 8, C_PANEL_HI, C_LINE);
        draw_text(dc, L"−", &set_font_minus, g.font_ui, C_TEXT,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        draw_text(dc, L"+", &set_font_plus, g.font_ui, C_TEXT,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        snprintf(line, sizeof(line), "%d", g.settings.font_size);
        utf8_to_wide(line, w, 1024);
        rc.left = row.right - 148;
        rc.right = row.right - 64;
        draw_text(dc, w, &rc, g.font_ui, C_ACCENT, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        y = row.bottom + 14;
    }

    /* books folder */
    {
        RECT row;
        row.left = pad;
        row.top = y;
        row.right = client.right - pad;
        row.bottom = y + 76;
        round_rect(dc, &row, 12, C_PANEL, C_LINE);
        rc = row;
        rc.left += 20;
        rc.top += 10;
        rc.right = row.right - 180;
        rc.bottom = rc.top + 22;
        draw_text(dc, L"Папка с книгами", &rc, g.font_ui, C_TEXT, DT_LEFT | DT_SINGLELINE);

        utf8_to_wide(g.settings.books_root, w, 1024);
        rc.top = rc.bottom + 2;
        rc.bottom = rc.top + 22;
        draw_text(dc, w, &rc, g.font_small, C_TEXT_DIM,
                  DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);

        set_folder.left = row.right - 160;
        set_folder.top = row.top + 20;
        set_folder.right = row.right - 20;
        set_folder.bottom = row.bottom - 20;
        round_rect(dc, &set_folder, 8, C_PANEL_HI, C_LINE);
        draw_text(dc, L"Выбрать…", &set_folder, g.font_small, C_TEXT,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        y = row.bottom + 14;
    }

    /* sync */
    {
        RECT row;
        int field_w;
        int fy;
        row.left = pad;
        row.top = y;
        row.right = client.right - pad;
        row.bottom = y + 248;
        round_rect(dc, &row, 12, C_PANEL, C_LINE);
        rc = row;
        rc.left += 20;
        rc.top += 10;
        rc.right = row.right - 20;
        rc.bottom = rc.top + 22;
        draw_text(dc, L"Синхронизация", &rc, g.font_ui, C_TEXT, DT_LEFT | DT_SINGLELINE);

        field_w = row.right - row.left - 40;
        fy = row.top + 40;
        rc.top = fy;
        rc.bottom = fy + 18;
        draw_text(dc, L"Адрес сервера", &rc, g.font_small, C_TEXT_DIM, DT_LEFT | DT_SINGLELINE);
        if (g_edit_url) {
            MoveWindow(g_edit_url, row.left + 20, fy + 20, field_w, 26, TRUE);
        }
        fy += 52;
        rc.top = fy;
        rc.bottom = fy + 18;
        draw_text(dc, L"Пользователь", &rc, g.font_small, C_TEXT_DIM, DT_LEFT | DT_SINGLELINE);
        if (g_edit_user) {
            MoveWindow(g_edit_user, row.left + 20, fy + 20, field_w, 26, TRUE);
        }
        fy += 52;
        rc.top = fy;
        rc.bottom = fy + 18;
        draw_text(dc, L"Токен устройства", &rc, g.font_small, C_TEXT_DIM, DT_LEFT | DT_SINGLELINE);
        if (g_edit_token) {
            MoveWindow(g_edit_token, row.left + 20, fy + 20, field_w, 26, TRUE);
        }

        set_sync_save.left = row.left + 20;
        set_sync_save.top = row.bottom - 44;
        set_sync_save.right = set_sync_save.left + 140;
        set_sync_save.bottom = set_sync_save.top + 30;
        set_sync.left = set_sync_save.right + 12;
        set_sync.top = set_sync_save.top;
        set_sync.right = set_sync.left + 140;
        set_sync.bottom = set_sync_save.bottom;
        round_rect(dc, &set_sync_save, 8, C_ACCENT_DIM, C_ACCENT);
        draw_text(dc, L"Сохранить", &set_sync_save, g.font_small, C_TEXT,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        round_rect(dc, &set_sync, 8, C_PANEL_HI, C_LINE);
        draw_text(dc, L"Проверить", &set_sync, g.font_small, C_TEXT,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        y = row.bottom + 14;
    }

    /* updates */
    {
        RECT row;
        row.left = pad;
        row.top = y;
        row.right = client.right - pad;
        row.bottom = y + 76;
        round_rect(dc, &row, 12, C_PANEL, C_LINE);
        rc = row;
        rc.left += 20;
        rc.top += 10;
        rc.right = row.right - 20;
        rc.bottom = rc.top + 22;
        draw_text(dc, L"Обновления", &rc, g.font_ui, C_TEXT, DT_LEFT | DT_SINGLELINE);

        if (g_upd_busy) {
            snprintf(line, sizeof(line), "Установлена %s · проверяю или скачиваю…", PT_VERSION);
        } else if (g_upd.available) {
            snprintf(line, sizeof(line), "Установлена %s · доступна %s", PT_VERSION, g_upd.latest);
        } else if (g_upd.latest[0]) {
            snprintf(line, sizeof(line), "Установлена %s · последняя на GitHub %s", PT_VERSION,
                     g_upd.latest);
        } else {
            snprintf(line, sizeof(line), "Установлена %s · публичные релизы GitHub", PT_VERSION);
        }
        utf8_to_wide(line, w, 1024);
        rc.top = rc.bottom + 2;
        rc.bottom = rc.top + 22;
        rc.right = row.right - 300;
        draw_text(dc, w, &rc, g.font_small, C_TEXT_DIM, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);

        set_upd_install.left = set_upd_install.top = set_upd_install.right = set_upd_install.bottom = 0;
        set_upd_check.right = row.right - 20;
        set_upd_check.left = set_upd_check.right - 140;
        set_upd_check.top = row.top + 20;
        set_upd_check.bottom = row.bottom - 20;
        round_rect(dc, &set_upd_check, 8, C_PANEL_HI, C_LINE);
        draw_text(dc, L"Проверить", &set_upd_check, g.font_small, C_TEXT,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (g_upd.available) {
            set_upd_install.right = set_upd_check.left - 10;
            set_upd_install.left = set_upd_install.right - 140;
            set_upd_install.top = set_upd_check.top;
            set_upd_install.bottom = set_upd_check.bottom;
            round_rect(dc, &set_upd_install, 8, C_ACCENT_DIM, C_ACCENT);
            draw_text(dc, L"Установить", &set_upd_install, g.font_small, C_TEXT,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        y = row.bottom + 24;
    }

    set_back.left = pad;
    set_back.top = y;
    set_back.right = pad + 160;
    set_back.bottom = y + 36;
    round_rect(dc, &set_back, 8, C_ACCENT_DIM, C_ACCENT);
    draw_text(dc, L"← На главный", &set_back, g.font_ui, C_TEXT,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    if (g.toast[0] && GetTickCount() < g.toast_until) {
        utf8_to_wide(g.toast, w, 1024);
        rc.left = pad + 180;
        rc.right = client.right - pad;
        rc.top = set_back.top;
        rc.bottom = set_back.bottom;
        draw_text(dc, w, &rc, g.font_small, C_ACCENT, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }
}

/* --- window ------------------------------------------------------------ */
static void paint(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    RECT rc;
    HDC mem;
    HBITMAP back;
    HGDIOBJ old;
    GetClientRect(hwnd, &rc);

    /* double buffer: no flicker while resizing */
    mem = CreateCompatibleDC(dc);
    back = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
    old = SelectObject(mem, back);

    switch (g.view) {
    case PT_VIEW_READ:
        paint_reader(mem, rc);
        break;
    case PT_VIEW_SETTINGS:
        paint_settings(mem, rc);
        break;
    case PT_VIEW_LIBRARY:
        paint_library(mem, rc);
        break;
    default:
        paint_home(mem, rc);
        break;
    }

    paint_library_busy(mem, rc);
    BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(back);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);

    if (g.ui_report[0]) {
        write_ui_report(g.ui_report);
    }
}

static int point_in(RECT r, int x, int y) {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

/* Геометрия интерактивных элементов для автоматических тестов:
 * тесты не должны угадывать пиксели. */
static void write_ui_report(const char *path) {
    FILE *f;
    int m;
    if (!path || !path[0]) {
        return;
    }
    f = pt_fopen(path, "wb");
    if (!f) {
        return;
    }
    fprintf(f, "home.settings=%ld,%ld,%ld,%ld\n", (long)btn_settings.left,
            (long)btn_settings.top, (long)btn_settings.right, (long)btn_settings.bottom);
    fprintf(f, "home.library=%ld,%ld,%ld,%ld\n", (long)btn_library.left, (long)btn_library.top,
            (long)btn_library.right, (long)btn_library.bottom);
    fprintf(f, "home.rescan=%ld,%ld,%ld,%ld\n", (long)btn_rescan.left, (long)btn_rescan.top,
            (long)btn_rescan.right, (long)btn_rescan.bottom);
    fprintf(f, "home.last=%ld,%ld,%ld,%ld\n", (long)last_rect.left, (long)last_rect.top,
            (long)last_rect.right, (long)last_rect.bottom);
    for (m = 0; m < PT_LIB_VIEW_MODE_COUNT; ++m) {
        fprintf(f, "library.tab.%s=%ld,%ld,%ld,%ld\n", lib_mode_key(m), (long)lib_tabs[m].left,
                (long)lib_tabs[m].top, (long)lib_tabs[m].right, (long)lib_tabs[m].bottom);
    }
    fprintf(f, "library.back=%ld,%ld,%ld,%ld\n", (long)lib_back.left, (long)lib_back.top,
            (long)lib_back.right, (long)lib_back.bottom);
    for (m = 0; m < lib_row_count; ++m) {
        fprintf(f, "library.row%d=%ld,%ld,%ld,%ld\n", m, (long)lib_row_rects[m].left,
                (long)lib_row_rects[m].top, (long)lib_row_rects[m].right,
                (long)lib_row_rects[m].bottom);
    }
    fprintf(f, "settings.save=%ld,%ld,%ld,%ld\n", (long)set_sync_save.left, (long)set_sync_save.top,
            (long)set_sync_save.right, (long)set_sync_save.bottom);
    fprintf(f, "settings.check=%ld,%ld,%ld,%ld\n", (long)set_sync.left, (long)set_sync.top,
            (long)set_sync.right, (long)set_sync.bottom);
    fprintf(f, "settings.update=%ld,%ld,%ld,%ld\n", (long)set_upd_check.left, (long)set_upd_check.top,
            (long)set_upd_check.right, (long)set_upd_check.bottom);
    fprintf(f, "view=%d\nmode=%d\nbooks=%d\nrows=%d\nlib.busy=%d\n", g.view, g_lib_mode,
            g_lib_order_count, lib_row_count, g_lib_busy);
    fclose(f);
}

static void pick_folder(void) {
    BROWSEINFOW bi;
    LPITEMIDLIST pidl;
    wchar_t wpath[MAX_PATH];
    char path[MAX_PATH];
    memset(&bi, 0, sizeof(bi));
    bi.hwndOwner = g.hwnd;
    bi.lpszTitle = L"Папка с книгами";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_USENEWUI;
    pidl = SHBrowseForFolderW(&bi);
    if (!pidl) {
        return;
    }
    if (!SHGetPathFromIDListW(pidl, wpath)) {
        CoTaskMemFree(pidl);
        return;
    }
    CoTaskMemFree(pidl);
    wide_to_utf8(wpath, path, MAX_PATH);
    strncpy(g.settings.books_root, path, sizeof(g.settings.books_root) - 1);
    save_settings();
    g.view = PT_VIEW_HOME;
    start_library_refresh("Папка обновлена");
}

static void check_sync(void) {
    int rc = pt_sync_health(&g.settings);
    if (rc == 0) {
        toast("Сервер синхронизации отвечает");
    } else if (rc == 1) {
        toast("Синхронизация не настроена");
    } else {
        toast("Сервер недоступен или сертификат не принят");
    }
}

/* Возврат на главный: обновляем «последнюю открытую» и принудительно
 * перерисовываем — иначе остаётся заглушка до F5/рескана. */
static void sync_edits_visible(int show) {
    int cmd = show ? SW_SHOW : SW_HIDE;
    if (g_edit_url) {
        ShowWindow(g_edit_url, cmd);
    }
    if (g_edit_user) {
        ShowWindow(g_edit_user, cmd);
    }
    if (g_edit_token) {
        ShowWindow(g_edit_token, cmd);
    }
}

static void sync_edits_fill(void) {
    wchar_t w[256];
    if (!g_edit_url) {
        return;
    }
    utf8_to_wide(g.settings.sync_url, w, 256);
    SetWindowTextW(g_edit_url, w);
    utf8_to_wide(g.settings.sync_user, w, 256);
    SetWindowTextW(g_edit_user, w);
    utf8_to_wide(g.settings.sync_token, w, 256);
    SetWindowTextW(g_edit_token, w);
    g_sync_edits_ready = 1;
}

static void sync_edits_read(void) {
    wchar_t w[256];
    if (!g_edit_url) {
        return;
    }
    w[0] = 0;
    GetWindowTextW(g_edit_url, w, 256);
    wide_to_utf8(w, g.settings.sync_url, (int)sizeof(g.settings.sync_url));
    w[0] = 0;
    GetWindowTextW(g_edit_user, w, 256);
    wide_to_utf8(w, g.settings.sync_user, (int)sizeof(g.settings.sync_user));
    w[0] = 0;
    GetWindowTextW(g_edit_token, w, 256);
    wide_to_utf8(w, g.settings.sync_token, (int)sizeof(g.settings.sync_token));
}

static int sync_edits_tab(int shift) {
    HWND order[3];
    HWND focus;
    int i;
    int cur = -1;
    if (g.view != PT_VIEW_SETTINGS || !g_edit_url) {
        return 0;
    }
    order[0] = g_edit_url;
    order[1] = g_edit_user;
    order[2] = g_edit_token;
    focus = GetFocus();
    for (i = 0; i < 3; ++i) {
        if (order[i] == focus) {
            cur = i;
            break;
        }
    }
    if (cur < 0) {
        return 0;
    }
    cur = shift ? (cur + 2) % 3 : (cur + 1) % 3;
    SetFocus(order[cur]);
    SendMessageW(order[cur], EM_SETSEL, 0, -1);
    return 1;
}

static void sync_edits_create(HWND hwnd) {
    DWORD style = WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL;
    if (g_edit_url) {
        return;
    }
    if (!g_edit_brush) {
        g_edit_brush = CreateSolidBrush(C_PANEL_HI);
    }
    g_edit_url = CreateWindowExW(0, L"EDIT", L"", style, 0, 0, 100, 24, hwnd, (HMENU)101,
                                 GetModuleHandleW(NULL), NULL);
    g_edit_user = CreateWindowExW(0, L"EDIT", L"", style, 0, 0, 100, 24, hwnd, (HMENU)102,
                                  GetModuleHandleW(NULL), NULL);
    g_edit_token = CreateWindowExW(0, L"EDIT", L"", style | ES_PASSWORD, 0, 0, 100, 24, hwnd,
                                   (HMENU)103, GetModuleHandleW(NULL), NULL);
    SendMessageW(g_edit_url, WM_SETFONT, (WPARAM)g.font_small, TRUE);
    SendMessageW(g_edit_user, WM_SETFONT, (WPARAM)g.font_small, TRUE);
    SendMessageW(g_edit_token, WM_SETFONT, (WPARAM)g.font_small, TRUE);
    sync_edits_visible(0);
}

static void go_home(void) {
    if (g.view == PT_VIEW_READ) {
        push_progress();
    }
    if (g.view == PT_VIEW_LIBRARY) {
        lib_filter_clear();
    }
    sync_edits_visible(0);
    g.last_book = find_by_docid(g.settings.last_book);
    if (g.last_book < 0 && g.cur_book >= 0 && g.cur_book < g.lib.book_count) {
        g.last_book = g.cur_book;
    }
    g.view = PT_VIEW_HOME;
    InvalidateRect(g.hwnd, NULL, TRUE);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE:
        return 0;
    case WM_CTLCOLOREDIT: {
        HDC edc = (HDC)wParam;
        SetTextColor(edc, C_TEXT);
        SetBkColor(edc, C_PANEL_HI);
        return (LRESULT)(g_edit_brush ? g_edit_brush : GetStockObject(BLACK_BRUSH));
    }
    case WM_ERASEBKGND:
        return 1; /* painted in WM_PAINT from a back buffer */
    case WM_SIZE:
        if (g.view == PT_VIEW_READ && g.text) {
            RECT r = reader_rect();
            if (r.right - r.left != g.layout_width || r.bottom - r.top != g.layout_height) {
                layout_text();
            }
        }
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_PAINT:
        if (g.view == PT_VIEW_SETTINGS) {
            if (!g_sync_edits_ready) {
                sync_edits_fill();
            }
            sync_edits_visible(1);
        } else {
            sync_edits_visible(0);
        }
        paint(hwnd);
        return 0;
    case WM_LBUTTONDOWN: {
        int x = GET_X_LPARAM(lParam);
        int y = GET_Y_LPARAM(lParam);
        if (g.view == PT_VIEW_HOME) {
            /* Шапка и кнопки — раньше карточки. Hit-test кнопок первым. */
            RECT header;
            GetClientRect(hwnd, &header);
            header.left = 0;
            header.top = 0;
            header.bottom = btn_settings.bottom + 12;
            if (header.bottom < 80) {
                header.bottom = 80;
            }
            if (point_in(btn_settings, x, y)) {
                if (g_lib_busy) {
                    return 0;
                }
                g_sync_edits_ready = 0;
                g.view = PT_VIEW_SETTINGS;
                InvalidateRect(hwnd, NULL, TRUE);
                return 0;
            }
            if (point_in(btn_library, x, y)) {
                if (g_lib_busy) {
                    return 0;
                }
                build_library_order(g_lib_mode);
                g_lib_scroll = 0;
                g.view = PT_VIEW_LIBRARY;
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            if (point_in(btn_rescan, x, y)) {
                if (!g_lib_busy) {
                    start_library_refresh("Библиотека обновлена");
                }
                return 0;
            }
            if (g_upd.available && point_in(btn_app_update, x, y)) {
                offer_update_install();
                return 0;
            }
            if (point_in(header, x, y)) {
                /* пустое место в шапке книгу не открывает */
                return 0;
            }
            if (hit_last && point_in(last_rect, x, y)) {
                open_book(g.last_book);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            if (point_in(recent_strip_rect, x, y)) {
                int i;
                int cw = 104, gap = 18, pad = 40;
                for (i = 0; i < g.recent_count; ++i) {
                    RECT cr;
                    cr.left = pad + i * (cw + gap);
                    cr.top = recent_strip_rect.top;
                    cr.right = cr.left + cw;
                    cr.bottom = recent_strip_rect.bottom;
                    if (point_in(cr, x, y)) {
                        open_book(g.recent[i]);
                        InvalidateRect(hwnd, NULL, FALSE);
                        return 0;
                    }
                }
            }
        } else if (g.view == PT_VIEW_READ) {
            if (point_in(btn_back, x, y)) {
                go_home();
                return 0;
            }
            if (point_in(btn_prev, x, y)) {
                turn_page(-1);
                return 0;
            }
            if (point_in(btn_next, x, y)) {
                turn_page(+1);
                return 0;
            }
            if (point_in(btn_done, x, y)) {
                mark_finished();
                return 0;
            }
            /* tap left/right half of the page turns */
            {
                RECT r = reader_rect();
                if (y > r.top && y < r.bottom) {
                    if (x < (r.left + r.right) / 2) {
                        turn_page(-1);
                    } else {
                        turn_page(+1);
                    }
                }
            }
        } else if (g.view == PT_VIEW_LIBRARY) {
            int m;
            if (point_in(lib_back, x, y)) {
                go_home();
                return 0;
            }
            for (m = 0; m < PT_LIB_VIEW_MODE_COUNT; ++m) {
                if (point_in(lib_tabs[m], x, y)) {
                    g_lib_mode = m;
                    g_lib_scroll = 0;
                    build_library_order(m);
                    InvalidateRect(hwnd, NULL, FALSE);
                    return 0;
                }
            }
            for (m = 0; m < lib_row_count; ++m) {
                if (point_in(lib_row_rects[m], x, y)) {
                    open_book(lib_row_books[m]);
                    InvalidateRect(hwnd, NULL, FALSE);
                    return 0;
                }
            }
        } else if (g.view == PT_VIEW_SETTINGS) {
            if (point_in(set_font_minus, x, y)) {
                change_font(-PT_FS_STEP);
                return 0;
            }
            if (point_in(set_font_plus, x, y)) {
                change_font(+PT_FS_STEP);
                return 0;
            }
            if (point_in(set_folder, x, y)) {
                pick_folder();
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            if (point_in(set_sync_save, x, y)) {
                sync_edits_read();
                save_settings();
                start_library_refresh("Настройки синхронизации сохранены");
                return 0;
            }
            if (point_in(set_sync, x, y)) {
                sync_edits_read();
                check_sync();
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            if (point_in(set_upd_check, x, y)) {
                start_update_check(0);
                toast("Проверяю обновления…");
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            if (g_upd.available && point_in(set_upd_install, x, y)) {
                offer_update_install();
                return 0;
            }
            if (point_in(set_back, x, y)) {
                go_home();
                return 0;
            }
        }
        return 0;
    }
    case WM_KEYDOWN:
        if (wParam == VK_F5) {
            start_library_refresh("Библиотека обновлена");
            return 0;
        }
        if (wParam == VK_ESCAPE && g.view != PT_VIEW_HOME) {
            if (g.view == PT_VIEW_LIBRARY && g_lib_filter[0]) {
                lib_filter_clear();
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
            go_home();
            return 0;
        }
        if (g.view == PT_VIEW_LIBRARY) {
            switch (wParam) {
            case VK_UP:
                lib_scroll_by(-1);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            case VK_DOWN:
                lib_scroll_by(+1);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            case VK_PRIOR:
                lib_scroll_by(-g_lib_page_rows);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            case VK_NEXT:
                lib_scroll_by(+g_lib_page_rows);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            case VK_HOME:
                g_lib_scroll = 0;
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            case VK_END:
                g_lib_scroll = g_lib_order_count > 0 ? g_lib_order_count - 1 : 0;
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            case VK_BACK:
                lib_filter_backspace();
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            case VK_DELETE:
                lib_filter_clear();
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            default:
                break;
            }
        }
        if (g.view == PT_VIEW_READ) {
            int jump = g.settings.long_press_pages > 0 ? g.settings.long_press_pages : 10;
            int held = (lParam & (1L << 30)) != 0;
            int step = held ? jump : 1;
            switch (wParam) {
            case VK_RIGHT:
            case VK_NEXT:
            case VK_SPACE:
            case VK_DOWN:
                turn_page(+step);
                return 0;
            case VK_LEFT:
            case VK_PRIOR:
            case VK_UP:
                turn_page(-step);
                return 0;
            case VK_HOME:
                g.page = 0;
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            case VK_END:
                g.page = g.page_count > 0 ? g.page_count - 1 : 0;
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            case VK_OEM_PLUS:
            case VK_ADD:
                change_font(+PT_FS_STEP);
                return 0;
            case VK_OEM_MINUS:
            case VK_SUBTRACT:
                change_font(-PT_FS_STEP);
                return 0;
            default:
                break;
            }
        }
        break;
    case WM_MOUSEWHEEL:
        if (g.view == PT_VIEW_LIBRARY) {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            lib_scroll_by(delta > 0 ? -1 : 1);
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        }
        if (g.view == PT_VIEW_READ) {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            int ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if (ctrl) {
                change_font(delta > 0 ? +PT_FS_STEP : -PT_FS_STEP);
            } else {
                turn_page(delta > 0 ? -1 : +1);
            }
            return 0;
        }
        break;
    case WM_CHAR:
        if (g.view == PT_VIEW_LIBRARY) {
            /* Backspace приходит и как KEYDOWN, и как CHAR(8) — обрабатываем один раз. */
            if (wParam == 8 || wParam == 27) {
                return 0;
            }
            if (wParam >= 32) {
                lib_filter_append_wchar((wchar_t)wParam);
                InvalidateRect(hwnd, NULL, FALSE);
                return 0;
            }
        }
        if (g.view == PT_VIEW_READ && wParam == ' ') {
            turn_page(+1);
            return 0;
        }
        break;
    case WM_TIMER:
        if (wParam == 2) {
            if (g_lib_busy) {
                g_lib_busy_frame++;
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;
        }
        if (GetTickCount() > g.toast_until) {
            g.toast[0] = 0;
            KillTimer(hwnd, 1);
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;
    case WM_SETCURSOR:
        if (g_lib_busy) {
            SetCursor(LoadCursor(NULL, IDC_WAIT));
            return TRUE;
        }
        break;
    case WM_PT_LIB_DONE:
        finish_library_refresh((LibRefresh *)lParam);
        return 0;
    case WM_PT_UPD_CHECK: {
        PtUpdateInfo *info = (PtUpdateInfo *)lParam;
        int quiet = (int)wParam;
        g_upd_busy = 0;
        if (info) {
            g_upd = *info;
            free(info);
        }
        if (quiet) {
            if (g_upd.available && strcmp(g_upd_seen, g_upd.latest) != 0) {
                char msg[128];
                strncpy(g_upd_seen, g_upd.latest, sizeof(g_upd_seen) - 1);
                snprintf(msg, sizeof(msg), "Доступна версия %s — Настройки → Обновления",
                         g_upd.latest);
                toast(msg);
            }
        } else if (g_upd.error[0] && !g_upd.latest[0]) {
            toast(g_upd.error);
        } else if (g_upd.available) {
            offer_update_install();
        } else {
            char msg[96];
            snprintf(msg, sizeof(msg), "Обновлений нет — установлена %s", PT_VERSION);
            toast(msg);
        }
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    case WM_PT_UPD_INSTALL: {
        g_upd_busy = 0;
        if (wParam) {
            DestroyWindow(hwnd);
            return 0;
        }
        {
            char *err = (char *)lParam;
            toast(err && err[0] ? err : "не удалось установить обновление");
            free(err);
        }
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    case WM_DESTROY:
        if (g.view == PT_VIEW_READ) {
            push_progress();
        }
        save_settings();
        close_book();
        cover_cache_clear();
        if (g_edit_brush) {
            DeleteObject(g_edit_brush);
            g_edit_brush = NULL;
        }
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE prev, PWSTR cmd, int show) {
    HWND hwnd;
    MSG msg;
    (void)prev;

    {
        int apply_code = 0;
        if (pt_update_apply_if_requested(&apply_code)) {
            return apply_code;
        }
    }

    /* Иначе на масштабе 125%/150% координаты клика разъезжаются с кнопками. */
    SetProcessDPIAware();

    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    OleInitialize(NULL);

    memset(&g, 0, sizeof(g));
    g.last_book = -1;
    g.cur_book = -1;

    if (pt_settings_default_path(g.conf_path, sizeof(g.conf_path)) != 0) {
        strncpy(g.conf_path, "ptreader.conf", sizeof(g.conf_path) - 1);
    }
    {
        const char *slash = strrchr(g.conf_path, '\\');
        if (!slash) {
            slash = strrchr(g.conf_path, '/');
        }
        if (slash) {
            size_t n = (size_t)(slash - g.conf_path);
            if (n < sizeof(g.base_dir)) {
                memcpy(g.base_dir, g.conf_path, n);
                g.base_dir[n] = '\0';
            }
        }
    }
    pt_settings_defaults(&g.settings);
    (void)pt_settings_load(&g.settings, g.conf_path);
    strncpy(g.settings.device_name, "windows", sizeof(g.settings.device_name) - 1);
    {
        char root[PT_SET_PATH_MAX];
        if (pt_settings_resolve(g.base_dir, g.settings.books_root, root, sizeof(root)) == 0) {
            strncpy(g.settings.books_root, root, sizeof(g.settings.books_root) - 1);
        }
    }
    {
        wchar_t wroot[MAX_PATH];
        char root[MAX_PATH];
        if (GetEnvironmentVariableW(L"PTREADER_BOOKS", wroot, MAX_PATH) > 0) {
            wide_to_utf8(wroot, root, MAX_PATH);
            strncpy(g.settings.books_root, root, sizeof(g.settings.books_root) - 1);
        }
    }

    make_fonts();
    rescan();

    /* headless diagnostics (used by the test suite) */
    {
        const wchar_t *sflag = wcsstr(cmd ? cmd : L"", L"--sync-check");
        const wchar_t *rflag = wcsstr(cmd ? cmd : L"", L"--scan-report");
        const wchar_t *uflag = wcsstr(cmd ? cmd : L"", L"--ui-report");
        const wchar_t *cflag = wcsstr(cmd ? cmd : L"", L"--update-check");
        if (cflag) {
            const wchar_t *p = cflag + 14;
            wchar_t wpath[MAX_PATH] = L"";
            char report[MAX_PATH] = "";
            PtUpdateInfo info;
            FILE *rf;
            while (*p == L' ' || *p == L'\t') {
                ++p;
            }
            if (*p == L'=') {
                ++p;
            }
            while (*p == L' ' || *p == L'\t') {
                ++p;
            }
            if (*p == L'"') {
                ++p;
                wcsncpy(wpath, p, MAX_PATH - 1);
                {
                    wchar_t *q = wcschr(wpath, L'"');
                    if (q) {
                        *q = L'\0';
                    }
                }
            } else {
                size_t k = 0;
                while (p[k] && p[k] != L' ' && p[k] != L'\t' && k + 1 < MAX_PATH) {
                    wpath[k] = p[k];
                    k++;
                }
                wpath[k] = L'\0';
            }
            wide_to_utf8(wpath, report, MAX_PATH);
            memset(&info, 0, sizeof(info));
            (void)pt_update_check(&info);
            rf = report[0] ? pt_fopen(report, "wb") : NULL;
            if (rf) {
                fprintf(rf, "current=%s\nlatest=%s\navailable=%d\nasset=%s\nerror=%s\n",
                        info.current, info.latest, info.available, info.asset_name, info.error);
                fclose(rf);
            }
            OleUninitialize();
            return info.error[0] && !info.latest[0] ? 2 : 0;
        }
        if (uflag) {
            /* режим с отчётом о геометрии: приложение остаётся обычным, но
             * после каждой отрисовки пишет координаты элементов */
            const wchar_t *p = uflag + 11;
            wchar_t wpath[MAX_PATH] = L"";
            while (*p == L' ' || *p == L'\t') {
                ++p;
            }
            if (*p == L'=') {
                ++p;
            }
            while (*p == L' ' || *p == L'\t') {
                ++p;
            }
            if (*p == L'"') {
                ++p;
                wcsncpy(wpath, p, MAX_PATH - 1);
                {
                    wchar_t *q = wcschr(wpath, L'"');
                    if (q) {
                        *q = L'\0';
                    }
                }
            } else {
                size_t k = 0;
                while (p[k] && p[k] != L' ' && p[k] != L'\t' && k + 1 < MAX_PATH) {
                    wpath[k] = p[k];
                    k++;
                }
                wpath[k] = L'\0';
            }
            wide_to_utf8(wpath, g.ui_report, MAX_PATH);
        }
        if (sflag || rflag) {
            const wchar_t *p = sflag ? sflag + 12 : rflag + 13;
            wchar_t wpath[MAX_PATH] = L"";
            char report[MAX_PATH] = "";
            while (*p == L' ' || *p == L'\t') {
                ++p;
            }
            if (*p == L'=') {
                ++p;
            }
            while (*p == L' ' || *p == L'\t') {
                ++p;
            }
            if (*p == L'"') {
                ++p;
                wcsncpy(wpath, p, MAX_PATH - 1);
                {
                    wchar_t *q = wcschr(wpath, L'"');
                    if (q) {
                        *q = L'\0';
                    }
                }
            } else {
                size_t k = 0;
                while (p[k] && p[k] != L' ' && p[k] != L'\t' && k + 1 < MAX_PATH) {
                    wpath[k] = p[k];
                    k++;
                }
                wpath[k] = L'\0';
            }
            wide_to_utf8(wpath, report, MAX_PATH);
            if (sflag) {
                extern int pt_sync_health(const PtSettings *);
                int rc = pt_sync_health(&g.settings);
                FILE *rf = report[0] ? pt_fopen(report, "wb") : NULL;
                if (rf) {
                    fprintf(rf, "url=%s\nresult=%d\n", g.settings.sync_url, rc);
                    fclose(rf);
                }
                OleUninitialize();
                return rc == 0 ? 0 : 2;
            }
            {
                FILE *rf = report[0] ? pt_fopen(report, "wb") : NULL;
                if (rf) {
                    int i;
                    fprintf(rf, "root=%s\ncount=%d\nerror=%d\ndirs=%d\n", g.settings.books_root,
                            g.lib.book_count, g.lib.last_error, g.lib.dirs_visited);
                    for (i = 0; i < g.lib.book_count && i < 10; ++i) {
                        const PtLibBook *b = &g.lib.books[i];
                        char line[512] = "";
                        int a;
                        for (a = 0; a < b->author_count; ++a) {
                            char one[PT_AUTHOR_MAX];
                            if (a) {
                                strncat(line, "; ", sizeof(line) - strlen(line) - 1);
                            }
                            if (pt_author_format(&b->authors[a], g.settings.author_display, one,
                                                 sizeof(one)) > 0) {
                                strncat(line, one, sizeof(line) - strlen(line) - 1);
                            }
                        }
                        fprintf(rf, "book%d=%s|authors=%d|%s|series=%s|num=%d\n", i, b->title,
                                b->author_count, line, b->series[0] ? b->series : "",
                                b->series_num);
                    }
                    /* --layout-dump: печатает первые строки первой книги с
                     * реальными границами, чтобы видеть, где рвётся текст. */
                    {
                        const wchar_t *dump = wcsstr(cmd ? cmd : L"", L"--layout-dump");
                        if (dump && g.lib.book_count > 0) {
                            char *text = NULL;
                            size_t tlen = 0;
                            if (pt_fb2_extract_text_file(g.lib.books[0].path, &text, &tlen) == 0) {
                                size_t *lo = (size_t *)malloc(sizeof(size_t) * PT_MAX_LINES);
                                int lc = pt_layout_lines(text, tlen, 900, NULL, NULL, lo,
                                                         PT_MAX_LINES);
                                int k;
                                int blank = 0;
                                fprintf(rf, "lines=%d\n", lc);
                                for (k = 0; k < lc; ++k) {
                                    size_t a = lo[k];
                                    size_t b = lo[k + 1];
                                    if (b > tlen) {
                                        b = tlen;
                                    }
                                    while (a < b && (text[a] == ' ' || text[a] == '\\t')) {
                                        a++;
                                    }
                                    while (b > a && (text[b - 1] == ' ' || text[b - 1] == '\\t')) {
                                        b--;
                                    }
                                    if (b == a) {
                                        blank++;
                                    }
                                }
                                fprintf(rf, "blank_lines=%d\n", blank);
                                free(lo);
                                free(text);
                            }
                        }
                    }
                    fclose(rf);
                }
                OleUninitialize();
                return g.lib.book_count > 0 ? 0 : 2;
            }
        }
    }

    WNDCLASSEXW wcx;
    memset(&wcx, 0, sizeof(wcx));
    wcx.cbSize = sizeof(wcx);
    wcx.lpfnWndProc = WndProc;
    wcx.hInstance = hi;
    wcx.lpszClassName = L"PtReaderWin";
    wcx.hCursor = LoadCursor(NULL, IDC_ARROW);
    wcx.hbrBackground = NULL;
    wcx.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(IDI_APPICON));
    wcx.hIconSm = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON,
                                    GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    if (!wcx.hIcon) {
        wcx.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    }
    RegisterClassExW(&wcx);

    hwnd = CreateWindowExW(0, L"PtReaderWin", L"ptreader", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                           CW_USEDEFAULT, CW_USEDEFAULT, 1100, 800, NULL, NULL, hi, NULL);
    g.hwnd = hwnd;
    sync_edits_create(hwnd);
    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);
    if (!g.ui_report[0]) {
        start_update_check(1);
    }

    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        /* Фокус в EDIT: Tab не всплывает в WndProc, пока его не перехватить здесь. */
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_TAB &&
            sync_edits_tab((GetKeyState(VK_SHIFT) & 0x8000) != 0)) {
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    OleUninitialize();
    return (int)msg.wParam;
}
