// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.animation.ValueAnimator;
import android.app.Activity;
import android.app.Dialog;
import android.content.Context;
import android.content.DialogInterface;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.GradientDrawable;
import android.os.Build;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.view.inputmethod.InputMethodManager;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

/**
 * The one themed bottom sheet for BITTI (UX_PLAN R1/R17/S14).
 *
 * FROZEN API (WP-SET consumes it):
 *   UiSheet.Handle h = UiSheet.show(Activity a, View content, String title);
 *   h.dismiss();
 * Additions that do not change the above: show(a, content, title, footer), Handle.isShowing(), setOnDismiss(Runnable),
 * setCancelable(boolean), setTitle(String), setContent(View), setFooter(View), showKeyboard(View), hideKeyboard().
 *
 * Behaviour: a Dialog window that is laid out edge to edge (setDecorFitsSystemWindows(false) on API 30+), SOFT_INPUT_ADJUST_RESIZE,
 * its own inset handling (left/top/right = system bars + cutout, bottom = max(navigation bar, IME)), width capped at 520 dp and
 * centred, content inside a ScrollView so the sheet never grows past (display height - top inset - 48 dp), an optional fixed footer
 * that stays above the keyboard, scrim from Theme.SCRIM, slide in/out with UiMotion (instant when animations are off).
 * The content View must be created with the Activity context. Call from the UI thread.
 */
final class UiSheet {
    private UiSheet() {}

    /** Returned by show(). */
    static final class Handle {
        private final Activity act;
        private final Dialog dlg;
        private final FrameLayout root;
        private final LinearLayout column;
        private final TextView titleView;
        private final ScrollView scroll;
        private final FrameLayout footerHolder;
        private Runnable onDismiss;
        private boolean closing, dismissed, cancelable = true;
        private int curBottom;

        private Handle(Activity a, Dialog d, FrameLayout root, LinearLayout column, TextView title, ScrollView scroll, FrameLayout footerHolder) {
            this.act = a; this.dlg = d; this.root = root; this.column = column; this.titleView = title; this.scroll = scroll; this.footerHolder = footerHolder;
        }

        boolean isShowing() { return dlg.isShowing() && !closing; }

        /** Runs once after the sheet has left the screen, whichever way it closed (dismiss(), back, tap outside). */
        void setOnDismiss(Runnable r) { onDismiss = r; }

        void setCancelable(boolean c) { cancelable = c; }

        void setTitle(String t) {
            if (t == null || t.length() == 0) titleView.setVisibility(View.GONE);
            else { titleView.setText(t); titleView.setVisibility(View.VISIBLE); }
        }

        /** Replaces the scrolling content. */
        void setContent(View v) {
            scroll.removeAllViews();
            if (v != null) { detach(v); scroll.addView(v, new ViewGroup.LayoutParams(-1, -2)); }
            scroll.scrollTo(0, 0);
        }

        /** Replaces (or with null removes) the fixed footer that stays above the keyboard. */
        void setFooter(View v) {
            footerHolder.removeAllViews();
            if (v == null) footerHolder.setVisibility(View.GONE);
            else { detach(v); footerHolder.addView(v, new FrameLayout.LayoutParams(-1, -2)); footerHolder.setVisibility(View.VISIBLE); }
        }

        /** Focuses `v` and shows the soft keyboard. */
        void showKeyboard(final View v) {
            v.requestFocus();
            v.postDelayed(new Runnable() { public void run() {
                try { ((InputMethodManager) act.getSystemService(Context.INPUT_METHOD_SERVICE)).showSoftInput(v, InputMethodManager.SHOW_IMPLICIT); } catch (Throwable ignored) { }
            } }, 120);
        }

        void hideKeyboard() {
            try { ((InputMethodManager) act.getSystemService(Context.INPUT_METHOD_SERVICE)).hideSoftInputFromWindow(root.getWindowToken(), 0); } catch (Throwable ignored) { }
        }

        /** Slides the sheet out (immediately when animations are off) and closes it. Safe to call twice. */
        void dismiss() {
            if (closing || dismissed) return;
            closing = true;
            hideKeyboard();
            long d = UiMotion.dur(act, 200);
            if (d <= 0 || !dlg.isShowing() || column.getHeight() == 0) { finish(); return; }
            column.animate().translationY(column.getHeight()).setDuration(d).setInterpolator(UiMotion.EMPH_ACCEL)
                    .setListener(new AnimatorListenerAdapter() { public void onAnimationEnd(Animator a) { finish(); } }).start();
            fadeDim(0f, d);
        }

        private void finish() {
            if (dismissed) return;
            dismissed = true;
            try { if (dlg.isShowing()) dlg.dismiss(); } catch (Throwable ignored) { }
            fire();
        }

        private void fire() { Runnable r = onDismiss; onDismiss = null; if (r != null) { try { r.run(); } catch (Throwable ignored) { } } }

        private void fadeDim(float to, long d) {
            final Window w = dlg.getWindow();
            if (w == null) return;
            final float from = Color.alpha(Theme.SCRIM) / 255f;
            float a0 = to == 0f ? from : 0f, a1 = to == 0f ? 0f : from;
            if (d <= 0) { w.setDimAmount(a1); return; }
            ValueAnimator va = ValueAnimator.ofFloat(a0, a1); va.setDuration(d);
            va.addUpdateListener(new ValueAnimator.AnimatorUpdateListener() { public void onAnimationUpdate(ValueAnimator v) { w.setDimAmount((Float) v.getAnimatedValue()); } });
            va.start();
        }

        private void applyInsets(int l, int t, int r, int b) {
            root.setPadding(l, t, r, 0);
            curBottom = b;
            column.setPadding(0, 0, 0, b);
        }
    }

    /** Vertical LinearLayout whose width never exceeds `cap` px (the FrameLayout parent centres it). */
    private static final class CappedColumn extends LinearLayout {
        private final int cap;
        CappedColumn(Context c, int cap) { super(c); this.cap = cap; }
        @Override protected void onMeasure(int wSpec, int hSpec) {
            int size = MeasureSpec.getSize(wSpec);
            if (MeasureSpec.getMode(wSpec) != MeasureSpec.UNSPECIFIED && size > cap) wSpec = MeasureSpec.makeMeasureSpec(cap, MeasureSpec.EXACTLY);
            super.onMeasure(wSpec, hSpec);
        }
    }

    private static void detach(View v) {
        if (v.getParent() instanceof ViewGroup) ((ViewGroup) v.getParent()).removeView(v);
    }

    /** FROZEN: shows `content` in a themed bottom sheet with `title` (null or empty for none). */
    static Handle show(Activity a, View content, String title) { return show(a, content, title, null); }

    /** Same, with a fixed footer (action buttons) that never scrolls away and rides above the keyboard. */
    static Handle show(final Activity a, View content, String title, View footer) {
        final Context c = a;
        final Handle[] hh = new Handle[1];
        final Dialog dlg = new Dialog(a, Theme.isLight() ? android.R.style.Theme_DeviceDefault_Light_Dialog_NoActionBar : android.R.style.Theme_DeviceDefault_Dialog_NoActionBar) {
            // Back (key or predictive-back callback on API 33+) slides the sheet out instead of cutting it.
            @Override public void onBackPressed() { if (hh[0] != null) { if (hh[0].cancelable) hh[0].dismiss(); } else super.onBackPressed(); }
        };
        dlg.requestWindowFeature(Window.FEATURE_NO_TITLE);

        final FrameLayout root = new FrameLayout(c);
        root.setClipChildren(false);
        // Tap on the scrim closes the sheet.
        root.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { if (hh[0] != null && hh[0].cancelable) hh[0].dismiss(); } });
        root.setContentDescription("Close");

        final LinearLayout column = new CappedColumn(c, Ui.dp(c, 520));
        column.setOrientation(LinearLayout.VERTICAL);
        float r = Ui.dpf(c, 22);
        GradientDrawable bg = new GradientDrawable(); bg.setColor(MainActivity.SURF);
        bg.setCornerRadii(new float[]{r, r, r, r, 0, 0, 0, 0});
        column.setBackground(bg);
        column.setClickable(true); // swallow taps so they do not reach the scrim
        column.setElevation(Ui.dpf(c, 8));

        View grab = new View(c); grab.setBackground(Ui.rounded(c, MainActivity.SURF2, 2));
        LinearLayout.LayoutParams gp = Ui.lp(c, 36, 4, 0, 0, 8, 0, 4); gp.gravity = Gravity.CENTER_HORIZONTAL;
        column.addView(grab, gp);
        grab.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);

        TextView tt = Ui.tv(c, title == null ? "" : title, 17, MainActivity.TXT, true);
        tt.setMaxLines(2); tt.setEllipsize(TextUtils.TruncateAt.END);
        if (Build.VERSION.SDK_INT >= 28) tt.setAccessibilityHeading(true);
        column.addView(tt, Ui.lp(c, -1, -2, 0, 20, 8, 20, 6));
        if (title == null || title.length() == 0) tt.setVisibility(View.GONE);

        ScrollView sv = new ScrollView(c);
        sv.setOverScrollMode(View.OVER_SCROLL_NEVER); sv.setFillViewport(false); sv.setClipToPadding(false);
        column.addView(sv, new LinearLayout.LayoutParams(-1, -2));
        if (content != null) { detach(content); sv.addView(content, new ViewGroup.LayoutParams(-1, -2)); }

        FrameLayout fh = new FrameLayout(c);
        column.addView(fh, new LinearLayout.LayoutParams(-1, -2));
        fh.setVisibility(View.GONE);

        // Width cap 520 dp, centred, bottom aligned; the 48 dp top margin keeps the sheet below the status bar region.
        FrameLayout.LayoutParams cp = new FrameLayout.LayoutParams(-1, -2, Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL);
        cp.topMargin = Ui.dp(c, 48);
        root.addView(column, cp);

        final Handle h = new Handle(a, dlg, root, column, tt, sv, fh);
        hh[0] = h;
        if (footer != null) h.setFooter(footer);

        dlg.setContentView(root, new ViewGroup.LayoutParams(-1, -1));
        Window w = dlg.getWindow();
        if (w != null) {
            w.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
            w.setLayout(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT);
            w.addFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND);
            w.setDimAmount(0f);
            w.setWindowAnimations(0);
            w.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
            if (Build.VERSION.SDK_INT >= 30) w.setDecorFitsSystemWindows(false);
            else w.addFlags(WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN);
            if (Build.VERSION.SDK_INT >= 29) { try { w.setNavigationBarContrastEnforced(false); w.setStatusBarContrastEnforced(false); } catch (Throwable ignored) { } }
            w.setNavigationBarColor(Color.TRANSPARENT); w.setStatusBarColor(Color.TRANSPARENT);
        }
        root.setOnApplyWindowInsetsListener(new View.OnApplyWindowInsetsListener() {
            public WindowInsets onApplyWindowInsets(View v, WindowInsets in) { insets(h, in); return in; }
        });
        root.setFitsSystemWindows(false);

        dlg.setCanceledOnTouchOutside(false); // the scrim click handler above does it, so the animation runs
        dlg.setOnDismissListener(new DialogInterface.OnDismissListener() { public void onDismiss(DialogInterface d) { h.closing = true; h.dismissed = true; h.fire(); } });

        try { dlg.show(); } catch (Throwable t) { h.dismissed = true; return h; }
        root.requestApplyInsets();

        // Entrance: slide up with the emphasised decelerate curve.
        long d = UiMotion.dur(c, 300);
        if (d > 0) {
            column.setVisibility(View.INVISIBLE);
            column.post(new Runnable() { public void run() {
                column.setTranslationY(column.getHeight() > 0 ? column.getHeight() : Ui.dp(a, 300));
                column.setVisibility(View.VISIBLE);
                column.animate().translationY(0).setDuration(UiMotion.dur(a, 300)).setInterpolator(UiMotion.EMPH_DECEL).setListener(null).start();
            } });
            h.fadeDim(1f, d);
        } else h.fadeDim(1f, 0);
        return h;
    }

    @SuppressWarnings("deprecation")
    private static void insets(Handle h, WindowInsets in) {
        int l, t, r, b;
        if (Build.VERSION.SDK_INT >= 30) {
            android.graphics.Insets bars = in.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            android.graphics.Insets ime = in.getInsets(WindowInsets.Type.ime());
            l = bars.left; t = bars.top; r = bars.right; b = Math.max(bars.bottom, ime.bottom);
        } else {
            l = in.getSystemWindowInsetLeft(); t = in.getSystemWindowInsetTop(); r = in.getSystemWindowInsetRight(); b = in.getSystemWindowInsetBottom();
            if (Build.VERSION.SDK_INT >= 28) {
                android.view.DisplayCutout dc = in.getDisplayCutout();
                if (dc != null) { l = Math.max(l, dc.getSafeInsetLeft()); r = Math.max(r, dc.getSafeInsetRight()); t = Math.max(t, dc.getSafeInsetTop()); }
            }
        }
        h.applyInsets(l, t, r, b);
    }
}
