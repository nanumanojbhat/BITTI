// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RadialGradient;
import android.graphics.RectF;
import android.graphics.Shader;
import android.os.SystemClock;
import android.view.View;

/**
 * Drawn illustrations for empty and error states, one visual language: a soft glow behind a gradient glyph.
 * MAGNET (default, empty list, animated), SEARCH (no results), OFFLINE (no network), ERROR (provider or engine problem).
 */
final class HomeEmptyArt extends View {
    static final int MAGNET = 0, SEARCH = 1, OFFLINE = 2, ERROR = 3;
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path path = new Path();
    private final RectF rf = new RectF();
    private final float d;
    private final int kind;
    private final float scale;
    private Shader glow, body;

    HomeEmptyArt(Context c) { this(c, MAGNET, 1f); }
    HomeEmptyArt(Context c, int kind) { this(c, kind, 1f); }
    /** scale 1 = 220 x 170 dp. */
    HomeEmptyArt(Context c, int kind, float scale) {
        super(c);
        d = c.getResources().getDisplayMetrics().density; this.kind = kind; this.scale = scale;
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
    }
    @Override protected void onMeasure(int ws, int hs) { setMeasuredDimension((int) (220 * d * scale), (int) (170 * d * scale)); }
    private int tone() { return kind == ERROR ? MainActivity.AMB : kind == OFFLINE ? MainActivity.MUT : MainActivity.ACC; }
    @Override protected void onSizeChanged(int w, int h, int ow, int oh) {
        int g = tone();
        glow = new RadialGradient(w / 2f, h * 0.55f, w * 0.48f, new int[]{Ui.alpha(g, 0x55), Ui.alpha(g, 0)}, null, Shader.TileMode.CLAMP);
        int a = kind == ERROR ? MainActivity.AMB : MainActivity.ACC, b = kind == ERROR ? MainActivity.RED : kind == OFFLINE ? MainActivity.MUT : MainActivity.ACC2;
        body = new LinearGradient(w * 0.25f, h * 0.3f, w * 0.75f, h * 0.9f, a, b, Shader.TileMode.CLAMP);
    }
    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight();
        p.setStyle(Paint.Style.FILL); if (kind != MAGNET) { p.setShader(glow); c.drawCircle(w / 2f, h * 0.55f, w * 0.48f, p); } p.setShader(null);
        c.save(); c.scale(scale, scale);
        switch (kind) {
            case SEARCH: drawSearch(c); break;
            case OFFLINE: drawOffline(c); break;
            case ERROR: drawError(c); break;
            default: drawMagnet(c); break;
        }
        c.restore();
    }

    private void drawSearch(Canvas c) {
        float w = getWidth() / scale, h = getHeight() / scale, cx = w / 2f - 6 * d, cy = h * 0.52f, r = 34 * d;
        p.setStyle(Paint.Style.STROKE); p.setStrokeCap(Paint.Cap.ROUND); p.setStrokeWidth(12 * d); p.setShader(body);
        c.drawCircle(cx, cy, r, p);
        c.drawLine(cx + r * 0.72f, cy + r * 0.72f, cx + r * 0.72f + 26 * d, cy + r * 0.72f + 26 * d, p);
        p.setShader(null); p.setStyle(Paint.Style.FILL); p.setColor(Ui.alpha(MainActivity.TXT, 0x55));
        rf.set(cx - 16 * d, cy - 3 * d, cx + 16 * d, cy + 3 * d); c.drawRoundRect(rf, 3 * d, 3 * d, p);
    }
    private void drawOffline(Canvas c) {
        float w = getWidth() / scale, h = getHeight() / scale, cx = w / 2f, cy = h * 0.72f;
        p.setStyle(Paint.Style.STROKE); p.setStrokeCap(Paint.Cap.ROUND); p.setStrokeWidth(10 * d); p.setShader(body);
        for (int i = 1; i <= 3; i++) { float r = i * 22 * d; rf.set(cx - r, cy - r, cx + r, cy + r); c.drawArc(rf, 225, 90, false, p); }
        p.setShader(null); p.setStyle(Paint.Style.FILL); p.setColor(MainActivity.MUT); c.drawCircle(cx, cy, 6 * d, p);
        p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(8 * d); p.setColor(MainActivity.RED);
        c.drawLine(cx - 52 * d, cy - 62 * d, cx + 52 * d, cy + 12 * d, p);
    }
    private void drawError(Canvas c) {
        float w = getWidth() / scale, h = getHeight() / scale, cx = w / 2f, top = h * 0.2f, bot = h * 0.82f, half = 54 * d;
        p.setStyle(Paint.Style.STROKE); p.setStrokeCap(Paint.Cap.ROUND); p.setStrokeJoin(Paint.Join.ROUND); p.setStrokeWidth(11 * d); p.setShader(body);
        path.reset(); path.moveTo(cx, top); path.lineTo(cx + half, bot); path.lineTo(cx - half, bot); path.close(); c.drawPath(path, p);
        p.setShader(null); p.setColor(MainActivity.TXT); p.setStrokeWidth(9 * d);
        c.drawLine(cx, top + 30 * d, cx, bot - 32 * d, p);
        p.setStyle(Paint.Style.FILL); c.drawCircle(cx, bot - 14 * d, 5.5f * d, p);
    }

    /** Pieces drifting in and locking together: the same idea as the Windows installer. Still when animations are off. */
    private void drawMagnet(Canvas c) {
        float w = getWidth() / scale, h = getHeight() / scale, k = 34 * d, g = 5 * d, x0 = w / 2f - 1.5f * k - g, y0 = h / 2f - 1.5f * k - g; boolean anim = UiMotion.enabled(); float t = anim ? (SystemClock.uptimeMillis() % 6000) / 6000f : 1f;
        for (int i = 0; i < 9; i++) {
            int x = i % 3, y = i / 3; boolean last = i == 8; float at = last ? 0.62f : 0.06f + 0.06f * ORDER[i], e = Math.max(0f, Math.min(1f, (t - at) / 0.11f)), q = 1f - e, z = 1f - q * q * q;
            float dx = DX[i] * d * (1f - z), dy = DY[i] * d * (1f - z), px = x0 + x * (k + g) + dx + (last ? 2 * d : 0), py = y0 + y * (k + g) + dy + (last ? 2 * d : 0);
            p.setColor(Ui.alpha(last ? 0xFF4ADE80 : DetUi.blend(0xFF9DB4FF, 0xFF4766F0, (x + y) / 4f), (int) (255 * (0.22f + 0.78f * z))));
            c.save(); c.rotate(ROT[i] * (1f - z), px + k / 2, py + k / 2); rf.set(px, py, px + k, py + k); c.drawRoundRect(rf, k * 0.24f, k * 0.24f, p); c.restore();
        }
        if (anim && kind == MAGNET) postInvalidateDelayed(t < 0.75f ? 16 : 200);
    }
    private static final int[] ORDER = {3, 0, 5, 1, 4, 7, 6, 2, 8}, DX = {-46, -10, 40, -58, 14, 52, -38, 8, 48}, DY = {-22, -34, -20, 10, -30, 12, 26, 34, 28}, ROT = {-24, 18, 30, 14, -20, -28, 22, -16, 34};
}
