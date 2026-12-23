// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.RectF;
import android.os.Bundle;
import android.os.SystemClock;
import android.text.TextPaint;
import android.view.MotionEvent;
import android.view.View;
import android.view.accessibility.AccessibilityEvent;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.accessibility.AccessibilityNodeProvider;
import android.widget.HorizontalScrollView;
import java.util.Locale;

/**
 * Scrollable filter tabs with live counts and an animated indicator line. Place inside a HorizontalScrollView (fillViewport).
 * Tabs with a count of 0 fade out and collapse (the first tab and the selected tab always stay). Each tab is exposed to
 * TalkBack as its own virtual child through an AccessibilityNodeProvider. Animation is time based (frame-rate independent).
 */
final class HomeTabs extends View {
    interface Listener { void onTab(int index); }
    private final String[] labels;
    private final int[] counts;
    private final float[] nat, x, w, vis;
    private final TextPaint lp = new TextPaint(Paint.ANTI_ALIAS_FLAG), cp = new TextPaint(Paint.ANTI_ALIAS_FLAG);
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF rf = new RectF();
    private final float d;
    private int sel;
    private float indL, indW;
    private Listener listener;
    private int downIdx = -1; private float downX;
    private long lastFrame = 0;
    private int a11yFocus = -1;
    private boolean inited = false;

    HomeTabs(Context c, String[] labels) {
        super(c);
        this.labels = labels; counts = new int[labels.length]; nat = new float[labels.length]; x = new float[labels.length]; w = new float[labels.length]; vis = new float[labels.length];
        d = c.getResources().getDisplayMetrics().density;
        lp.setTextSize(Ui.sp(c, 13)); lp.setFakeBoldText(true); 
        cp.setTextSize(Ui.sp(c, 11.5f));
        setContentDescription("Filter");
        setClickable(true);
        for (int i = 0; i < vis.length; i++) vis[i] = want(i) ? 1f : 0f;
        measureNatural();
    }
    void setListener(Listener l) { listener = l; }
    int selected() { return sel; }
    private boolean want(int i) { return i == 0 || i == sel || counts[i] > 0; }
    void setCounts(int[] cnt) {
        boolean changed = false;
        for (int i = 0; i < counts.length && i < cnt.length; i++) if (counts[i] != cnt[i]) { counts[i] = cnt[i]; changed = true; }
        if (!changed) return;
        float before = total(); measureNatural();
        if (Math.abs(before - total()) > 0.5f) requestLayout();
        invalidate();
    }
    void select(int i, boolean scroll) {
        if (i == sel) return; sel = i; requestLayout(); invalidate(); if (scroll) scrollToSel();
        sendAccessibilityEventForVirtual(i, AccessibilityEvent.TYPE_VIEW_SELECTED);
    }
    /** Width of the tabs that are (or are becoming) visible. */
    private float total() { float s = 0; for (int i = 0; i < nat.length; i++) if (want(i)) s += nat[i]; return s; }
    private void measureNatural() {
        for (int i = 0; i < labels.length; i++) nat[i] = lp.measureText(labels[i]) + 6 * d + cp.measureText(String.valueOf(counts[i])) + 28 * d;
    }
    @Override protected void onMeasure(int ws, int hs) {
        int mode = MeasureSpec.getMode(ws), size = MeasureSpec.getSize(ws);
        float t = total();
        int wd = mode == MeasureSpec.UNSPECIFIED ? (int) Math.ceil(t) : Math.max((int) Math.ceil(t), size);
        setMeasuredDimension(wd, (int) (48 * d));
    }
    private void place() {
        float t = 0, vs = 0;
        for (int i = 0; i < labels.length; i++) { t += nat[i] * vis[i]; vs += vis[i]; }
        float extra = vs > 0 ? Math.max(0, getWidth() - t) / vs : 0, cx = 0;
        for (int i = 0; i < labels.length; i++) { w[i] = (nat[i] + extra) * vis[i]; x[i] = cx; cx += w[i]; }
    }
    @Override protected void onDraw(Canvas c) {
        long now = SystemClock.uptimeMillis();
        float dt = lastFrame == 0 ? 16f : Math.min(64f, now - lastFrame); lastFrame = now;
        boolean busy = false;
        boolean anim = UiMotion.enabled();
        for (int i = 0; i < labels.length; i++) {
            float tg = want(i) ? 1f : 0f, df = tg - vis[i];
            if (!anim || !inited) { vis[i] = tg; continue; }
            if (Math.abs(df) > 0.01f) { vis[i] += df * (1f - (float) Math.exp(-dt / 70f)); busy = true; } else vis[i] = tg;
        }
        inited = true;
        place();
        int h = getHeight();
        p.setStyle(Paint.Style.FILL); p.setColor(MainActivity.SURF2); c.drawRect(0, h - 1, getWidth(), h, p);
        for (int i = 0; i < labels.length; i++) {
            if (vis[i] < 0.02f) continue;
            boolean on = i == sel;
            int a = (int) (255 * vis[i] * vis[i]);
            lp.setColor(Ui.alpha(on ? MainActivity.TXT : MainActivity.MUT, a)); cp.setColor(Ui.alpha(on ? MainActivity.ACC : MainActivity.MUT, a));
            String cs = String.valueOf(counts[i]);
            float lw = lp.measureText(labels[i]), cw = cp.measureText(cs), tx = x[i] + (w[i] - (lw + 6 * d + cw)) / 2f, by = h / 2f + lp.getTextSize() * 0.35f - 2 * d;
            c.save(); c.clipRect(x[i], 0, x[i] + w[i], h);
            c.drawText(labels[i], tx, by, lp); c.drawText(cs, tx + lw + 6 * d, by, cp);
            c.restore();
        }
        float tl = x[sel] + 10 * d, tw = w[sel] - 20 * d;
        if (indW <= 0 || !anim) { indL = tl; indW = tw; }
        float dl = tl - indL, dw = tw - indW;
        if (Math.abs(dl) > 0.5f || Math.abs(dw) > 0.5f) { float k = 1f - (float) Math.exp(-dt / 80f); indL += dl * k; indW += dw * k; busy = true; } else { indL = tl; indW = tw; }
        p.setColor(MainActivity.ACC); rf.set(indL, h - 3 * d, indL + Math.max(0, indW), h); c.drawRoundRect(rf, 3 * d, 3 * d, p);
        if (busy) postInvalidateOnAnimation(); else lastFrame = 0;
    }
    private int hit(float px) { for (int i = 0; i < labels.length; i++) if (vis[i] > 0.5f && px >= x[i] && px < x[i] + w[i]) return i; return -1; }
    private void activate(int i) {
        select(i, true); UiHaptic.tap(this); performClick(); if (listener != null) listener.onTab(i);
    }
    @Override public boolean onTouchEvent(MotionEvent e) {
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN: downIdx = hit(e.getX()); downX = e.getX(); return true;
            case MotionEvent.ACTION_UP:
                if (downIdx >= 0 && Math.abs(e.getX() - downX) < 16 * d && hit(e.getX()) == downIdx) activate(downIdx);
                return true;
            default: return true;
        }
    }
    @Override public boolean performClick() { return super.performClick(); }
    private void scrollToSel() {
        if (getParent() instanceof HorizontalScrollView) {
            HorizontalScrollView hs = (HorizontalScrollView) getParent();
            hs.smoothScrollTo((int) Math.max(0, x[sel] + w[sel] / 2 - hs.getWidth() / 2f), 0);
        }
    }

    // ------------------------------------------------------------------ accessibility: one virtual child per visible tab
    private String spoken(int i) {
        String l = labels[i].toLowerCase(Locale.US);
        String n = counts[i] == 1 ? "1 item" : counts[i] + " items";
        return Character.toUpperCase(l.charAt(0)) + l.substring(1) + ", " + n + (i == sel ? ", selected" : "");
    }
    private void sendAccessibilityEventForVirtual(int i, int type) {
        if (!isAttachedToWindow() || !isShown()) return;
        android.view.accessibility.AccessibilityManager am = (android.view.accessibility.AccessibilityManager) getContext().getSystemService(Context.ACCESSIBILITY_SERVICE);
        if (am == null || !am.isEnabled()) return;
        AccessibilityEvent ev = AccessibilityEvent.obtain(type);
        ev.setPackageName(getContext().getPackageName()); ev.setClassName(android.widget.Button.class.getName());
        ev.setSource(this, i); ev.getText().add(spoken(i));
        if (getParent() != null) getParent().requestSendAccessibilityEvent(this, ev);
    }
    private final AccessibilityNodeProvider provider = new AccessibilityNodeProvider() {
        @Override public AccessibilityNodeInfo createAccessibilityNodeInfo(int id) {
            if (id == HOST_VIEW_ID) {
                AccessibilityNodeInfo info = AccessibilityNodeInfo.obtain(HomeTabs.this);
                HomeTabs.this.onInitializeAccessibilityNodeInfo(info);
                for (int i = 0; i < labels.length; i++) if (want(i)) info.addChild(HomeTabs.this, i);
                return info;
            }
            if (id < 0 || id >= labels.length || !want(id)) return null;
            AccessibilityNodeInfo n = AccessibilityNodeInfo.obtain(HomeTabs.this, id);
            n.setPackageName(getContext().getPackageName());
            n.setClassName(android.widget.Button.class.getName());
            n.setParent(HomeTabs.this);
            n.setContentDescription(spoken(id));
            n.setClickable(true); n.setSelected(id == sel); n.setEnabled(true); n.setVisibleToUser(true);
            place();
            Rect r = new Rect((int) x[id], 0, (int) (x[id] + w[id]), getHeight());
            n.setBoundsInParent(r);
            int[] loc = new int[2]; getLocationOnScreen(loc);
            n.setBoundsInScreen(new Rect(loc[0] + r.left, loc[1], loc[0] + r.right, loc[1] + r.bottom));
            n.setAccessibilityFocused(a11yFocus == id);
            n.addAction(AccessibilityNodeInfo.ACTION_CLICK);
            n.addAction(a11yFocus == id ? AccessibilityNodeInfo.ACTION_CLEAR_ACCESSIBILITY_FOCUS : AccessibilityNodeInfo.ACTION_ACCESSIBILITY_FOCUS);
            return n;
        }
        @Override public boolean performAction(int id, int action, Bundle args) {
            if (id == HOST_VIEW_ID) return HomeTabs.this.performAccessibilityAction(action, args);
            if (id < 0 || id >= labels.length || !want(id)) return false;
            switch (action) {
                case AccessibilityNodeInfo.ACTION_CLICK: activate(id); return true;
                case AccessibilityNodeInfo.ACTION_ACCESSIBILITY_FOCUS:
                    if (a11yFocus != id) { a11yFocus = id; invalidate(); sendAccessibilityEventForVirtual(id, AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUSED); }
                    if (getParent() instanceof HorizontalScrollView) { HorizontalScrollView hs = (HorizontalScrollView) getParent(); hs.smoothScrollTo((int) Math.max(0, x[id] + w[id] / 2 - hs.getWidth() / 2f), 0); }
                    return true;
                case AccessibilityNodeInfo.ACTION_CLEAR_ACCESSIBILITY_FOCUS:
                    if (a11yFocus == id) { a11yFocus = -1; invalidate(); sendAccessibilityEventForVirtual(id, AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUS_CLEARED); }
                    return true;
                default: return false;
            }
        }
    };
    @Override public AccessibilityNodeProvider getAccessibilityNodeProvider() { return provider; }
}
