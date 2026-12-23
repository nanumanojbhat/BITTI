// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.animation.ValueAnimator;
import android.content.Context;
import android.view.MotionEvent;
import android.view.VelocityTracker;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.ViewGroup;

/** Minimal horizontal pager: pages are laid over each other and slid with translationX; swipe or setPage(). */
final class DetPager extends ViewGroup {
    interface Listener { void onScroll(float pos); void onPage(int page); }
    private float pos;
    private int page;
    private Listener listener;
    private ValueAnimator anim;
    private VelocityTracker vt;
    private float downX, downY, lastX;
    private boolean dragging;
    private final int slop;

    DetPager(Context c) { super(c); slop = ViewConfiguration.get(c).getScaledTouchSlop(); }

    void setListener(Listener l) { listener = l; }
    int getPage() { return page; }
    float getPos() { return pos; }
    void addPage(View v) { addView(v, new ViewGroup.LayoutParams(-1, -1)); applyPos(); }

    void setPage(int p, boolean animate) {
        p = Math.max(0, Math.min(getChildCount() - 1, p));
        boolean changed = p != page; page = p;
        if (anim != null) anim.cancel();
        if (animate) {
            anim = ValueAnimator.ofFloat(pos, p); anim.setDuration(UiMotion.dur(getContext(), 260)); anim.setInterpolator(UiMotion.EMPH_DECEL);
            anim.addUpdateListener(new ValueAnimator.AnimatorUpdateListener() { public void onAnimationUpdate(ValueAnimator a) { pos = (Float) a.getAnimatedValue(); applyPos(); } });
            anim.start();
        } else { pos = p; applyPos(); }
        if (changed && listener != null) listener.onPage(p);
    }

    private void applyPos() {
        int w = getWidth();
        for (int i = 0; i < getChildCount(); i++) {
            View c = getChildAt(i);
            c.setTranslationX((i - pos) * w);
            c.setVisibility(Math.abs(i - pos) < 1f ? VISIBLE : INVISIBLE);
        }
        if (listener != null) listener.onScroll(pos);
    }

    @Override protected void onMeasure(int ws, int hs) {
        int w = MeasureSpec.getSize(ws), h = MeasureSpec.getSize(hs);
        for (int i = 0; i < getChildCount(); i++) getChildAt(i).measure(MeasureSpec.makeMeasureSpec(w, MeasureSpec.EXACTLY), MeasureSpec.makeMeasureSpec(h, MeasureSpec.EXACTLY));
        setMeasuredDimension(w, h);
    }
    @Override protected void onLayout(boolean ch, int l, int t, int r, int b) {
        for (int i = 0; i < getChildCount(); i++) getChildAt(i).layout(0, 0, r - l, b - t);
        applyPos();
    }

    @Override public boolean onInterceptTouchEvent(MotionEvent e) {
        if (vt == null) vt = VelocityTracker.obtain();
        vt.addMovement(e);
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                downX = lastX = e.getX(); downY = e.getY();
                if (anim != null && anim.isRunning()) { anim.cancel(); dragging = true; return true; }
                dragging = false; break;
            case MotionEvent.ACTION_MOVE: {
                float dx = e.getX() - downX, dy = e.getY() - downY;
                if (!dragging && Math.abs(dx) > slop && Math.abs(dx) > Math.abs(dy) * 1.3f) {
                    dragging = true; lastX = e.getX();
                    if (getParent() != null) getParent().requestDisallowInterceptTouchEvent(true);
                }
                break; }
            case MotionEvent.ACTION_UP: case MotionEvent.ACTION_CANCEL:
                if (!dragging && vt != null) { vt.recycle(); vt = null; }
                break;
            default: break;
        }
        return dragging;
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        if (vt == null) vt = VelocityTracker.obtain();
        vt.addMovement(e);
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN: downX = lastX = e.getX(); return true;
            case MotionEvent.ACTION_MOVE: {
                if (!dragging) { if (Math.abs(e.getX() - downX) > slop) { dragging = true; lastX = e.getX(); } else break; }
                float dx = e.getX() - lastX; lastX = e.getX();
                int w = Math.max(1, getWidth()); int n = getChildCount();
                float np = pos - dx / w;
                if (np < 0) np = pos - dx / w * 0.35f; if (np > n - 1) np = pos - dx / w * 0.35f;
                pos = np; applyPos(); break; }
            case MotionEvent.ACTION_UP: case MotionEvent.ACTION_CANCEL: {
                if (dragging && vt != null) {
                    vt.computeCurrentVelocity(1000);
                    float vx = vt.getXVelocity(); int t;
                    if (vx < -900) t = (int) Math.floor(pos) + 1; else if (vx > 900) t = (int) Math.ceil(pos) - 1; else t = Math.round(pos);
                    dragging = false;
                    setPage(t, true);
                }
                dragging = false;
                if (vt != null) { vt.recycle(); vt = null; }
                break; }
            default: break;
        }
        return true;
    }
}
