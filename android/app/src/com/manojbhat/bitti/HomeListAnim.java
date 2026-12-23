// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.animation.ObjectAnimator;
import android.content.Context;
import android.view.View;
import android.view.ViewTreeObserver;
import android.widget.AbsListView;
import android.widget.Adapter;
import android.widget.ListView;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;

/**
 * FLIP animation for the torrent ListView (R12). Usage, always on the UI thread:
 * <pre>
 *   HomeListAnim anim = new HomeListAnim(lv);          // once, after lv.setAdapter(...)
 *   anim.run(new Runnable() { public void run() { ...change the data...; adapter.notifyDataSetChanged(); } });
 *   // or: anim.capture(); ...notifyDataSetChanged(); anim.play();
 *   anim.removeAnimated(id, new Runnable() { ... apply the removal and notifyDataSetChanged ... });   // fade the row, then close the gap
 * </pre>
 * It animates only when the order or the number of rows changed (never for pure progress updates), only while the list is idle,
 * at most 40 rows, never on the first fill, and never when the animation scale is off (UiMotion.dur returns 0).
 * Rows that moved slide from their old position (translationY), new rows fade in with a 12 dp slide, rows below a removed row
 * glide up. The adapter must report stable ids (getItemId). The constructor installs this class as the list's OnScrollListener
 * (it forwards to a listener set earlier through {@link #setForward}).
 */
final class HomeListAnim {
    private static final int MAX_ROWS = 40;
    private final ListView lv;
    private final float d;
    private final HashMap<Long, Integer> oldTops = new HashMap<Long, Integer>();
    private final HashSet<Long> oldAll = new HashSet<Long>();
    private final List<Animator> running = new ArrayList<Animator>();
    private long oldSig; private int oldCount = -1;
    private boolean captured;
    private View removing;
    private int scrollState = AbsListView.OnScrollListener.SCROLL_STATE_IDLE;
    private AbsListView.OnScrollListener forward;

    HomeListAnim(ListView list) {
        lv = list; d = list.getResources().getDisplayMetrics().density;
        lv.setOnScrollListener(new AbsListView.OnScrollListener() {
            public void onScrollStateChanged(AbsListView v, int s) { scrollState = s; if (forward != null) forward.onScrollStateChanged(v, s); }
            public void onScroll(AbsListView v, int f, int vc, int tc) { if (forward != null) forward.onScroll(v, f, vc, tc); }
        });
    }
    void setForward(AbsListView.OnScrollListener l) { forward = l; }

    /** Convenience: capture, run the change (which must call notifyDataSetChanged), play. */
    void run(Runnable change) { capture(); change.run(); play(); }

    /** Snapshot of the visible rows (by stable id) and of the whole order. Call just before notifyDataSetChanged. */
    void capture() {
        oldTops.clear(); oldAll.clear(); captured = false;
        Adapter ad = lv.getAdapter();
        if (ad == null) { oldCount = -1; return; }
        oldCount = ad.getCount(); oldSig = signature(ad);
        for (int i = 0; i < oldCount; i++) oldAll.add(ad.getItemId(i));
        int first = lv.getFirstVisiblePosition();
        for (int i = 0; i < lv.getChildCount(); i++) {
            View ch = lv.getChildAt(i); int pos = first + i;
            if (pos < 0 || pos >= oldCount) continue;
            oldTops.put(ad.getItemId(pos), ch.getTop() + Math.round(ch.getTranslationY()));
        }
        cancelRunning();
        captured = true;
    }

    private static long signature(Adapter ad) {
        long h = 1125899906842597L;
        for (int i = 0, n = ad.getCount(); i < n; i++) h = 31 * h + ad.getItemId(i);
        return h;
    }

    /** Call right after notifyDataSetChanged. Plays in a pre-draw pass, so there is no flash of the final layout. */
    void play() {
        if (!captured) return;
        captured = false;
        final Adapter ad = lv.getAdapter();
        if (ad == null || oldCount <= 0 || UiMotion.dur(lv.getContext(), 1) == 0) return;
        if (ad.getCount() == oldCount && signature(ad) == oldSig) return;           // progress-only update
        if (scrollState != AbsListView.OnScrollListener.SCROLL_STATE_IDLE) return;  // do not fight a fling or a drag
        if (!lv.isAttachedToWindow() || lv.getVisibility() != View.VISIBLE) return;
        final HashMap<Long, Integer> tops = new HashMap<Long, Integer>(oldTops);
        final HashSet<Long> all = new HashSet<Long>(oldAll);
        final ViewTreeObserver vto = lv.getViewTreeObserver();
        vto.addOnPreDrawListener(new ViewTreeObserver.OnPreDrawListener() {
            public boolean onPreDraw() {
                ViewTreeObserver o = lv.getViewTreeObserver();
                if (o.isAlive()) o.removeOnPreDrawListener(this);
                animate(ad, tops, all);
                return true;
            }
        });
    }

    private void animate(Adapter ad, HashMap<Long, Integer> tops, HashSet<Long> all) {
        int n = lv.getChildCount(), first = lv.getFirstVisiblePosition(), count = ad.getCount();
        // a filter or page change replaces nearly every row: no animation then
        int shared = 0;
        for (int i = 0; i < n; i++) { int pos = first + i; if (pos >= 0 && pos < count && tops.containsKey(ad.getItemId(pos))) shared++; }
        if (shared == 0 || n > MAX_ROWS * 2) return;
        Context ctx = lv.getContext();
        long moveMs = UiMotion.dur(ctx, 280), enterMs = UiMotion.dur(ctx, 240);
        float maxShift = lv.getHeight();
        int started = 0;
        for (int i = 0; i < n && started < MAX_ROWS; i++) {
            int pos = first + i; if (pos < 0 || pos >= count) continue;
            long id = ad.getItemId(pos);
            final View ch = lv.getChildAt(i);
            Integer ot = tops.get(id);
            if (ot != null) {
                float delta = ot - ch.getTop();
                if (Math.abs(delta) < 2) continue;
                delta = Math.max(-maxShift, Math.min(maxShift, delta));
                ch.setTranslationY(delta);
                ObjectAnimator a = ObjectAnimator.ofFloat(ch, View.TRANSLATION_Y, delta, 0f);
                a.setDuration(moveMs); a.setInterpolator(UiMotion.EMPH_DECEL);
                track(a, ch); a.start(); started++;
            } else if (!all.contains(id)) {
                ch.setAlpha(0f); ch.setTranslationY(12 * d);
                ch.animate().alpha(1f).translationY(0f).setDuration(enterMs).setInterpolator(UiMotion.EMPH_DECEL).setListener(new AnimatorListenerAdapter() {
                    @Override public void onAnimationEnd(Animator a) { ch.setAlpha(1f); ch.setTranslationY(0f); }
                    @Override public void onAnimationCancel(Animator a) { ch.setAlpha(1f); ch.setTranslationY(0f); }
                }).start(); started++;
            }
        }
    }

    private void track(final Animator a, final View ch) {
        running.add(a);
        a.addListener(new AnimatorListenerAdapter() {
            @Override public void onAnimationEnd(Animator x) { ch.setTranslationY(0f); running.remove(a); }
            @Override public void onAnimationCancel(Animator x) { ch.setTranslationY(0f); running.remove(a); }
        });
    }

    private void cancelRunning() {
        List<Animator> copy = new ArrayList<Animator>(running); running.clear();
        for (Animator a : copy) a.cancel();
        for (int i = 0; i < lv.getChildCount(); i++) { View ch = lv.getChildAt(i); if (ch == removing) continue; ch.animate().cancel(); ch.setAlpha(1f); }
    }

    /**
     * Removal (also used by swipe-to-remove and undo): fades the row with the given stable id out and slides it a little to the side,
     * then runs apply (which must remove the data and call notifyDataSetChanged) with the FLIP pass closing the gap.
     * If the row is not visible or animations are off, apply runs at once.
     */
    void removeAnimated(long id, final Runnable apply) {
        Adapter ad = lv.getAdapter(); View target = null;
        if (ad != null) {
            int first = lv.getFirstVisiblePosition();
            for (int i = 0; i < lv.getChildCount(); i++) { int pos = first + i; if (pos < ad.getCount() && ad.getItemId(pos) == id) { target = lv.getChildAt(i); break; } }
        }
        long ms = UiMotion.dur(lv.getContext(), 160);
        if (target == null || ms == 0 || scrollState != AbsListView.OnScrollListener.SCROLL_STATE_IDLE) { run(apply); return; }
        final View v = target; removing = v;
        v.animate().alpha(0f).translationX(-24 * d).setDuration(ms).setInterpolator(UiMotion.EMPH_ACCEL).setListener(new AnimatorListenerAdapter() {
            boolean done;
            private void finish() {
                if (done) return; done = true; removing = null;
                v.setAlpha(1f); v.setTranslationX(0f);
                run(apply);
            }
            @Override public void onAnimationEnd(Animator a) { finish(); }
            @Override public void onAnimationCancel(Animator a) { finish(); }
        }).start();
    }
}
