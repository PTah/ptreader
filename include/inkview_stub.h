/* Minimal InkView API stub for host builds of PocketBook UI without SDK. */
#ifndef INKVIEW_STUB_H
#define INKVIEW_STUB_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EVT_INIT 1
#define EVT_EXIT 2
#define EVT_SHOW 3
#define EVT_KEYPRESS 4
#define EVT_KEYRELEASE 5
#define EVT_POINTERDOWN 6
#define EVT_POINTERUP 7
#define EVT_POINTERMOVE 8
#define EVT_KEYREPEAT 9

#define KEY_LEFT 0x25
#define KEY_RIGHT 0x27
#define KEY_UP 0x26
#define KEY_DOWN 0x28
#define KEY_OK 0x0d
#define KEY_BACK 0x1b
#define KEY_PREV 0x21
#define KEY_NEXT 0x22

#define BLACK 0x000000
#define WHITE 0xffffff

typedef int (*iv_handler)(int type, int par1, int par2);

typedef struct {
    int dummy;
} ifont;

static int g_iv_w = 1404;
static int g_iv_h = 1872;
static char g_iv_screen[64 * 1024];
static size_t g_iv_screen_len;
static ifont g_iv_font;

static inline int ScreenWidth(void) { return g_iv_w; }
static inline int ScreenHeight(void) { return g_iv_h; }
static inline void ClearScreen(void) {
    g_iv_screen_len = 0;
    g_iv_screen[0] = '\0';
}
static inline void FullUpdate(void) {
    /* host: dump last draw buffer to stdout once */
    if (g_iv_screen_len) {
        fputs(g_iv_screen, stdout);
        fputc('\n', stdout);
    }
}
static inline void PartialUpdate(int x, int y, int w, int h) {
    (void)x;
    (void)y;
    (void)w;
    (void)h;
    FullUpdate();
}
static inline ifont *OpenFont(const char *name, int size, int bold) {
    (void)name;
    (void)size;
    (void)bold;
    return &g_iv_font;
}
static inline void SetFont(ifont *f, int color) {
    (void)f;
    (void)color;
}
static inline void DrawString(int x, int y, const char *s) {
    char line[512];
    int n;
    (void)x;
    (void)y;
    if (!s) {
        return;
    }
    n = snprintf(line, sizeof(line), "[%d,%d] %s\n", x, y, s);
    if (n < 0) {
        return;
    }
    if (g_iv_screen_len + (size_t)n < sizeof(g_iv_screen)) {
        memcpy(g_iv_screen + g_iv_screen_len, line, (size_t)n);
        g_iv_screen_len += (size_t)n;
        g_iv_screen[g_iv_screen_len] = '\0';
    }
}
static inline void FillArea(int x, int y, int w, int h, int color) {
    (void)x;
    (void)y;
    (void)w;
    (void)h;
    (void)color;
}
static inline void CloseApp(void) { /* host stub exits from InkViewMain */ }
static inline void SetWeakTimer(const char *name, void (*fn)(void), int ms) {
    (void)name;
    (void)fn;
    (void)ms;
}
static inline int GetBatteryPower(void) { return 100; }
static inline void SetErrorBox(const char *title, const char *msg) {
    printf("[error] %s: %s\n", title ? title : "", msg ? msg : "");
}
#define ICON_INFORMATION 1
#define ICON_ERROR 4
static inline void Message(const int icon, const char *title, const char *msg, int timeout) {
    (void)icon;
    (void)timeout;
    printf("[msg] %s: %s\n", title ? title : "", msg ? msg : "");
}
static inline int GetFrontlightState(void) { return 50; }
static inline void SetFrontlightState(int v) { (void)v; }
static inline int GetFrontlightColor(void) { return 50; }
static inline void SetFrontlightColor(int v) { (void)v; }

#define KBD_NORMAL 0
typedef void (*iv_keyboardhandler)(char *text);
static inline void OpenKeyboard(const char *title, char *buffer, int maxlen, int flags,
                                iv_keyboardhandler hproc) {
    (void)title;
    (void)maxlen;
    (void)flags;
    if (hproc) {
        hproc(buffer ? buffer : (char *)"");
    }
}
static inline void CloseKeyboard(void) {
}

static inline void InkViewMain(iv_handler h) {
    if (!h) {
        return;
    }
    h(EVT_INIT, 0, 0);
    h(EVT_SHOW, 0, 0);
    /* simulate open first book / page turn / exit for host smoke */
    h(EVT_KEYPRESS, KEY_OK, 0);
    h(EVT_KEYPRESS, KEY_NEXT, 0);
    h(EVT_KEYPRESS, KEY_BACK, 0);
    h(EVT_EXIT, 0, 0);
}

#ifdef __cplusplus
}
#endif

#endif
