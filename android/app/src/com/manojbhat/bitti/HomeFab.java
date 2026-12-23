// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Outline;
import android.graphics.Paint;
import android.graphics.RectF;
import android.text.TextPaint;
import android.view.View;
import android.view.ViewOutlineProvider;

/** Extended floating action button: flat accent pill with a plus icon and a label; shrinks to a round button while the list scrolls down. */
final class HomeFab extends View {
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final TextPaint tp = new TextPaint(Paint.ANTI_ALIAS_FLAG);
    private final RectF rf = new RectF();
    private final String label;
    private final float d;
    private float ext = 1f;
    private android.animation.ValueAnimator extAnim;
    private boolean extended = true;

    HomeFab(Context c, String label) {
        super(c);
        this.label = label; d = c.getResources().getDisplayMetrics().density;
        tp.setTextSize(Ui.sp(c, 15)); tp.setFakeBoldText(true); tp.setColor(Theme.ON_ACC);
        setClickable(true); setContentDescription(label); setElevation(6 * d);
        setAccessibilityDelegate(new View.AccessibilityDelegate() {
            @Override public void onInitializeAccessibilityNodeInfo(View host, android.view.accessibility.AccessibilityNodeInfo info) {
                super.onInitializeAccessibilityNodeInfo(host, info);
                info.setClassName(android.widget.Button.class.getName());
            }
        });
        setOutlineProvider(new ViewOutlineProvider() { public void getOutline(View v, Outline o) { o.setRoundRect(0, 0, v.getWidth(), v.getHeight(), v.getHeight() / 2f); } });
    }
    private float fullW() { return 20 * d + 24 * d + 12 * d + tp.measureText(label) + 24 * d; }
    @Override protected void onMeasure(int ws, int hs) {
        float full = fullW(), small = 56 * d;
        setMeasuredDimension((int) (small + (full - small) * ext), (int) (56 * d));
    }
    /** Expands to the labelled pill or shrinks to the round icon button (animated; instant when animations are off). */
    void setExtended(boolean on) {
        if (on == extended) return;
        extended = on;
        if (extAnim != null) extAnim.cancel();
        long dur = UiMotion.dur(getContext(), 180);
        if (dur == 0) { ext = on ? 1f : 0f; requestLayout(); invalidate(); return; }
        extAnim = android.animation.ValueAnimator.ofFloat(ext, on ? 1f : 0f); extAnim.setDuration(dur);
        extAnim.addUpdateListener(new android.animation.ValueAnimator.AnimatorUpdateListener() { public void onAnimationUpdate(android.animation.ValueAnimator a) { ext = (Float) a.getAnimatedValue(); requestLayout(); invalidate(); } });
        extAnim.start();
    }
    boolean isExtended() { return extended; }
    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight();
        p.setStyle(Paint.Style.FILL); p.setShader(null); p.setColor(MainActivity.ACC); rf.set(0, 0, w, h); c.drawRoundRect(rf, h / 2, h / 2, p);
        if (isPressed()) { p.setColor(Ui.alpha(Theme.ON_ACC, 0x33)); c.drawRoundRect(rf, h / 2, h / 2, p); }
        float iconX = (w - 24 * d) / 2f + 12 * d; if (ext > 0.5f) iconX = Math.min(iconX, 20 * d + 12 * d + (1f - ext) * 40 * d);
        Ui.icon(c, Ui.PLUS, iconX, h / 2, 24 * d, Theme.ON_ACC, p);
        if (ext > 0.6f) {
            tp.setColor(Ui.alpha(Theme.ON_ACC, (int) (255 * Math.min(1f, (ext - 0.6f) / 0.4f))));
            c.drawText(label, 20 * d + 24 * d + 12 * d, h / 2 + tp.getTextSize() * 0.35f, tp);
        }
    }
    @Override protected void drawableStateChanged() { super.drawableStateChanged(); invalidate(); }
    @Override public boolean performClick() { UiHaptic.tap(this); return super.performClick(); }
}
