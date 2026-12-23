// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.animation.ValueAnimator;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.SweepGradient;
import android.text.TextPaint;
import android.view.View;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.animation.LinearInterpolator;

/** Large animated progress ring with gradient stroke, % in the middle and a small caption under it. */
final class DetRing extends View {
    private float shown, target;
    private int color = MainActivity.ACC;
    private boolean grad = true;
    private String center = "", sub = "";
    private ValueAnimator anim;
    private final Paint track = new Paint(Paint.ANTI_ALIAS_FLAG), arc = new Paint(Paint.ANTI_ALIAS_FLAG), glow = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final TextPaint big = new TextPaint(Paint.ANTI_ALIAS_FLAG), small = new TextPaint(Paint.ANTI_ALIAS_FLAG);
    private final RectF box = new RectF();
    private int desired;
    private String spoken;

    DetRing(Context c) {
        super(c);
        desired = DetUi.dp(c, 150);
        track.setStyle(Paint.Style.STROKE); track.setColor(MainActivity.SURF2);
        arc.setStyle(Paint.Style.STROKE); arc.setStrokeCap(Paint.Cap.ROUND);
        glow.setStyle(Paint.Style.STROKE); glow.setStrokeCap(Paint.Cap.ROUND);
        big.setColor(MainActivity.TXT); big.setFakeBoldText(true); big.setTextAlign(Paint.Align.CENTER);
        small.setColor(MainActivity.MUT); small.setTextAlign(Paint.Align.CENTER);
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_YES);
        setAccessibilityDelegate(new AccessibilityDelegate() {
            @Override public void onInitializeAccessibilityNodeInfo(View host, AccessibilityNodeInfo info) {
                super.onInitializeAccessibilityNodeInfo(host, info);
                info.setClassName("android.widget.ProgressBar");
                info.setRangeInfo(AccessibilityNodeInfo.RangeInfo.obtain(AccessibilityNodeInfo.RangeInfo.RANGE_TYPE_PERCENT, 0f, 100f, target * 100f));
            }
        });
    }

    /** Full spoken description, for example "Progress 45 percent, downloading, of 1.2 GB". Optional: set() writes a plain one. */
    void setSpoken(String s) { spoken = s; setContentDescription(s); }

    void setDesired(int px) { desired = px; requestLayout(); }

    void set(float p, int col, boolean gradient, String centerText, String subText) {
        if (p < 0) p = 0; if (p > 1) p = 1;
        color = col; grad = gradient; center = centerText; sub = subText;
        if (spoken == null) setContentDescription("Progress " + centerText);
        if (Math.abs(p - target) > 0.0004f) {
            target = p;
            if (anim != null) anim.cancel();
            boolean far = Math.abs(target - shown) > 0.08f;
            anim = ValueAnimator.ofFloat(shown, target);
            anim.setDuration(UiMotion.dur(getContext(), far ? 700 : 950)); anim.setInterpolator(far ? UiMotion.EMPH_DECEL : new LinearInterpolator());
            anim.addUpdateListener(new ValueAnimator.AnimatorUpdateListener() {
                public void onAnimationUpdate(ValueAnimator a) { shown = (Float) a.getAnimatedValue(); invalidate(); }
            });
            anim.start();
        }
        invalidate();
    }

    @Override protected void onDetachedFromWindow() { super.onDetachedFromWindow(); if (anim != null) anim.cancel(); }

    @Override protected void onMeasure(int w, int h) { setMeasuredDimension(resolveSize(desired, w), resolveSize(desired, h)); }

    @Override protected void onDraw(Canvas c) {
        Context ctx = getContext();
        float d = Math.min(getWidth(), getHeight()), cx = getWidth() / 2f, cy = getHeight() / 2f;
        float sw = Math.max(DetUi.dp(ctx, 8), d * 0.075f);
        float rad = d / 2f - sw * 0.9f;
        box.set(cx - rad, cy - rad, cx + rad, cy + rad);
        track.setStrokeWidth(sw); c.drawArc(box, 0, 360, false, track);
        float sweep = 360f * shown;
        if (sweep > 0.5f) {
            arc.setStrokeWidth(sw);
            if (grad) {
                float f = Math.max(0.02f, shown);
                arc.setShader(new SweepGradient(cx, cy, new int[]{MainActivity.ACC, MainActivity.ACC2, MainActivity.ACC2}, new float[]{0f, f, 1f}));
            } else { arc.setShader(null); arc.setColor(color); }
            glow.setStrokeWidth(sw * 1.7f); glow.setColor(DetUi.alpha(grad ? MainActivity.ACC : color, 38));
            c.save(); c.rotate(-90, cx, cy);
            c.drawArc(box, 0, sweep, false, glow);
            c.drawArc(box, 0, sweep, false, arc);
            c.restore();
        }
        float inner = rad * 2 - sw * 1.6f;
        big.setTextSize(DetUi.spPx(ctx, 30));
        while (big.measureText(center) > inner * 0.92f && big.getTextSize() > DetUi.spPx(ctx, 14)) big.setTextSize(big.getTextSize() - 1);
        small.setTextSize(DetUi.spPx(ctx, 12));
        while (small.measureText(sub) > inner * 0.9f && small.getTextSize() > DetUi.spPx(ctx, 8)) small.setTextSize(small.getTextSize() - 1);
        float bh = big.descent() - big.ascent(), sh = small.descent() - small.ascent();
        boolean hasSub = sub != null && sub.length() > 0;
        float total = bh + (hasSub ? sh + DetUi.dp(ctx, 2) : 0);
        float top = cy - total / 2f;
        c.drawText(center, cx, top - big.ascent(), big);
        if (hasSub) c.drawText(sub, cx, top + bh + DetUi.dp(ctx, 2) - small.ascent(), small);
    }
}
