// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Shader;
import android.text.TextPaint;
import android.view.View;

/** Live speed graph (download filled, upload line) from samples collected once a second. */
final class DetGraph extends View {
    private float[] dl = new float[0], ul = new float[0];
    private final Paint lineDl = new Paint(Paint.ANTI_ALIAS_FLAG), lineUl = new Paint(Paint.ANTI_ALIAS_FLAG), fillDl = new Paint(Paint.ANTI_ALIAS_FLAG), grid = new Paint();
    private final TextPaint tp = new TextPaint(Paint.ANTI_ALIAS_FLAG);
    private final Path pLine = new Path(), pFill = new Path();

    DetGraph(Context c) {
        super(c);
        float d = DetUi.density(c);
        lineDl.setStyle(Paint.Style.STROKE); lineDl.setColor(Theme.DL); lineDl.setStrokeWidth(2f * d); lineDl.setStrokeJoin(Paint.Join.ROUND);
        lineUl.setStyle(Paint.Style.STROKE); lineUl.setColor(MainActivity.GRN); lineUl.setStrokeWidth(2f * d); lineUl.setStrokeJoin(Paint.Join.ROUND);
        grid.setColor(DetUi.blend(MainActivity.SURF2, MainActivity.MUT, 0.08f)); grid.setStrokeWidth(Math.max(1f, d * 0.8f));
        setContentDescription("Live speed graph for this torrent");
    }

    void setData(float[] d, float[] u) { dl = d; ul = u; invalidate(); }

    @Override protected void onMeasure(int w, int h) {
        Context c = getContext();
        setMeasuredDimension(resolveSize(DetUi.dp(c, 200), w), resolveSize(DetUi.dp(c, 150), h));
    }

    private static float niceMax(float m) {
        if (m < 1024) return 1024;
        double e = Math.pow(10, Math.floor(Math.log10(m))), f = m / e;
        double n = f <= 1 ? 1 : f <= 2 ? 2 : f <= 5 ? 5 : 10;
        return (float) (n * e);
    }

    private void series(float[] s, float x0, float x1, float y0, float y1, float max, Path line, Path fill, boolean closeFill) {
        line.reset(); if (fill != null) fill.reset();
        int n = s.length; if (n < 2) return;
        float step = (x1 - x0) / (n - 1), px = x0, py = y1 - (s[0] / max) * (y1 - y0);
        line.moveTo(px, py); if (fill != null) { fill.moveTo(px, y1); fill.lineTo(px, py); }
        for (int i = 1; i < n; i++) {
            float x = x0 + step * i, y = y1 - Math.min(1f, s[i] / max) * (y1 - y0);
            float mx = (px + x) / 2f, my = (py + y) / 2f;
            line.quadTo(px, py, mx, my); if (fill != null) fill.quadTo(px, py, mx, my);
            px = x; py = y;
        }
        line.lineTo(px, py); if (fill != null) { fill.lineTo(px, py); fill.lineTo(px, y1); fill.close(); }
    }

    @Override protected void onDraw(Canvas c) {
        Context ctx = getContext();
        float w = getWidth(), h = getHeight(), pad = DetUi.dp(ctx, 2);
        tp.setTextSize(DetUi.spPx(ctx, 11));
        float lh = tp.descent() - tp.ascent();
        float top = lh + DetUi.dp(ctx, 8), bottom = h - pad - DetUi.dp(ctx, 2);
        float max = 0; for (float v : dl) max = Math.max(max, v); for (float v : ul) max = Math.max(max, v);
        max = niceMax(max);
        for (int i = 0; i < 3; i++) { float y = top + (bottom - top) * i / 2f; c.drawLine(pad, y, w - pad, y, grid); }
        float curD = dl.length > 0 ? dl[dl.length - 1] : 0, curU = ul.length > 0 ? ul[ul.length - 1] : 0;
        tp.setColor(Theme.DL); tp.setFakeBoldText(true);
        String a = "↓ " + Fmt.speed(curD); c.drawText(a, pad, -tp.ascent(), tp);
        float ax = pad + tp.measureText(a) + DetUi.dp(ctx, 12);
        tp.setColor(MainActivity.GRN); String b = "↑ " + Fmt.speed(curU); c.drawText(b, ax, -tp.ascent(), tp);
        tp.setFakeBoldText(false); tp.setColor(MainActivity.MUT); tp.setTextAlign(Paint.Align.RIGHT);
        String m = "scale " + Fmt.speed(max); float bx = ax + tp.measureText(b) + DetUi.dp(ctx, 12);
        if (w - pad - bx > tp.measureText(m)) c.drawText(m, w - pad, -tp.ascent(), tp);
        tp.setTextAlign(Paint.Align.LEFT);
        if (dl.length < 2) {
            tp.setTextAlign(Paint.Align.CENTER); c.drawText("Collecting samples…", w / 2f, (top + bottom) / 2f, tp); tp.setTextAlign(Paint.Align.LEFT); return;
        }
        series(dl, pad, w - pad, top, bottom, max, pLine, pFill, true);
        fillDl.setShader(new LinearGradient(0, top, 0, bottom, DetUi.alpha(Theme.DL, 90), DetUi.alpha(Theme.DL, 0), Shader.TileMode.CLAMP));
        c.drawPath(pFill, fillDl); c.drawPath(pLine, lineDl);
        series(ul, pad, w - pad, top, bottom, max, pLine, null, false);
        c.drawPath(pLine, lineUl);
    }
}
