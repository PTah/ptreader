#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Gesture zone + LWW progress rules (host)."""
from __future__ import annotations

import sys


def tap(w, h, x, y, bottom_pct=20):
    bottom_y = h - (h * bottom_pct) // 100
    if y < bottom_y:
        return None
    return "back" if x < w // 2 else "forward"


def side_swipe(w, x, dy, band_pct=18, thr=24):
    if abs(dy) < thr:
        return None
    band = (w * band_pct) // 100
    if x >= w - band:
        return "bri+" if dy < 0 else "bri-"
    if x <= band:
        return "warm+" if dy < 0 else "warm-"
    return None


def pinch(scale):
    if scale > 1.05:
        return "font+"
    if scale < 0.95:
        return "font-"
    return None


def pinch_feed(state, x1, y1, x2, y2):
    """Mirror of pt_pinch_feed: one action per pinch, distance based."""
    dx, dy = x2 - x1, y2 - y1
    dist = int((dx * dx + dy * dy) ** 0.5 + 0.5)
    if dist <= 0:
        return state, None
    if not state.get("active"):
        state["active"] = True
        state["start"] = dist
        state["emitted"] = False
        return state, None
    if state.get("emitted"):
        return state, None
    if state["start"] < 40:
        state["start"] = dist
        return state, None
    action = pinch(dist / state["start"])
    if action:
        state["emitted"] = True
    return state, action


def lww(local_ts, remote_ts, local_pct=0.0, remote_pct=0.0):
    if remote_ts > local_ts:
        return "remote"
    if remote_ts < local_ts:
        return "local"
    if remote_pct > local_pct:
        return "remote"
    if remote_pct < local_pct:
        return "local"
    return "tie"


def main() -> int:
    w, h = 1404, 1872
    assert tap(w, h, 100, 1800) == "back"
    assert tap(w, h, 1300, 1800) == "forward"
    assert tap(w, h, 700, 100) is None
    assert side_swipe(w, 1350, -40) == "bri+"
    assert side_swipe(w, 50, 40) == "warm-"
    assert pinch(1.2) == "font+"
    assert pinch(0.8) == "font-"

    # Pinch tracker: first sample only arms it, then exactly one action fires
    # and further movement of the same pinch is ignored.
    st: dict = {}
    st, a = pinch_feed(st, 100, 500, 200, 500)  # 100 px apart: arms
    assert a is None, a
    st, a = pinch_feed(st, 100, 500, 300, 500)  # 200 px: spread
    assert a == "font+", a
    st, a = pinch_feed(st, 100, 500, 400, 500)  # still same pinch
    assert a is None, a

    # A new pinch (after reset) with closing fingers shrinks the font.
    st = {}
    st, a = pinch_feed(st, 100, 500, 500, 500)  # 400 px
    assert a is None, a
    st, a = pinch_feed(st, 250, 500, 350, 500)  # 100 px: pinch in
    assert a == "font-", a

    assert lww(100, 200) == "remote"
    assert lww(200, 100) == "local"
    print("test_gestures_progress.py OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
