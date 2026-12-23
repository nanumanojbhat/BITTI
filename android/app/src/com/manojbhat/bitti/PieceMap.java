// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.view.View;

/**
 * The 64-cell piece map from the engine ("map" of torrents.list): a..j = tenths of the cell present, everything else can be fetched
 * from a connected peer; A..J = same, but part of the cell is with nobody connected; x = skipped files. Drawn in rows and on the details screen.
 */
final class PieceMap extends View {
    private String map = ""; private int color = MainActivity.ACC; private boolean dim;
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG); private final RectF r = new RectF();
    PieceMap(Context c) { super(c); }
    void set(String m, int col, boolean d) { if (m.equals(map) && col == color && d == dim) return; map = m; color = col; dim = d; invalidate(); }
    @Override protected void onDraw(Canvas c) { r.set(0, 0, getWidth(), getHeight()); draw(c, r, map, color, dim, getResources().getDisplayMetrics().density, p); }

    static void draw(Canvas c, RectF b, String m, int color, boolean dim, float d, Paint p) {
        int n = m.length(); if (n == 0) return;
        float h = b.height(), l = b.left, t = b.top, w0 = b.width(); int step = w0 / n < 6 * d ? 2 : 1; if (w0 / n * step < 6 * d) step = 4;
        int cells = n / step; float gap = (h > 12 * d ? 2f : 1.5f) * d, w = (w0 - gap * (cells - 1)) / cells, rad = Math.min(w, h) * 0.28f;
        p.setStyle(Paint.Style.FILL); p.setShader(null);
        for (int i = 0; i < cells; i++) {
            int lv = 0, k = 0; boolean gone = false;
            for (int j = i * step; j < (i + 1) * step; j++) { char ch = m.charAt(j); if (ch == 'x') continue; boolean up = ch >= 'A' && ch <= 'J'; if (up) gone = true; lv += up ? ch - 'A' : ch - 'a'; k++; }
            float x = l + i * (w + gap);
            p.setColor(MainActivity.SURF2);
            if (k == 0) { c.drawRoundRect(x, t + h * 0.35f, x + w, t + h * 0.65f, rad, rad, p); continue; }
            c.drawRoundRect(x, t, x + w, t + h, rad, rad, p);
            float f = lv / (9f * k);
            if (f > 0) { p.setColor(Ui.alpha(dim ? MainActivity.MUT : color, (int) (255 * (dim ? 0.15f + 0.4f * f : 0.22f + 0.78f * f)))); c.drawRoundRect(x, t, x + w, t + h, rad, rad, p); }
            if (gone && f < 1) { float g = Math.max(2 * d, h * 0.28f); p.setColor(MainActivity.AMB); c.drawRoundRect(x, t + h - g, x + w, t + h, Math.min(rad, g / 2), Math.min(rad, g / 2), p); }
        }
    }
}
