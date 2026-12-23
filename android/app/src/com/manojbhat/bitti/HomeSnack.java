// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Outline;
import android.graphics.Paint;
import android.graphics.RectF;
import android.text.Layout;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.text.TextUtils;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewOutlineProvider;

/**
 * Small bottom snackbar drawn by hand: coloured edge, up to two lines, optional action label (Undo), slides in, auto-hides,
 * tap to dismiss. Reports its height so the host can lift the FAB (S12).
 */
final class HomeSnack extends View {
    /** Called with the snackbar height in px while it is shown, and 0 when it is hidden. */
    interface HeightListener { void onSnackHeight(int heightPx); }

    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final TextPaint tp = new TextPaint(Paint.ANTI_ALIAS_FLAG);
    private final TextPaint ap = new TextPaint(Paint.ANTI_ALIAS_FLAG);
    private final RectF rf = new RectF();
    private final float d;
    private String msg = ""; private int accent = MainActivity.GRN;
    private String actionLabel = null; private Runnable action = null; private float actionW = 0;
    private StaticLayout layout; private int laidW = -1; private boolean dirty = true;
    private boolean actionDown = false;
    private HeightListener listener; private int reported = 0; private boolean live = false;
    private final Runnable hide = new Runnable() { public void run() { dismiss(); } };

    HomeSnack(Context c) {
        super(c);
        d = c.getResources().getDisplayMetrics().density;
        tp.setTextSize(Ui.sp(c, 14)); tp.setColor(MainActivity.TXT);
        ap.setTextSize(Ui.sp(c, 14)); ap.setFakeBoldText(true);
        setVisibility(GONE); setElevation(8 * d);
        setOutlineProvider(new ViewOutlineProvider() { public void getOutline(View v, Outline o) { o.setRoundRect(0, 0, v.getWidth(), v.getHeight(), 12 * d); } });
        setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
    }

    void setHeightListener(HeightListener l) { listener = l; }
    /** True while a snackbar with an action is on screen. */
    boolean actionVisible() { return live && action != null; }

    void show(String text, boolean error) { present(text, error ? MainActivity.RED : MainActivity.GRN, null, null, error ? 4500 : 2800); }

    /** Snackbar with one action label on the right (for example "Undo"). The action runs once on tap, then the bar hides. */
    void showAction(String text, String label, Runnable onAction, int ms) { present(text, MainActivity.ACC, label, onAction, ms); }

    private void present(String text, int accentColor, String label, Runnable onAction, int ms) {
        msg = text == null ? "" : text; accent = accentColor; dirty = true;
        actionLabel = label; action = onAction;
        ap.setColor(Theme.contrast(MainActivity.ACC, Theme.SNK) >= 4.5 ? MainActivity.ACC : MainActivity.TXT);
        actionW = label == null ? 0 : ap.measureText(label);
        setContentDescription(label == null ? msg : msg + ". " + label + " available");
        removeCallbacks(hide);
        boolean wasHidden = getVisibility() != VISIBLE || !live;
        live = true;
        setVisibility(VISIBLE); requestLayout(); invalidate();
        if (wasHidden) { setAlpha(0); setTranslationY(20 * d); }
        animate().cancel();
        animate().alpha(1).translationY(0).setInterpolator(UiMotion.EMPH_DECEL).setDuration(UiMotion.dur(getContext(), 220)).setListener(null).start();
        report(expectedHeight());
        postDelayed(hide, ms);
    }

    void dismiss() {
        removeCallbacks(hide);
        live = false; action = null;
        report(0);
        animate().cancel();
        long dur = UiMotion.dur(getContext(), 160);
        if (dur == 0 || getVisibility() != VISIBLE) { setVisibility(GONE); return; }
        animate().alpha(0).translationY(16 * d).setInterpolator(UiMotion.EMPH_ACCEL).setDuration(dur).setListener(new android.animation.AnimatorListenerAdapter() {
            boolean cancelled;
            @Override public void onAnimationCancel(android.animation.Animator a) { cancelled = true; }
            @Override public void onAnimationEnd(android.animation.Animator a) { if (!cancelled && !live) setVisibility(GONE); }
        }).start();
    }

    private void report(int h) { if (h != reported) { reported = h; if (listener != null) listener.onSnackHeight(h); } }

    private int widthFor(int avail) { return Math.min(avail, (int) (560 * d)); }
    private int textWidth(int w) { return (int) (w - 32 * d - (actionLabel == null ? 0 : actionW + 24 * d)); }
    private StaticLayout build(int tw) {
        return StaticLayout.Builder.obtain(msg, 0, msg.length(), tp, Math.max(1, tw)).setMaxLines(2).setEllipsize(TextUtils.TruncateAt.END).setAlignment(Layout.Alignment.ALIGN_NORMAL).build();
    }
    /** Height this bar will have with the current text, computed from the parent width (works before the first layout). */
    private int expectedHeight() {
        int avail = 0;
        if (getParent() instanceof View) {
            View pv = (View) getParent(); avail = pv.getWidth() - pv.getPaddingLeft() - pv.getPaddingRight();
            ViewGroup.LayoutParams lp = getLayoutParams();
            if (lp instanceof ViewGroup.MarginLayoutParams) avail -= ((ViewGroup.MarginLayoutParams) lp).leftMargin + ((ViewGroup.MarginLayoutParams) lp).rightMargin;
        }
        if (avail <= 0) avail = getResources().getDisplayMetrics().widthPixels - (int) (24 * d);
        StaticLayout l = build(textWidth(widthFor(avail)));
        return (int) Math.max(48 * d, l.getHeight() + 28 * d);
    }

    @Override protected void onMeasure(int ws, int hs) {
        int w = widthFor(MeasureSpec.getSize(ws));
        int tw = textWidth(w);
        if (layout == null || dirty || laidW != tw) { layout = build(tw); laidW = tw; dirty = false; }
        setMeasuredDimension(w, (int) Math.max(48 * d, layout.getHeight() + 28 * d));
    }
    @Override protected void onSizeChanged(int w, int h, int ow, int oh) { if (live) report(h); }
    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight();
        p.setStyle(Paint.Style.FILL); p.setColor(Theme.SNK); rf.set(0, 0, w, h); c.drawRoundRect(rf, 12 * d, 12 * d, p);
        p.setColor(accent); rf.set(0, 12 * d, 4 * d, h - 12 * d); c.drawRoundRect(rf, 2 * d, 2 * d, p);
        if (layout != null) { c.save(); c.translate(20 * d, (h - layout.getHeight()) / 2f); layout.draw(c); c.restore(); }
        if (actionLabel != null) {
            float zone = actionZone();
            if (actionDown) { p.setColor(Theme.RIPPLE); rf.set(w - zone, 6 * d, w - 6 * d, h - 6 * d); c.drawRoundRect(rf, 10 * d, 10 * d, p); }
            c.drawText(actionLabel, w - 16 * d - actionW, h / 2f + ap.getTextSize() * 0.35f, ap);
        }
    }
    private float actionZone() { return Math.max(actionW + 32 * d, 72 * d); }
    @Override public boolean onTouchEvent(MotionEvent e) {
        boolean inAction = actionLabel != null && e.getX() >= getWidth() - actionZone();
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN: actionDown = inAction; invalidate(); return true;
            case MotionEvent.ACTION_CANCEL: actionDown = false; invalidate(); return true;
            case MotionEvent.ACTION_UP: {
                boolean fire = actionDown && inAction; actionDown = false; invalidate();
                Runnable r = action;
                if (fire && r != null) { action = null; UiHaptic.tap(this); dismiss(); r.run(); }
                else { performClick(); dismiss(); }
                return true;
            }
            default: return true;
        }
    }
    @Override public boolean performClick() { return super.performClick(); }

    private static final int ACT_ACTION = 0x00CC0001;
    @Override public void onInitializeAccessibilityNodeInfo(android.view.accessibility.AccessibilityNodeInfo info) {
        super.onInitializeAccessibilityNodeInfo(info);
        if (actionLabel != null && action != null) info.addAction(new android.view.accessibility.AccessibilityNodeInfo.AccessibilityAction(ACT_ACTION, actionLabel));
    }
    @Override public boolean performAccessibilityAction(int act, android.os.Bundle args) {
        if (act == ACT_ACTION && action != null) { Runnable r = action; action = null; dismiss(); r.run(); return true; }
        return super.performAccessibilityAction(act, args);
    }
}
