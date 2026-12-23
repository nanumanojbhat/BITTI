// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.text.Layout;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.text.TextUtils;
import android.view.MotionEvent;
import android.view.View;

/** Small bottom confirmation bar drawn by hand. show() slides it up, then it hides itself. */
final class DetSnack extends View {
    private String msg = "";
    private boolean error;
    private StaticLayout layout;
    private final TextPaint tp = new TextPaint(Paint.ANTI_ALIAS_FLAG);
    private final Paint bg = new Paint(Paint.ANTI_ALIAS_FLAG), edge = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path gp = new Path();
    private final RectF r = new RectF();
    private final Runnable hide = new Runnable() { public void run() { dismiss(); } };

    DetSnack(Context c) {
        super(c);
        bg.setColor(Theme.SNK); edge.setStyle(Paint.Style.STROKE); edge.setStrokeWidth(DetUi.density(c));
        tp.setColor(MainActivity.TXT);
        setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_NONE);
        setVisibility(GONE); setClickable(true);
        setElevation(DetUi.dp(c, 8));
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_YES);
    }

    void show(String m, boolean err) {
        msg = m == null ? "" : m; error = err;
        removeCallbacks(hide);
        layout = null; setContentDescription(msg);
        setVisibility(VISIBLE); requestLayout();
        announceForAccessibility(msg);
        setAlpha(0f); setTranslationY(DetUi.dp(getContext(), 40));
        animate().cancel();
        animate().alpha(1f).translationY(0).setDuration(UiMotion.dur(getContext(), 220)).setInterpolator(UiMotion.EMPH_DECEL).start();
        postDelayed(hide, err ? 4200 : 2300);
    }

    void dismiss() {
        removeCallbacks(hide);
        animate().cancel();
        animate().alpha(0f).translationY(DetUi.dp(getContext(), 30)).setDuration(UiMotion.dur(getContext(), 160)).setInterpolator(UiMotion.EMPH_ACCEL).withEndAction(new Runnable() { public void run() { setVisibility(GONE); } }).start();
    }

    @Override protected void onDetachedFromWindow() { super.onDetachedFromWindow(); removeCallbacks(hide); animate().cancel(); }

    private int textWidth(int w) { Context c = getContext(); return w - DetUi.dp(c, 14 + 26 + 10 + 14); }

    @Override protected void onMeasure(int ws, int hs) {
        Context c = getContext();
        int w = Math.min(MeasureSpec.getSize(ws), DetUi.dp(c, 560));
        tp.setTextSize(DetUi.spPx(c, 14));
        int tw = Math.max(40, textWidth(w));
        layout = StaticLayout.Builder.obtain(msg, 0, msg.length(), tp, tw).setMaxLines(3).setEllipsize(TextUtils.TruncateAt.END).setAlignment(Layout.Alignment.ALIGN_NORMAL).build();
        int h = Math.max(DetUi.dp(c, 48), layout.getHeight() + DetUi.dp(c, 24));
        setMeasuredDimension(w, h);
    }

    @Override protected void onDraw(Canvas c) {
        Context ctx = getContext();
        float w = getWidth(), h = getHeight(), rad = DetUi.dp(ctx, 14);
        r.set(0, 0, w, h);
        bg.setColor(Theme.SNK);
        c.drawRoundRect(r, rad, rad, bg);
        int col = error ? MainActivity.RED : MainActivity.GRN;
        edge.setColor(DetUi.alpha(col, 110)); r.inset(0.5f, 0.5f); c.drawRoundRect(r, rad, rad, edge);
        DetGlyph.paintGlyph(c, error ? DetGlyph.ALERT : DetGlyph.CHECK_CIRCLE, DetUi.dp(ctx, 14) + DetUi.dp(ctx, 13), h / 2f, DetUi.dp(ctx, 24), col, 0, edge, gp, r);
        if (layout != null) {
            c.save(); c.translate(DetUi.dp(ctx, 14 + 26 + 10), (h - layout.getHeight()) / 2f); layout.draw(c); c.restore();
        }
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        if (e.getAction() == MotionEvent.ACTION_UP) { performClick(); dismiss(); }
        return true;
    }
    @Override public boolean performClick() { return super.performClick(); }
}
