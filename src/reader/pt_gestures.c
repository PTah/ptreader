#include "pt_gestures.h"

#include <math.h>

void pt_gesture_config_defaults(PtGestureConfig *cfg, int screen_w, int screen_h) {
    if (!cfg) {
        return;
    }
    cfg->screen_w = screen_w > 0 ? screen_w : 1404;
    cfg->screen_h = screen_h > 0 ? screen_h : 1872;
    cfg->side_band_pct = 18;
    cfg->bottom_band_pct = 20;
    cfg->swipe_threshold_px = 24;
}

PtGestureAction pt_gesture_tap(const PtGestureConfig *cfg, int x, int y) {
    int bottom_y;
    int mid_x;
    if (!cfg) {
        return PT_GESTURE_NONE;
    }
    bottom_y = cfg->screen_h - (cfg->screen_h * cfg->bottom_band_pct) / 100;
    if (y < bottom_y) {
        return PT_GESTURE_NONE;
    }
    mid_x = cfg->screen_w / 2;
    if (x < mid_x) {
        return PT_GESTURE_PAGE_BACK;
    }
    return PT_GESTURE_PAGE_FORWARD;
}

PtGestureAction pt_gesture_side_swipe(const PtGestureConfig *cfg, int start_x, int start_y, int dy) {
    int band;
    int abs_dy;
    (void)start_y;
    if (!cfg) {
        return PT_GESTURE_NONE;
    }
    abs_dy = dy < 0 ? -dy : dy;
    if (abs_dy < cfg->swipe_threshold_px) {
        return PT_GESTURE_NONE;
    }
    band = (cfg->screen_w * cfg->side_band_pct) / 100;
    if (start_x >= cfg->screen_w - band) {
        /* right band: up = brightness+, down = brightness- */
        return (dy < 0) ? PT_GESTURE_BRIGHTNESS_UP : PT_GESTURE_BRIGHTNESS_DOWN;
    }
    if (start_x <= band) {
        /* left band: up = warmth+, down = warmth- */
        return (dy < 0) ? PT_GESTURE_WARMTH_UP : PT_GESTURE_WARMTH_DOWN;
    }
    return PT_GESTURE_NONE;
}

PtGestureAction pt_gesture_pinch(float scale_delta) {
    if (scale_delta > 1.05f) {
        return PT_GESTURE_FONT_UP;
    }
    if (scale_delta < 0.95f) {
        return PT_GESTURE_FONT_DOWN;
    }
    return PT_GESTURE_NONE;
}

void pt_pinch_reset(PtPinchState *st) {
    if (!st) {
        return;
    }
    st->active = 0;
    st->start_dist = 0;
    st->last_action = PT_GESTURE_NONE;
    st->emitted = 0;
}

PtGestureAction pt_pinch_feed(PtPinchState *st, int x1, int y1, int x2, int y2) {
    int dx, dy, dist;
    if (!st) {
        return PT_GESTURE_NONE;
    }
    dx = x2 - x1;
    dy = y2 - y1;
    dist = (int)(sqrt((double)dx * dx + (double)dy * dy) + 0.5);
    if (dist <= 0) {
        return PT_GESTURE_NONE;
    }
    if (!st->active) {
        st->active = 1;
        st->start_dist = dist;
        st->emitted = 0;
        return PT_GESTURE_NONE;
    }
    if (st->emitted) {
        return PT_GESTURE_NONE; /* one action per pinch */
    }
    if (st->start_dist < 40) {
        st->start_dist = dist;
        return PT_GESTURE_NONE;
    }
    {
        float scale = (float)dist / (float)st->start_dist;
        PtGestureAction a = pt_gesture_pinch(scale);
        if (a != PT_GESTURE_NONE) {
            st->emitted = 1;
            st->last_action = a;
        }
        return a;
    }
}
