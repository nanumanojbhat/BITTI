// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Shader;
import android.view.View;

/** Thin rounded progress bar. */
final class DetBar extends View {
    private float v;
    private int color = MainActivity.ACC;
    private boolean grad;
    private final Paint trackP = new Paint(Paint.ANTI_ALIAS_FLAG), fillP = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF r = new RectF();

    DetBar(Context c) { super(c); trackP.setColor(MainActivity.SURF2); }

    void setTrack(int c) { trackP.setColor(c); invalidate(); }
    void set(float value, int col, boolean gradient) {
        if (value < 0 || Float.isNaN(value)) value = 0; if (value > 1) value = 1;
        if (value != v || col != color || gradient != grad) { v = value; color = col; grad = gradient; invalidate(); }
    }

    @Override protected void onMeasure(int w, int h) { setMeasuredDimension(resolveSize(DetUi.dp(getContext(), 100), w), resolveSize(DetUi.dp(getContext(), 6), h)); }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight(), rad = h / 2f;
        r.set(0, 0, w, h); c.drawRoundRect(r, rad, rad, trackP);
        if (v > 0) {
            float fw = Math.max(h, w * v);
            r.set(0, 0, fw, h);
            if (grad) fillP.setShader(new LinearGradient(0, 0, Math.max(1, w), 0, MainActivity.ACC, MainActivity.ACC2, Shader.TileMode.CLAMP));
            else { fillP.setShader(null); fillP.setColor(color); }
            c.drawRoundRect(r, rad, rad, fillP);
        }
    }
}
