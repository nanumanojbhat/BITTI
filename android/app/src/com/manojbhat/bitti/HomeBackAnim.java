// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.app.Activity;
import android.os.Build;
import android.util.Log;
import android.view.View;
import android.window.BackEvent;
import android.window.OnBackAnimationCallback;
import android.window.OnBackInvokedCallback;
import android.window.OnBackInvokedDispatcher;

/**
 * In-app back handling for MainActivity (R3). The callback is registered only while the activity can really consume back
 * (selection, filter row, a non-list page, onboarding). At the root list it is unregistered, so the system plays its
 * back-to-home animation. On API 34+ a back swipe that returns to another page is animated here: the current page shrinks to
 * 94 percent, slides about 24 dp towards the swipe and fades, while the page underneath becomes visible; cancel animates back.
 */
final class HomeBackAnim {
    interface Host {
        /** True while back must be consumed in-app (selection, filter row, non-list page, onboarding). */
        boolean backConsumes();
        /** The page that will be left by back, or null when back only closes something inside the page. */
        View backCurrent();
        /** The page that back returns to, or null (no page change, so no gesture animation). */
        View backUnder();
        /** Perform the back action. animated=false after a gesture that already animated the page change. */
        void backCommit(boolean animated);
        /** The gesture was cancelled: hide the page underneath again (it was made visible for the gesture). */
        void backRestore();
    }

    private final Activity a;
    private final Host h;
    private final float d;
    private OnBackInvokedCallback cb;
    private boolean registered = false;
    private boolean started = false;
    private View cur, under;
    private int dir = 1;

    HomeBackAnim(Activity a, Host h) { this.a = a; this.h = h; d = a.getResources().getDisplayMetrics().density; }

    boolean registered() { return registered; }

    /** Call after every state change that can change backConsumes(). */
    void update() {
        if (Build.VERSION.SDK_INT < 33) return;
        boolean want = h.backConsumes();
        if (want == registered) return;
        OnBackInvokedDispatcher disp = a.getOnBackInvokedDispatcher();
        if (want) {
            if (cb == null) cb = Build.VERSION.SDK_INT >= 34 ? makeAnimCallback() : makePlainCallback();
            disp.registerOnBackInvokedCallback(OnBackInvokedDispatcher.PRIORITY_DEFAULT, cb);
            registered = true;
            Log.d("BITTI/back", "back callback registered");
        } else {
            if (cb != null) disp.unregisterOnBackInvokedCallback(cb);
            registered = false; reset(false);
            Log.d("BITTI/back", "back callback unregistered (system animation active)");
        }
    }

    private OnBackInvokedCallback makePlainCallback() {
        return new OnBackInvokedCallback() { public void onBackInvoked() { h.backCommit(true); } };
    }

    private OnBackInvokedCallback makeAnimCallback() {
        return new OnBackAnimationCallback() {
            @Override public void onBackStarted(BackEvent e) {
                reset(false);
                if (!UiMotion.enabled()) return;
                cur = h.backCurrent(); under = h.backUnder();
                if (cur == null || under == null) { cur = null; under = null; return; }
                dir = e.getSwipeEdge() == BackEvent.EDGE_LEFT ? 1 : -1;
                under.setVisibility(View.VISIBLE); under.setAlpha(1f); under.setScaleX(0.97f); under.setScaleY(0.97f);
                started = true;
            }
            @Override public void onBackProgressed(BackEvent e) {
                if (!started || cur == null) return;
                float pr = Math.max(0f, Math.min(1f, e.getProgress()));
                float s = 1f - 0.06f * pr;
                cur.setScaleX(s); cur.setScaleY(s); cur.setTranslationX(dir * 24 * d * pr); cur.setAlpha(1f - 0.35f * pr);
                float us = 0.97f + 0.03f * pr; under.setScaleX(us); under.setScaleY(us);
            }
            @Override public void onBackCancelled() {
                if (!started) return;
                final View c = cur, u = under; started = false; cur = null; under = null;
                long dur = UiMotion.dur(a, 180);
                if (c != null) c.animate().scaleX(1f).scaleY(1f).translationX(0).alpha(1f).setInterpolator(UiMotion.STD).setDuration(dur).start();
                if (u == null) return;
                u.animate().scaleX(1f).scaleY(1f).setInterpolator(UiMotion.STD).setDuration(dur)
                    .withEndAction(new Runnable() { public void run() { h.backRestore(); } }).start();
            }
            @Override public void onBackInvoked() {
                if (!started) { h.backCommit(true); return; }
                final View c = cur, u = under; final int dr = dir; started = false; cur = null; under = null;
                long dur = UiMotion.dur(a, 140);
                final Runnable fin = new Runnable() { public void run() {
                    if (c != null) { c.setScaleX(1f); c.setScaleY(1f); c.setTranslationX(0); c.setAlpha(1f); }
                    if (u != null) { u.setScaleX(1f); u.setScaleY(1f); u.setAlpha(1f); }
                    h.backCommit(false);
                } };
                if (dur == 0 || c == null) { fin.run(); return; }
                c.animate().alpha(0f).translationX(dr * 56 * d).setInterpolator(UiMotion.EMPH_ACCEL).setDuration(dur).withEndAction(fin).start();
            }
        };
    }

    /** Clears any transform left on the pages by an interrupted gesture. */
    private void reset(boolean keepUnder) {
        started = false;
        if (cur != null) { cur.animate().cancel(); cur.setScaleX(1f); cur.setScaleY(1f); cur.setTranslationX(0); cur.setAlpha(1f); }
        if (under != null && !keepUnder) { under.animate().cancel(); under.setScaleX(1f); under.setScaleY(1f); }
        cur = null; under = null;
    }
}
