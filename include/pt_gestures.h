#ifndef PT_GESTURES_H
#define PT_GESTURES_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum PtGestureAction {
    PT_GESTURE_NONE = 0,
    PT_GESTURE_PAGE_BACK,
    PT_GESTURE_PAGE_FORWARD,
    PT_GESTURE_BRIGHTNESS_UP,
    PT_GESTURE_BRIGHTNESS_DOWN,
    PT_GESTURE_WARMTH_UP,
    PT_GESTURE_WARMTH_DOWN,
    PT_GESTURE_FONT_UP,
    PT_GESTURE_FONT_DOWN
} PtGestureAction;

typedef struct PtGestureConfig {
    int screen_w;
    int screen_h;
    int side_band_pct; /* default 18 */
    int bottom_band_pct; /* default 20 */
    int swipe_threshold_px; /* default 24 */
} PtGestureConfig;

/* Pinch tracker: feed two-finger samples, get a discrete action once.
 * Keeps state so a single pinch does not fire repeatedly. */
typedef struct PtPinchState {
    int active;
    int start_dist;   /* distance when the second finger arrived */
    int last_action;  /* last emitted PtGestureAction */
    int emitted;      /* 1 after the current pinch produced an action */
} PtPinchState;

void pt_gesture_config_defaults(PtGestureConfig *cfg, int screen_w, int screen_h);

/* Tap in bottom corners (reading mode). */
PtGestureAction pt_gesture_tap(const PtGestureConfig *cfg, int x, int y);

/* Vertical swipe starting in left/right side band. dy > 0 = finger moved down. */
PtGestureAction pt_gesture_side_swipe(const PtGestureConfig *cfg, int start_x, int start_y, int dy);

/* Pinch: scale_delta > 1 means spread, < 1 means pinch-in. */
PtGestureAction pt_gesture_pinch(float scale_delta);

/* Feed a two-finger sample (coords of both fingers). Returns PT_GESTURE_FONT_UP /
 * PT_GESTURE_FONT_DOWN once per pinch, otherwise PT_GESTURE_NONE.
 * Call pt_pinch_reset() when either finger lifts. */
PtGestureAction pt_pinch_feed(PtPinchState *st, int x1, int y1, int x2, int y2);
void pt_pinch_reset(PtPinchState *st);

#ifdef __cplusplus
}
#endif

#endif
