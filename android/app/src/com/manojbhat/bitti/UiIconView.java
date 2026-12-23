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

/** A square icon button drawn with Canvas: optional tinted round badge background, ripple, content description. */
final class UiIconView extends View {
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF r = new RectF();
    private int type, color;
    private final float boxDp, iconDp;
    private Shader logo;

    UiIconView(Context c, int type, int color, String desc) { this(c, type, color, desc, 48, 24); }
    UiIconView(Context c, int type, int color, String desc, float boxDp, float iconDp) {
        super(c); this.type = type; this.color = color; this.boxDp = boxDp; this.iconDp = iconDp;
        setContentDescription(desc);
        setClickable(true);
        setBackground(Ui.ripple(null, Theme.RIPPLE));
    }
    /** Round tinted badge behind the glyph (settings rows, active toggles). Keeps a ripple on top. */
    UiIconView badge(int bg) { setBackground(Ui.ripple(Ui.oval(bg), Theme.RIPPLE)); return this; }
    /** Non-interactive round badge (settings category rows). */
    UiIconView decor(int bg) { setBackground(Ui.oval(bg)); setClickable(false); return this; }
    UiIconView plain() { setBackground(null); setClickable(false); return this; }
    void setIcon(int t) { if (t != type) { type = t; invalidate(); } }
    void setColor(int c) { if (c != color) { color = c; invalidate(); } }

    @Override protected void onMeasure(int w, int h) { int s = Ui.dp(getContext(), boxDp); setMeasuredDimension(s, s); }
    @Override protected void onSizeChanged(int w, int h, int ow, int oh) {
        logo = new LinearGradient(0, 0, w, h, MainActivity.ACC, MainActivity.ACC2, Shader.TileMode.CLAMP);
    }
    @Override protected void onDraw(Canvas c) {
        float cx = getWidth() / 2f, cy = getHeight() / 2f;
        if (type == Ui.LOGO) {
            float s = Ui.dpf(getContext(), iconDp);
mark(c, cx - s / 2, cy - s / 2, s, p, r, true);
            return;
        }
        Ui.icon(c, type, cx, cy, Ui.dpf(getContext(), iconDp), isEnabled() ? color : MainActivity.MUT & 0x66FFFFFF | 0x66000000, p);
    }

    /** The BITTI mark: eight pieces in place, the last one landing (same drawing as tools/make_brand.py). */
    static void mark(Canvas c, float x0, float y0, float s, Paint p, android.graphics.RectF r, boolean tile) {
        p.setStyle(Paint.Style.FILL);
        if (tile) { p.setShader(new LinearGradient(0, y0, 0, y0 + s, 0xFF202A46, 0xFF0D111C, Shader.TileMode.CLAMP)); r.set(x0, y0, x0 + s, y0 + s); c.drawRoundRect(r, s * 0.235f, s * 0.235f, p); p.setShader(null); }
        float pad = s * 0.19f, gap = s * 0.05f, k = (s - 2 * pad - 2 * gap) / 3f;
        for (int y = 0; y < 3; y++) for (int x = 0; x < 3; x++) {
            boolean last = x == 2 && y == 2; float o = last ? k * 0.16f : 0, a = x0 + pad + x * (k + gap) + o, b = y0 + pad + y * (k + gap) + o;
            p.setColor(last ? 0xFF4ADE80 : DetUi.blend(0xFF9DB4FF, 0xFF4766F0, (x + y) / 4f)); r.set(a, b, a + k, b + k); c.drawRoundRect(r, k * 0.24f, k * 0.24f, p);
        }
    }
}
