// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.view.View;
import android.view.ViewGroup;

/** Flow grid: columns follow the width; children tagged "wide" take a full row; cards in a row share one height. */
final class DetGrid extends ViewGroup {
    private int[] xs = new int[0], ys = new int[0];
    private final int gap;

    DetGrid(Context c) { super(c); gap = DetUi.dp(c, 8); }

    @Override protected void onMeasure(int ws, int hs) {
        int W = MeasureSpec.getSize(ws), n = getChildCount();
        int cols = Math.max(2, Math.min(4, (W + gap) / (DetUi.dp(getContext(), 150) + gap)));
        int colW = (W - (cols - 1) * gap) / cols;
        if (xs.length != n) { xs = new int[n]; ys = new int[n]; }
        int y = 0, i = 0;
        while (i < n) {
            View v = getChildAt(i);
            if (v.getVisibility() == GONE) { i++; continue; }
            if ("wide".equals(v.getTag())) {
                v.measure(MeasureSpec.makeMeasureSpec(W, MeasureSpec.EXACTLY), MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED));
                xs[i] = 0; ys[i] = y; y += v.getMeasuredHeight() + gap; i++; continue;
            }
            int start = i, cnt = 0, rowH = 0;
            while (i < n && cnt < cols) {
                View c = getChildAt(i);
                if (c.getVisibility() == GONE) { i++; continue; }
                if ("wide".equals(c.getTag())) break;
                c.measure(MeasureSpec.makeMeasureSpec(colW, MeasureSpec.EXACTLY), MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED));
                rowH = Math.max(rowH, c.getMeasuredHeight()); cnt++; i++;
            }
            int k = 0;
            for (int j = start; j < i; j++) {
                View c = getChildAt(j);
                if (c.getVisibility() == GONE) continue;
                c.measure(MeasureSpec.makeMeasureSpec(colW, MeasureSpec.EXACTLY), MeasureSpec.makeMeasureSpec(rowH, MeasureSpec.EXACTLY));
                xs[j] = k * (colW + gap); ys[j] = y; k++;
            }
            y += rowH + gap;
        }
        setMeasuredDimension(W, Math.max(0, y - gap));
    }

    @Override protected void onLayout(boolean ch, int l, int t, int r, int b) {
        for (int i = 0; i < getChildCount(); i++) {
            View v = getChildAt(i);
            if (v.getVisibility() == GONE) continue;
            v.layout(xs[i], ys[i], xs[i] + v.getMeasuredWidth(), ys[i] + v.getMeasuredHeight());
        }
    }
}
