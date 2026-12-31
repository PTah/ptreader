/*
 * ptreader PocketBook — библиотека + чтение через InkView.
 * С SDK: -DHAVE_INKVIEW и inkview.h из toolchain.
 * Без SDK (host): -DPT_HOST=1 и inkview_stub.h.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "pt_author.h"
#include "pt_fb2_text.h"
#include "pt_gestures.h"
#include "pt_library.h"
#include "pt_pager.h"
#include "pt_progress.h"
#include "pt_settings.h"
#include "pt_sync_client.h"

#define PT_FS_MIN 12
#define PT_FS_MAX 72
#define PT_FS_STEP 2
#define PT_LONG_PRESS_MS 450

#if defined(HAVE_INKVIEW) && !defined(PT_HOST)
#include "inkview.h"
#define PT_KEY_OK IV_KEY_OK
#define PT_KEY_UP IV_KEY_UP
#define PT_KEY_DOWN IV_KEY_DOWN
#define PT_KEY_LEFT IV_KEY_LEFT
#define PT_KEY_RIGHT IV_KEY_RIGHT
#define PT_KEY_PREV IV_KEY_PREV
#define PT_KEY_NEXT IV_KEY_NEXT
#define PT_KEY_BACK IV_KEY_BACK
#define PT_HAS_FRONTLIGHT 1
#define PT_HAS_MULTITOUCH 1
#else
#include "inkview_stub.h"
#define PT_KEY_OK KEY_OK
#define PT_KEY_UP KEY_UP
#define PT_KEY_DOWN KEY_DOWN
#define PT_KEY_LEFT KEY_LEFT
#define PT_KEY_RIGHT KEY_RIGHT
#define PT_KEY_PREV KEY_PREV
#define PT_KEY_NEXT KEY_NEXT
#define PT_KEY_BACK KEY_BACK
#define PT_HAS_FRONTLIGHT 0
#define PT_HAS_MULTITOUCH 0
#endif

typedef struct {
    PtSettings settings;
    PtLibrary lib;
    int indices[PT_LIB_BOOKS_MAX];
    int index_count;
    int cursor;
    int scroll;
    char *text;
    size_t text_len;
    PtPager pager;
    int mode; /* 0 lib, 1 read */
    PtGestureConfig gestures;
    PtPinchState pinch;
    int ptr_down;
    int ptr_x0, ptr_y0;
    long ptr_down_at;
    char conf_path[PT_SET_PATH_MAX];
    char hint[128];
    int brightness;
    char search[96]; /* фильтр библиотеки; LEFT → экранная клавиатура */
} PbApp;

static PbApp g;

static void draw_library(void);
static void set_hint(const char *msg);

/* Wall-clock milliseconds: portable, no extra headers on device. */
static long now_ms(void) {
    return (long)clock() * 1000L / (long)(CLOCKS_PER_SEC ? CLOCKS_PER_SEC : 1);
}

static void save_settings(void) {
    if (g.conf_path[0]) {
        (void)pt_settings_save(&g.settings, g.conf_path);
    }
}

static void set_hint(const char *msg) {
    snprintf(g.hint, sizeof(g.hint), "%s", msg ? msg : "");
}

#if PT_HAS_FRONTLIGHT
static void brightness_load(void) {
    int v = GetFrontlightState();
    g.brightness = (v < 0) ? 50 : v;
    if (g.brightness < 0) {
        g.brightness = 0;
    }
    if (g.brightness > 100) {
        g.brightness = 100;
    }
}

static void brightness_apply(int value) {
    if (value < 0) {
        value = 0;
    }
    if (value > 100) {
        value = 100;
    }
    g.brightness = value;
    SetFrontlightState(value);
}
#else
static void brightness_load(void) {
    g.brightness = 50;
}
static void brightness_apply(int value) {
    if (value < 0) {
        value = 0;
    }
    if (value > 100) {
        value = 100;
    }
    g.brightness = value;
}
#endif

static int page_budget(void) {
    return pt_pager_budget_for(g.settings.font_size, ScreenWidth(), ScreenHeight());
}

static void push_progress(void) {
    PtProgress prog;
    const PtLibBook *b;
    if (g.mode != 1 || g.cursor < 0 || g.cursor >= g.index_count) {
        return;
    }
    b = &g.lib.books[g.indices[g.cursor]];
    memset(&prog, 0, sizeof(prog));
    strncpy(prog.document_id, b->doc_id, sizeof(prog.document_id) - 1);
    snprintf(prog.progress, sizeof(prog.progress), "page:%d", g.pager.page);
    strncpy(prog.device, g.settings.device_name, sizeof(prog.device) - 1);
    strncpy(prog.device_id, "pocketbook", sizeof(prog.device_id) - 1);
    prog.percentage = pt_pager_percentage(&g.pager);
    prog.updated_at = (long long)time(NULL);
    (void)pt_sync_push(&g.settings, &prog);
}

static int utf8_contains_ci(const char *hay, const char *needle) {
    /* Простое сравнение без локали: ищем подстроку как есть и в lower ASCII. */
    char hbuf[512];
    char nbuf[128];
    size_t i;
    if (!needle || !needle[0]) {
        return 1;
    }
    if (!hay) {
        return 0;
    }
    for (i = 0; hay[i] && i + 1 < sizeof(hbuf); ++i) {
        char c = hay[i];
        if (c >= 'A' && c <= 'Z') {
            c = (char)(c - 'A' + 'a');
        }
        hbuf[i] = c;
    }
    hbuf[i] = '\0';
    for (i = 0; needle[i] && i + 1 < sizeof(nbuf); ++i) {
        char c = needle[i];
        if (c >= 'A' && c <= 'Z') {
            c = (char)(c - 'A' + 'a');
        }
        nbuf[i] = c;
    }
    nbuf[i] = '\0';
    return strstr(hbuf, nbuf) != NULL || strstr(hay, needle) != NULL;
}

static int book_matches_search(const PtLibBook *b) {
    char authors[200] = "";
    int a;
    if (!g.search[0]) {
        return 1;
    }
    if (utf8_contains_ci(b->title, g.search) || utf8_contains_ci(b->series, g.search)) {
        return 1;
    }
    for (a = 0; a < b->author_count; ++a) {
        char one[PT_AUTHOR_MAX];
        if (a) {
            strncat(authors, "; ", sizeof(authors) - strlen(authors) - 1);
        }
        pt_author_format(&b->authors[a], g.settings.author_display, one, sizeof(one));
        strncat(authors, one, sizeof(authors) - strlen(authors) - 1);
    }
    return utf8_contains_ci(authors, g.search);
}

static void rebuild_library_indices(void) {
    int i;
    g.index_count = 0;
    for (i = 0; i < g.lib.book_count && g.index_count < PT_LIB_BOOKS_MAX; ++i) {
        if (book_matches_search(&g.lib.books[i])) {
            g.indices[g.index_count++] = i;
        }
    }
    if (g.cursor >= g.index_count) {
        g.cursor = g.index_count > 0 ? g.index_count - 1 : 0;
    }
    if (g.cursor < 0) {
        g.cursor = 0;
    }
    g.scroll = 0;
}

static void on_search_done(char *text) {
    if (text) {
        strncpy(g.search, text, sizeof(g.search) - 1);
        g.search[sizeof(g.search) - 1] = '\0';
    } else {
        g.search[0] = '\0';
    }
    rebuild_library_indices();
    set_hint(g.search[0] ? "Поиск активен · Back очищает" : "← поиск");
    draw_library();
}

static void open_library_search(void) {
    OpenKeyboard("Поиск книг", g.search, (int)sizeof(g.search) - 1, KBD_NORMAL, on_search_done);
}

static void draw_library(void) {
    int y = 60;
    int row_h = 42;
    int i, visible;
    char hdr[256];
    ClearScreen();
    SetFont(OpenFont("LiberationSans", 28, 1), BLACK);
    DrawString(40, 20, "ptreader");
    if (g.search[0]) {
        snprintf(hdr, sizeof(hdr), "Найдено: %d/%d  «%s»", g.index_count, g.lib.book_count,
                 g.search);
    } else {
        snprintf(hdr, sizeof(hdr), "Книг: %d  шрифт %d  свет %d%%  · ← поиск", g.lib.book_count,
                 g.settings.font_size, g.brightness);
    }
    SetFont(OpenFont("LiberationSans", 20, 0), BLACK);
    DrawString(40, 52, hdr);

    if (g.index_count == 0) {
        const char *err = "Книги не найдены";
        char line[400];
        switch (g.lib.last_error) {
        case PT_LIB_ERR_NO_ROOT:
            err = "books_root не задан";
            break;
        case PT_LIB_ERR_NOT_FOUND:
            err = "Каталог книг не найден";
            break;
        case PT_LIB_ERR_DENIED:
            err = "Нет доступа к каталогу книг";
            break;
        case PT_LIB_ERR_EMPTY:
            err = "В каталоге нет FB2";
            break;
        default:
            break;
        }
        SetFont(OpenFont("LiberationSans", 24, 0), BLACK);
        DrawString(40, 120, err);
        snprintf(line, sizeof(line), "Путь: %s", g.settings.books_root);
        SetFont(OpenFont("LiberationSans", 20, 0), BLACK);
        DrawString(40, 160, line);
        DrawString(40, 200, "Исправьте books_root в ptreader.conf");
    }

    visible = (ScreenHeight() - 120) / row_h;
    if (g.cursor < g.scroll) {
        g.scroll = g.cursor;
    }
    if (g.cursor >= g.scroll + visible) {
        g.scroll = g.cursor - visible + 1;
    }
    if (g.scroll < 0) {
        g.scroll = 0;
    }
    for (i = g.scroll; i < g.index_count && i < g.scroll + visible; ++i) {
        const PtLibBook *b = &g.lib.books[g.indices[i]];
        char line[400];
        char authors[200] = "";
        int a;
        for (a = 0; a < b->author_count; ++a) {
            char one[PT_AUTHOR_MAX];
            if (a) {
                strncat(authors, "; ", sizeof(authors) - strlen(authors) - 1);
            }
            pt_author_format(&b->authors[a], g.settings.author_display, one, sizeof(one));
            strncat(authors, one, sizeof(authors) - strlen(authors) - 1);
        }
        snprintf(line, sizeof(line), "%s%s — %s", (i == g.cursor) ? "> " : "  ",
                 authors[0] ? authors : "?", b->title);
        if (i == g.cursor) {
            FillArea(20, y + (i - g.scroll) * row_h - 4, ScreenWidth() - 40, row_h, BLACK);
            SetFont(OpenFont("LiberationSans", 24, 0), WHITE);
        } else {
            SetFont(OpenFont("LiberationSans", 24, 0), BLACK);
        }
        DrawString(40, y + (i - g.scroll) * row_h, line);
    }
    if (g.hint[0]) {
        SetFont(OpenFont("LiberationSans", 18, 0), BLACK);
        DrawString(40, ScreenHeight() - 30, g.hint);
    }
    FullUpdate();
}

static void draw_reader(void) {
    const char *ptr = NULL;
    size_t len = 0;
    char st[160];
    size_t copy;
    int y = 40;
    char *page;
    char *line;
    ClearScreen();
    if (pt_pager_current(&g.pager, &ptr, &len) != 0) {
        DrawString(40, 80, "(пусто)");
        FullUpdate();
        return;
    }
    page = (char *)malloc(len + 1);
    if (!page) {
        FullUpdate();
        return;
    }
    copy = len;
    memcpy(page, ptr, copy);
    page[copy] = '\0';

    SetFont(OpenFont("LiberationSans", g.settings.font_size, 0), BLACK);
    line = page;
    while (line && *line && y < ScreenHeight() - 60) {
        char *nl = strchr(line, '\n');
        char tmp[512];
        size_t n;
        if (nl) {
            n = (size_t)(nl - line);
            if (n >= sizeof(tmp)) {
                n = sizeof(tmp) - 1;
            }
            memcpy(tmp, line, n);
            tmp[n] = '\0';
            line = nl + 1;
        } else {
            strncpy(tmp, line, sizeof(tmp) - 1);
            tmp[sizeof(tmp) - 1] = '\0';
            line = NULL;
        }
        DrawString(40, y, tmp);
        y += g.settings.font_size + 8;
    }
    free(page);
    snprintf(st, sizeof(st), "%d/%d  %.0f%%  шрифт %d  свет %d%%", g.pager.page + 1,
             g.pager.page_count, pt_pager_percentage(&g.pager) * 100.0, g.settings.font_size,
             g.brightness);
    SetFont(OpenFont("LiberationSans", 18, 0), BLACK);
    DrawString(40, ScreenHeight() - 40, st);
    FullUpdate();
}

static void redraw(void) {
    if (g.mode == 1) {
        draw_reader();
    } else {
        draw_library();
    }
}

static void open_cursor(void) {
    const PtLibBook *b;
    char *text = NULL;
    size_t tlen = 0;
    PtProgress remote;
    if (g.cursor < 0 || g.cursor >= g.index_count) {
        return;
    }
    b = &g.lib.books[g.indices[g.cursor]];
    free(g.text);
    g.text = NULL;
    if (pt_fb2_extract_text_file(b->path, &text, &tlen) != 0) {
        Message(ICON_ERROR, "Ошибка", "Не удалось открыть книгу", 3000);
        return;
    }
    g.text = text;
    g.text_len = tlen;
    pt_pager_init(&g.pager, g.text, g.text_len, page_budget());
    memset(&remote, 0, sizeof(remote));
    if (pt_sync_pull(&g.settings, b->doc_id, &remote) == 0) {
        int page = (int)(remote.percentage *
                             (double)(g.pager.page_count > 1 ? g.pager.page_count - 1 : 0) +
                         0.5);
        pt_pager_goto(&g.pager, page);
    }
    g.mode = 1;
    set_hint("");
    draw_reader();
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
    if (g.settings.font_size != before) {
        if (g.text && g.text_len) {
            pt_pager_reflow(&g.pager, page_budget());
        }
        save_settings();
        push_progress();
    }
    redraw();
}

static void change_brightness(int delta) {
    brightness_apply(g.brightness + delta);
    redraw();
}

static void handle_gesture(PtGestureAction act) {
    switch (act) {
    case PT_GESTURE_PAGE_FORWARD:
        pt_pager_delta(&g.pager, +1);
        draw_reader();
        push_progress();
        break;
    case PT_GESTURE_PAGE_BACK:
        pt_pager_delta(&g.pager, -1);
        draw_reader();
        push_progress();
        break;
    case PT_GESTURE_FONT_UP:
        change_font(+PT_FS_STEP);
        break;
    case PT_GESTURE_FONT_DOWN:
        change_font(-PT_FS_STEP);
        break;
    case PT_GESTURE_BRIGHTNESS_UP:
        change_brightness(+g.settings.brightness_step);
        break;
    case PT_GESTURE_BRIGHTNESS_DOWN:
        change_brightness(-g.settings.brightness_step);
        break;
    case PT_GESTURE_WARMTH_UP:
    case PT_GESTURE_WARMTH_DOWN:
#if PT_HAS_FRONTLIGHT
    {
        int color = GetFrontlightColor();
        int step = g.settings.brightness_step;
        if (act == PT_GESTURE_WARMTH_UP) {
            color += step;
        } else {
            color -= step;
        }
        if (color < 0) {
            color = 0;
        }
        if (color > 100) {
            color = 100;
        }
        SetFrontlightColor(color);
    }
#endif
        redraw();
        break;
    default:
        break;
    }
}

/* Long press on a page-turn key: jump by long_press_pages. */
static int page_jump(int direction) {
    int n = g.settings.long_press_pages > 0 ? g.settings.long_press_pages : 10;
    pt_pager_delta(&g.pager, direction * n);
    draw_reader();
    push_progress();
    return n;
}

static void lib_move(int delta) {
    int next = g.cursor + delta;
    if (g.index_count <= 0) {
        return;
    }
    if (next < 0) {
        next = 0;
    }
    if (next >= g.index_count) {
        next = g.index_count - 1;
    }
    if (next == g.cursor) {
        return;
    }
    g.cursor = next;
    draw_library();
}

static int main_handler(int type, int par1, int par2) {
    if (type == EVT_INIT) {
        pt_settings_defaults(&g.settings);
        (void)pt_settings_default_path(g.conf_path, sizeof(g.conf_path));
        (void)pt_settings_load(&g.settings, g.conf_path);
        {
            char root[PT_SET_PATH_MAX];
            char base[PT_SET_PATH_MAX];
            base[0] = '\0';
            {
                const char *slash = strrchr(g.conf_path, '/');
#ifdef _WIN32
                const char *bslash = strrchr(g.conf_path, '\\');
                if (bslash && (!slash || bslash > slash)) {
                    slash = bslash;
                }
#endif
                if (slash) {
                    size_t n = (size_t)(slash - g.conf_path);
                    if (n < sizeof(base)) {
                        memcpy(base, g.conf_path, n);
                        base[n] = '\0';
                    }
                }
            }
            if (pt_settings_resolve(base, g.settings.books_root, root, sizeof(root)) == 0) {
                strncpy(g.settings.books_root, root, sizeof(g.settings.books_root) - 1);
            }
        }
        strncpy(g.settings.device_name, "pocketbook", sizeof(g.settings.device_name) - 1);
        brightness_load();
        pt_library_init(&g.lib, g.settings.books_root);
        g.lib.author_display = g.settings.author_display;
        (void)pt_library_scan(&g.lib);
        if (pt_sync_health(&g.settings) == 0 && pt_sync_library(&g.settings, g.settings.books_root) == 0) {
            pt_library_init(&g.lib, g.settings.books_root);
            g.lib.author_display = g.settings.author_display;
            (void)pt_library_scan(&g.lib);
        }
        g.search[0] = '\0';
        rebuild_library_indices();
        g.cursor = 0;
        g.mode = 0;
        set_hint("↑↓ листание · ← поиск · OK открыть");
        pt_gesture_config_defaults(&g.gestures, ScreenWidth(), ScreenHeight());
        draw_library();
    } else if (type == EVT_SHOW) {
        redraw();
    } else if (type == EVT_KEYPRESS) {
        int is_next = (par1 == PT_KEY_NEXT || par1 == PT_KEY_DOWN || par1 == PT_KEY_RIGHT);
        int is_prev = (par1 == PT_KEY_PREV || par1 == PT_KEY_UP || par1 == PT_KEY_LEFT);
        if (g.mode == 0) {
            int page = (ScreenHeight() - 120) / 42;
            if (page < 1) {
                page = 1;
            }
            if (par1 == PT_KEY_DOWN) {
                lib_move(+1);
            } else if (par1 == PT_KEY_UP) {
                lib_move(-1);
            } else if (par1 == PT_KEY_NEXT) {
                lib_move(+page);
            } else if (par1 == PT_KEY_PREV) {
                lib_move(-page);
            } else if (par1 == PT_KEY_LEFT) {
                open_library_search();
            } else if (par1 == PT_KEY_OK || par1 == PT_KEY_RIGHT) {
                open_cursor();
            } else if (par1 == PT_KEY_BACK) {
                if (g.search[0]) {
                    g.search[0] = '\0';
                    rebuild_library_indices();
                    set_hint("↑↓ листание · ← поиск · OK открыть");
                    draw_library();
                } else {
                    CloseApp();
                }
            }
        } else {
            if (is_next) {
                handle_gesture(PT_GESTURE_PAGE_FORWARD);
            } else if (is_prev) {
                handle_gesture(PT_GESTURE_PAGE_BACK);
            } else if (par1 == PT_KEY_BACK) {
                push_progress();
                g.mode = 0;
                draw_library();
            }
        }
    } else if (type == EVT_KEYREPEAT) {
        /* Firmware repeats the key while held: count as long press. */
        if (g.mode == 1) {
            if (par1 == PT_KEY_NEXT || par1 == PT_KEY_DOWN) {
                page_jump(+1);
            } else if (par1 == PT_KEY_PREV || par1 == PT_KEY_UP) {
                page_jump(-1);
            }
        }
    } else if (type == EVT_POINTERDOWN) {
        g.ptr_down = 1;
        g.ptr_x0 = par1;
        g.ptr_y0 = par2;
        g.ptr_down_at = now_ms();
    } else if (type == EVT_POINTERMOVE) {
        /* Два пальца: щипок меняет размер шрифта. InkView отдаёт вторую точку
         * через мультитач-контейнер; если её нет — жест игнорируется. */
#if PT_HAS_MULTITOUCH
        if (g.mode == 1) {
            unsigned int count = GetTouchContainerLength(0);
            if (count > 0) {
                iv_mtinfo_section *sec = GetLastTouchSection(0);
                if (sec && (*sec)[0].active && (*sec)[1].active) {
                    PtGestureAction a =
                        pt_pinch_feed(&g.pinch, (*sec)[0].x, (*sec)[0].y, (*sec)[1].x, (*sec)[1].y);
                    if (a != PT_GESTURE_NONE) {
                        handle_gesture(a);
                    }
                    g.ptr_down = 0; /* одиночный тап/свайп не должен сработать */
                }
            }
        }
#endif
    } else if (type == EVT_POINTERUP && g.ptr_down) {
        int dx = par1 - g.ptr_x0;
        int dy = par2 - g.ptr_y0;
        long held = now_ms() - g.ptr_down_at;
        g.ptr_down = 0;
        pt_pinch_reset(&g.pinch);
        if (g.mode == 1) {
            PtGestureAction a = pt_gesture_tap(&g.gestures, par1, par2);
            if (a == PT_GESTURE_NONE) {
                a = pt_gesture_side_swipe(&g.gestures, g.ptr_x0, g.ptr_y0, dy);
            }
            if (a == PT_GESTURE_NONE && abs(dx) > 80) {
                a = dx < 0 ? PT_GESTURE_PAGE_FORWARD : PT_GESTURE_PAGE_BACK;
            }
            if (a == PT_GESTURE_NONE && held >= PT_LONG_PRESS_MS && abs(dx) < 40 && abs(dy) < 40) {
                /* Long tap: centre = toggle a quick font step, edges = page jump */
                int mid = ScreenWidth() / 2;
                if (par1 > mid) {
                    page_jump(+1);
                } else {
                    page_jump(-1);
                }
                return 0;
            }
            handle_gesture(a);
        } else if (abs(dx) < 20 && abs(dy) < 20) {
            int row_h = 42;
            int y0 = 60;
            int row = (par2 - y0) / row_h + g.scroll;
            if (row >= 0 && row < g.index_count) {
                g.cursor = row;
                open_cursor();
            }
        }
    } else if (type == EVT_EXIT) {
        push_progress();
        save_settings();
        free(g.text);
        g.text = NULL;
    }
    return 0;
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    memset(&g, 0, sizeof(g));
    InkViewMain(main_handler);
    return 0;
}
