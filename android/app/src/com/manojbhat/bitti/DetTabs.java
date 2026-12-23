// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Shader;
import android.text.TextPaint;
import android.text.TextUtils;
import android.graphics.Rect;
import android.os.Build;
import android.os.Bundle;
import android.view.MotionEvent;
import android.view.View;
import android.view.accessibility.AccessibilityEvent;
import android.view.accessibility.AccessibilityManager;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.accessibility.AccessibilityNodeProvider;
import java.util.ArrayList;
import java.util.List;

/** Drawn tab strip; the indicator follows the pager's fractional position. */
final class DetTabs extends View {
    interface Listener { void onTab(int i); }
    private final String[] labels;
    private final String[] badges;
    private float pos;
    private Listener listener;
    private final TextPaint tp = new TextPaint(Paint.ANTI_ALIAS_FLAG), bp = new TextPaint(Paint.ANTI_ALIAS_FLAG);
    private final Paint ind = new Paint(Paint.ANTI_ALIAS_FLAG), line = new Paint();
    private final RectF r = new RectF();
    private float downX;

    DetTabs(Context c, String[] labels) {
        super(c);
        this.labels = labels; badges = new String[labels.length];
        for (int i = 0; i < badges.length; i++) badges[i] = "";
        tp.setFakeBoldText(true); bp.setColor(MainActivity.MUT);
        line.setColor(MainActivity.SURF2);
        setClickable(true);
        // Each tab is exposed to TalkBack as its own virtual child (AccessibilityNodeProvider), so tabs are reachable one by one.
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_YES);
        setAccessibilityDelegate(new AccessibilityDelegate() {
            @Override public AccessibilityNodeProvider getAccessibilityNodeProvider(View host) { return provider; }
            @Override public void onInitializeAccessibilityNodeInfo(View host, AccessibilityNodeInfo info) {
                super.onInitializeAccessibilityNodeInfo(host, info);
                info.setClassName("android.widget.TabWidget");
                for (int i = 0; i < DetTabs.this.labels.length; i++) info.addChild(host, i);
                if (Build.VERSION.SDK_INT >= 19) info.setCollectionInfo(AccessibilityNodeInfo.CollectionInfo.obtain(1, DetTabs.this.labels.length, false));
            }
        });
    }

    private int a11yFocus = -1;
    private int lastSel = 0;
    private final AccessibilityNodeProvider provider = new AccessibilityNodeProvider() {
        @Override public AccessibilityNodeInfo createAccessibilityNodeInfo(int vid) {
            if (vid == View.NO_ID) {
                AccessibilityNodeInfo info = AccessibilityNodeInfo.obtain(DetTabs.this);
                DetTabs.this.onInitializeAccessibilityNodeInfo(info);
                return info;
            }
            if (vid < 0 || vid >= DetTabs.this.labels.length) return null;
            AccessibilityNodeInfo n = AccessibilityNodeInfo.obtain(DetTabs.this, vid);
            n.setPackageName(getContext().getPackageName());
            n.setClassName("android.widget.Button");
            n.setParent(DetTabs.this);
            n.setText(tabSpeech(vid));
            n.setContentDescription(tabSpeech(vid));
            n.setEnabled(true); n.setClickable(true); n.setFocusable(true); n.setVisibleToUser(true);
            boolean sel = selected() == vid;
            n.setSelected(sel);
            if (Build.VERSION.SDK_INT >= 30) n.setStateDescription(sel ? "Selected" : "Not selected");
            if (Build.VERSION.SDK_INT >= 19) n.setCollectionItemInfo(AccessibilityNodeInfo.CollectionItemInfo.obtain(0, 1, vid, 1, false, sel));
            Rect b = tabRect(vid);
            n.setBoundsInParent(b);
            int[] loc = new int[2]; getLocationOnScreen(loc);
            Rect s = new Rect(b); s.offset(loc[0], loc[1]);
            n.setBoundsInScreen(s);
            n.setAccessibilityFocused(a11yFocus == vid);
            n.addAction(AccessibilityNodeInfo.AccessibilityAction.ACTION_CLICK);
            n.addAction(a11yFocus == vid ? AccessibilityNodeInfo.AccessibilityAction.ACTION_CLEAR_ACCESSIBILITY_FOCUS : AccessibilityNodeInfo.AccessibilityAction.ACTION_ACCESSIBILITY_FOCUS);
            return n;
        }
        @Override public boolean performAction(int vid, int action, Bundle args) {
            if (vid == View.NO_ID) return DetTabs.this.performAccessibilityAction(action, args);
            if (vid < 0 || vid >= DetTabs.this.labels.length) return false;
            if (action == AccessibilityNodeInfo.ACTION_CLICK) { if (listener != null) listener.onTab(vid); return true; }
            if (action == AccessibilityNodeInfo.ACTION_ACCESSIBILITY_FOCUS) {
                if (a11yFocus == vid) return false;
                a11yFocus = vid; sendVirtual(vid, AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUSED); invalidate(); return true;
            }
            if (action == AccessibilityNodeInfo.ACTION_CLEAR_ACCESSIBILITY_FOCUS) {
                if (a11yFocus != vid) return false;
                a11yFocus = -1; sendVirtual(vid, AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUS_CLEARED); invalidate(); return true;
            }
            return false;
        }
    };

    private int selected() { return Math.max(0, Math.min(labels.length - 1, Math.round(pos))); }
    private Rect tabRect(int i) { int tw = Math.max(1, getWidth() / labels.length); return new Rect(i * tw, 0, (i + 1) * tw, getHeight()); }
    private String tabSpeech(int i) {
        String b = badges[i];
        return labels[i] + ", tab " + (i + 1) + " of " + labels.length + (b.length() > 0 ? ", " + b : "") + (selected() == i ? ", selected" : "");
    }
    private void sendVirtual(int vid, int type) {
        AccessibilityManager am = (AccessibilityManager) getContext().getSystemService(Context.ACCESSIBILITY_SERVICE);
        if (am == null || !am.isEnabled()) return;
        AccessibilityEvent e = AccessibilityEvent.obtain(type);
        e.setPackageName(getContext().getPackageName()); e.setClassName("android.widget.Button");
        e.setSource(this, vid); e.getText().add(tabSpeech(vid));
        if (getParent() != null) getParent().requestSendAccessibilityEvent(this, e);
    }
    private void announceChange() {
        AccessibilityManager am = (AccessibilityManager) getContext().getSystemService(Context.ACCESSIBILITY_SERVICE);
        if (am != null && am.isEnabled()) sendAccessibilityEvent(AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED);
    }

    void setListener(Listener l) { listener = l; }
    void setPos(float p) { pos = p; invalidate(); int sel = selected(); if (sel != lastSel) { lastSel = sel; announceChange(); } }
    void setBadge(int i, String s) { if (i >= 0 && i < badges.length && !badges[i].equals(s)) { badges[i] = s; invalidate(); announceChange(); } }

    @Override protected void onMeasure(int w, int h) { setMeasuredDimension(resolveSize(DetUi.dp(getContext(), 200), w), DetUi.dp(getContext(), 48)); }

    @Override protected void onDraw(Canvas c) {
        Context ctx = getContext();
        float w = getWidth(), h = getHeight(), tw = w / labels.length;
        c.drawRect(0, h - DetUi.dp(ctx, 1), w, h, line);
        for (int i = 0; i < labels.length; i++) {
            float near = 1f - Math.min(1f, Math.abs(pos - i));
            tp.setTextSize(DetUi.spPx(ctx, 14)); bp.setTextSize(DetUi.spPx(ctx, 11));
            tp.setColor(DetUi.blend(MainActivity.MUT, MainActivity.TXT, near));
            String lab = labels[i], bad = badges[i];
            float avail = tw - DetUi.dp(ctx, 8), gap = DetUi.dp(ctx, 4);
            float lw = tp.measureText(lab), bw = bad.length() > 0 ? bp.measureText(bad) : 0;
            if (bw > 0 && lw + gap + bw > avail) bw = 0;
            if (lw > avail) { lab = TextUtils.ellipsize(lab, tp, avail, TextUtils.TruncateAt.END).toString(); lw = tp.measureText(lab); }
            float total = lw + (bw > 0 ? gap + bw : 0);
            float x = i * tw + (tw - total) / 2f, by = h / 2f - (tp.ascent() + tp.descent()) / 2f - DetUi.dp(ctx, 1);
            c.drawText(lab, x, by, tp);
            if (bw > 0) c.drawText(bad, x + lw + gap, by, bp);
        }
        float iw = Math.min(tw * 0.55f, DetUi.dp(ctx, 56)), ih = DetUi.dp(ctx, 3);
        float cx = (pos + 0.5f) * tw;
        r.set(cx - iw / 2f, h - ih - DetUi.dp(ctx, 1), cx + iw / 2f, h - DetUi.dp(ctx, 1));
        ind.setShader(new LinearGradient(r.left, 0, r.right, 0, MainActivity.ACC, MainActivity.ACC2, Shader.TileMode.CLAMP));
        c.drawRoundRect(r, ih / 2f, ih / 2f, ind);
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        if (e.getAction() == MotionEvent.ACTION_DOWN) { downX = e.getX(); return true; }
        if (e.getAction() == MotionEvent.ACTION_UP) {
            if (Math.abs(e.getX() - downX) < DetUi.dp(getContext(), 24) && listener != null) {
                int i = (int) (e.getX() / (getWidth() / (float) labels.length));
                if (i < 0) i = 0; if (i >= labels.length) i = labels.length - 1;
                performClick(); listener.onTab(i);
            }
            return true;
        }
        return true;
    }
    @Override public boolean performClick() { return super.performClick(); }
}
