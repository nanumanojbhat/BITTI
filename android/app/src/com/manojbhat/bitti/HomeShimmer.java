// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Shader;
import android.os.SystemClock;
import android.view.View;

/** Loading skeleton for search results: a few placeholder cards with a moving highlight. */
final class HomeShimmer extends View {
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG), sh = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF rf = new RectF();
    private final Matrix m = new Matrix();
    private final float d;
    private Shader grad;
    private int gradVer = -1;
    HomeShimmer(Context c) { super(c); d = c.getResources().getDisplayMetrics().density; setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO); }
    @Override protected void onMeasure(int ws, int hs) { setMeasuredDimension(MeasureSpec.getSize(ws), (int) (4 * 96 * d + 16 * d)); }
    @Override protected void onSizeChanged(int w, int h, int ow, int oh) { grad = null; }
    /** Highlight is white on dark themes and black on Light, derived from Theme.RIPPLE at use (never cached across a theme switch). */
    private void ensureShader(int w) {
        if (grad != null && gradVer == Theme.version()) return;
        gradVer = Theme.version();
        int hi = Ui.alpha(Theme.RIPPLE, 0x14), lo = Ui.alpha(Theme.RIPPLE, 0);
        grad = new LinearGradient(0, 0, w * 0.5f, 0, new int[]{lo, hi, lo}, null, Shader.TileMode.CLAMP); sh.setShader(grad);
    }
    @Override protected void onDraw(Canvas c) {
        float w = getWidth();
        ensureShader((int) w);
        for (int i = 0; i < 4; i++) {
            float top = 8 * d + i * 96 * d, l = 12 * d, r = w - 12 * d;
            p.setColor(MainActivity.SURF); rf.set(l, top, r, top + 88 * d); c.drawRoundRect(rf, 14 * d, 14 * d, p);
            p.setColor(MainActivity.SURF2);
            rf.set(l + 14 * d, top + 16 * d, r - 70 * d, top + 28 * d); c.drawRoundRect(rf, 6 * d, 6 * d, p);
            rf.set(l + 14 * d, top + 36 * d, r - 150 * d, top + 48 * d); c.drawRoundRect(rf, 6 * d, 6 * d, p);
            rf.set(l + 14 * d, top + 60 * d, l + 90 * d, top + 74 * d); c.drawRoundRect(rf, 7 * d, 7 * d, p);
            rf.set(r - 64 * d, top + 52 * d, r - 14 * d, top + 76 * d); c.drawRoundRect(rf, 12 * d, 12 * d, p);
        }
        if (UiMotion.enabled()) {
            float phase = (SystemClock.uptimeMillis() % 1400) / 1400f;
            m.setTranslate(-w * 0.5f + phase * w * 1.5f, 0); grad.setLocalMatrix(m);
            c.drawRect(0, 0, w, getHeight(), sh);
            postInvalidateOnAnimation();
        }
    }
}
