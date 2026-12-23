// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.view.View;
import android.view.ViewGroup;

/** Two children: portrait = stacked (left on top, right takes the rest); landscape = side by side. */
final class DetSplit extends ViewGroup {
    interface Mode { void onMode(boolean landscape); }
    private boolean land, modeKnown;
    private Mode mode;
    private int leftW;

    DetSplit(Context c) { super(c); }
    void setMode(Mode m) { mode = m; }
    boolean isLandscape() { return land; }

    @Override protected void onMeasure(int ws, int hs) {
        int W = MeasureSpec.getSize(ws), H = MeasureSpec.getSize(hs);
        boolean nl = W > H * 1.1f && W >= DetUi.dp(getContext(), 520);
        View a = getChildAt(0), b = getChildAt(1);
        if (nl) {
            leftW = Math.max(DetUi.dp(getContext(), 280), Math.min((int) (W * 0.42f), DetUi.dp(getContext(), 400)));
            a.measure(MeasureSpec.makeMeasureSpec(leftW, MeasureSpec.EXACTLY), MeasureSpec.makeMeasureSpec(H, MeasureSpec.EXACTLY));
            b.measure(MeasureSpec.makeMeasureSpec(W - leftW, MeasureSpec.EXACTLY), MeasureSpec.makeMeasureSpec(H, MeasureSpec.EXACTLY));
        } else {
            a.measure(MeasureSpec.makeMeasureSpec(W, MeasureSpec.EXACTLY), MeasureSpec.makeMeasureSpec((int) (H * 0.6f), MeasureSpec.AT_MOST));
            int rest = Math.max(0, H - a.getMeasuredHeight());
            b.measure(MeasureSpec.makeMeasureSpec(W, MeasureSpec.EXACTLY), MeasureSpec.makeMeasureSpec(rest, MeasureSpec.EXACTLY));
        }
        setMeasuredDimension(W, H);
        if (!modeKnown || nl != land) {
            land = nl; modeKnown = true;
            if (mode != null) post(new Runnable() { public void run() { if (mode != null) mode.onMode(land); } });
        }
    }

    @Override protected void onLayout(boolean ch, int l, int t, int r, int bt) {
        View a = getChildAt(0), b = getChildAt(1);
        if (land) { a.layout(0, 0, a.getMeasuredWidth(), a.getMeasuredHeight()); b.layout(a.getMeasuredWidth(), 0, a.getMeasuredWidth() + b.getMeasuredWidth(), b.getMeasuredHeight()); }
        else { a.layout(0, 0, a.getMeasuredWidth(), a.getMeasuredHeight()); b.layout(0, a.getMeasuredHeight(), b.getMeasuredWidth(), a.getMeasuredHeight() + b.getMeasuredHeight()); }
    }
}
