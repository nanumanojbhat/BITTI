// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.animation.ValueAnimator;
import android.content.Context;
import android.view.View;
import android.widget.FrameLayout;

/** Wraps one child and shows `frac` (0..1) of its height, fading; used to shrink the big header on non-overview tabs. */
final class DetCollapse extends FrameLayout {
    private float frac = 1f;
    private ValueAnimator anim;

    DetCollapse(Context c) { super(c); }
    float getFrac() { return frac; }

    void setFrac(float f) {
        frac = f; setAlpha(f);
        int vis = f <= 0.001f ? GONE : VISIBLE;
        if (getVisibility() != vis) setVisibility(vis);
        requestLayout();
    }
    void animateTo(float f, boolean animate) {
        if (anim != null) anim.cancel();
        if (!animate) { setFrac(f); return; }
        anim = ValueAnimator.ofFloat(frac, f); anim.setDuration(UiMotion.dur(getContext(), 240)); anim.setInterpolator(UiMotion.STD);
        anim.addUpdateListener(new ValueAnimator.AnimatorUpdateListener() { public void onAnimationUpdate(ValueAnimator a) { setFrac((Float) a.getAnimatedValue()); } });
        anim.start();
    }

    @Override protected void onMeasure(int ws, int hs) {
        int w = MeasureSpec.getSize(ws);
        View c = getChildCount() > 0 ? getChildAt(0) : null;
        if (c == null) { setMeasuredDimension(w, 0); return; }
        c.measure(MeasureSpec.makeMeasureSpec(w, MeasureSpec.EXACTLY), MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED));
        setMeasuredDimension(w, Math.round(c.getMeasuredHeight() * frac));
    }
    @Override protected void onLayout(boolean ch, int l, int t, int r, int b) {
        View c = getChildCount() > 0 ? getChildAt(0) : null;
        if (c != null) c.layout(0, 0, r - l, c.getMeasuredHeight());
    }
    @Override protected void onDetachedFromWindow() { super.onDetachedFromWindow(); if (anim != null) anim.cancel(); }
}
