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

/** Live speed graph: two smooth filled curves (download, upload) with gradient fill, grid, peak label. No allocation in onDraw. */
final class HomeGraph extends View {
    private static final int SLOTS = 120;
    private final Paint line = new Paint(Paint.ANTI_ALIAS_FLAG), fill = new Paint(Paint.ANTI_ALIAS_FLAG), grid = new Paint(Paint.ANTI_ALIAS_FLAG), dot = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final TextPaint txt = new TextPaint(Paint.ANTI_ALIAS_FLAG);
    private final Path lp = new Path(), fp = new Path();
    private final float d;
    private float[] dl = new float[0], ul = new float[0];
    private float maxShown = 64 * 1024f, peakNow;
    private String peakLabel = "", spanLabel = "";
    private Shader gDl, gUl;
    private int shaderVer = -1, shaderH = -1, descTick;
    private float padT, padB, padL, padR;

    HomeGraph(Context c) {
        super(c);
        d = c.getResources().getDisplayMetrics().density;
        line.setStyle(Paint.Style.STROKE); line.setStrokeWidth(2f * d); line.setStrokeCap(Paint.Cap.ROUND); line.setStrokeJoin(Paint.Join.ROUND);
        fill.setStyle(Paint.Style.FILL);
        grid.setStyle(Paint.Style.STROKE); grid.setStrokeWidth(1f); 
        txt.setTextSize(Ui.sp(c, 10.5f));
        padT = 18 * d; padB = 18 * d; padL = 4 * d; padR = 8 * d;
        setContentDescription("Speed graph, download and upload over the last few minutes");
    }
    void setData(float[][] h) {
        if (h == null || h.length < 2) { dl = new float[0]; ul = new float[0]; }
        else { dl = h[0]; ul = h[1]; }
        float mx = 0;
        for (float v : dl) if (v > mx) mx = v;
        for (float v : ul) if (v > mx) mx = v;
        peakNow = mx;
        float target = Math.max(mx * 1.18f, 64 * 1024f);
        maxShown += (target - maxShown) * (target > maxShown ? 0.6f : 0.25f);
        peakLabel = "peak " + Fmt.speed(mx);
        float lastDl = dl.length > 0 ? dl[dl.length - 1] : 0, lastUl = ul.length > 0 ? ul[ul.length - 1] : 0;
        if ((descTick++ & 3) == 0) setContentDescription("Speed graph. Download " + Fmt.saySpeed(lastDl) + ", upload " + Fmt.saySpeed(lastUl) + ", peak " + Fmt.saySpeed(mx));
        float mins = dl.length * 1.5f / 60f;
        spanLabel = dl.length < 3 ? "" : mins < 1 ? "last " + Math.round(dl.length * 1.5f) + " s" : "last " + Math.round(mins) + " min";
        invalidate();
    }
    @Override protected void onSizeChanged(int w, int h, int ow, int oh) { shaderH = -1; }
    /** Fill gradients follow the live accent and green; rebuilt when the size or the theme changed. */
    private void ensureShaders(int h) {
        if (gDl != null && shaderH == h && shaderVer == Theme.version()) return;
        shaderH = h; shaderVer = Theme.version();
        gDl = new LinearGradient(0, padT, 0, h - padB, Ui.alpha(Theme.DL, 0x88), Ui.alpha(Theme.DL, 0), Shader.TileMode.CLAMP);
        gUl = new LinearGradient(0, padT, 0, h - padB, Ui.alpha(MainActivity.GRN, 0x66), Ui.alpha(MainActivity.GRN, 0), Shader.TileMode.CLAMP);
    }
    private void build(float[] a, float l, float t, float w, float h) {
        lp.reset(); fp.reset();
        int n = a.length; if (n == 0) return;
        float step = w / (SLOTS - 1), x0 = l + w - (n - 1) * step;
        float px = x0, py = t + h - Math.min(1f, a[0] / maxShown) * h;
        lp.moveTo(px, py);
        for (int i = 1; i < n; i++) {
            float x = x0 + i * step, y = t + h - Math.min(1f, a[i] / maxShown) * h;
            lp.quadTo(px, py, (px + x) / 2f, (py + y) / 2f); px = x; py = y;
        }
        lp.lineTo(px, py);
        fp.set(lp); fp.lineTo(px, t + h); fp.lineTo(x0, t + h); fp.close();
    }
    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight(), l = padL, t = padT, gw = w - padL - padR, gh = h - padT - padB;
        ensureShaders(getHeight());
        grid.setColor(Ui.alpha(Theme.RIPPLE, 0x1A)); txt.setColor(MainActivity.MUT);
        for (int i = 0; i <= 3; i++) { float y = t + gh * i / 3f; c.drawLine(l, y, l + gw, y, grid); }
        if (dl.length >= 2) {
            build(ul, l, t, gw, gh); fill.setShader(gUl); c.drawPath(fp, fill); line.setColor(MainActivity.GRN); c.drawPath(lp, line);
            build(dl, l, t, gw, gh); fill.setShader(gDl); c.drawPath(fp, fill); line.setColor(Theme.DL); c.drawPath(lp, line);
            float v = Math.min(1f, dl[dl.length - 1] / maxShown); dot.setColor(Theme.DL); c.drawCircle(l + gw, t + gh - v * gh, 3.2f * d, dot);
        } else {
            line.setColor(MainActivity.SURF2); c.drawLine(l, t + gh, l + gw, t + gh, line);
        }
        txt.setTextAlign(Paint.Align.LEFT); c.drawText(dl.length < 2 ? "waiting for data" : peakLabel, l + 2 * d, t - 5 * d, txt);
        txt.setTextAlign(Paint.Align.LEFT); c.drawText(spanLabel, l + 2 * d, h - 4 * d, txt);
        txt.setTextAlign(Paint.Align.RIGHT); c.drawText("now", l + gw, h - 4 * d, txt); txt.setTextAlign(Paint.Align.LEFT);
    }
}
