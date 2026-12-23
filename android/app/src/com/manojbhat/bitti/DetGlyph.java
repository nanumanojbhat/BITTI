// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.view.View;

/** Crisp Path-drawn icons on a 24 unit grid. Used by buttons, rows and the confirmation bar. */
final class DetGlyph extends View {
    static final int BACK = 1, PAUSE = 2, PLAY = 3, RECHECK = 4, BOLT = 5, SEQ = 6, ANNOUNCE = 7, TRASH = 8, LOCK = 9, BOX = 10,
            PLAY_CIRCLE = 11, COPY = 12, SHARE = 13, FOLDER = 14, DOT = 15, CHECK_CIRCLE = 16, ALERT = 17, DOWN = 18, UP = 19,
            PLUS = 20, SEARCH = 21, SORT = 22, FILE = 23, FILE_VIDEO = 24, FILE_AUDIO = 25, FILE_ARCHIVE = 26, FILE_DOC = 27, FILE_IMAGE = 28, OPEN = 29, CLOSE = 30;
    private int type, color, state;
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path path = new Path();
    private final RectF r = new RectF();

    DetGlyph(Context c, int type, int color) { super(c); this.type = type; this.color = color; }

    void set(int type, int color, int state) {
        if (this.type != type || this.color != color || this.state != state) { this.type = type; this.color = color; this.state = state; invalidate(); }
    }

    @Override protected void onMeasure(int w, int h) {
        int s = DetUi.dp(getContext(), 24);
        setMeasuredDimension(resolveSize(s, w), resolveSize(s, h));
    }

    @Override protected void onDraw(Canvas c) {
        float aw = getWidth() - getPaddingLeft() - getPaddingRight(), ah = getHeight() - getPaddingTop() - getPaddingBottom();
        paintGlyph(c, type, getPaddingLeft() + aw / 2f, getPaddingTop() + ah / 2f, Math.min(aw, ah), color, state, p, path, r);
    }

    private static void stroke(Paint p, int color, float w) { p.setStyle(Paint.Style.STROKE); p.setColor(color); p.setStrokeWidth(w); p.setStrokeCap(Paint.Cap.ROUND); p.setStrokeJoin(Paint.Join.ROUND); }
    private static void fill(Paint p, int color) { p.setStyle(Paint.Style.FILL); p.setColor(color); }

    /** Draws glyph `type` centred on (cx, cy) inside a size x size box. state: BOX 0 off, 1 on, 2 partial. */
    static void paintGlyph(Canvas c, int type, float cx, float cy, float size, int color, int state, Paint p, Path path, RectF r) {
        if (size <= 0) return;
        c.save(); c.translate(cx - size / 2f, cy - size / 2f); float sc = size / 24f; c.scale(sc, sc);
        path.reset();
        switch (type) {
            case BACK:
                stroke(p, color, 2.2f);
                path.moveTo(20, 12); path.lineTo(5, 12); path.moveTo(11.5f, 5.5f); path.lineTo(5, 12); path.lineTo(11.5f, 18.5f);
                c.drawPath(path, p); break;
            case PAUSE:
                fill(p, color);
                r.set(6, 4.5f, 10.5f, 19.5f); c.drawRoundRect(r, 1.6f, 1.6f, p);
                r.set(13.5f, 4.5f, 18, 19.5f); c.drawRoundRect(r, 1.6f, 1.6f, p); break;
            case PLAY:
                p.setStyle(Paint.Style.FILL_AND_STROKE); p.setColor(color); p.setStrokeWidth(2f); p.setStrokeJoin(Paint.Join.ROUND);
                path.moveTo(7.5f, 5); path.lineTo(19, 12); path.lineTo(7.5f, 19); path.close(); c.drawPath(path, p); break;
            case RECHECK: {
                stroke(p, color, 2f);
                r.set(5, 5, 19, 19); c.drawArc(r, -50, 270, false, p);
                double th = Math.toRadians(220); float ex = 12 + 7 * (float) Math.cos(th), ey = 12 + 7 * (float) Math.sin(th);
                float tx = -(float) Math.sin(th), ty = (float) Math.cos(th), nx = (float) Math.cos(th), ny = (float) Math.sin(th);
                fill(p, color);
                path.moveTo(ex + tx * 3.6f, ey + ty * 3.6f); path.lineTo(ex + nx * 3.2f, ey + ny * 3.2f); path.lineTo(ex - nx * 3.2f, ey - ny * 3.2f); path.close();
                c.drawPath(path, p);
                stroke(p, color, 1.9f); path.reset(); path.moveTo(9.3f, 12.3f); path.lineTo(11.3f, 14.3f); path.lineTo(14.8f, 10); c.drawPath(path, p);
                break; }
            case BOLT:
                p.setStyle(Paint.Style.FILL_AND_STROKE); p.setColor(color); p.setStrokeWidth(1f); p.setStrokeJoin(Paint.Join.ROUND);
                path.moveTo(13.5f, 2.5f); path.lineTo(5.5f, 13.5f); path.lineTo(11, 13.5f); path.lineTo(10, 21.5f); path.lineTo(18.5f, 10); path.lineTo(13, 10); path.close();
                c.drawPath(path, p); break;
            case SEQ:
                stroke(p, color, 2.2f);
                path.moveTo(4, 7); path.lineTo(14, 7); path.moveTo(4, 12); path.lineTo(14, 12); path.moveTo(4, 17); path.lineTo(14, 17);
                path.moveTo(19, 5); path.lineTo(19, 19); path.moveTo(15.8f, 15.8f); path.lineTo(19, 19); path.lineTo(22.2f, 15.8f);
                c.drawPath(path, p); break;
            case ANNOUNCE:
                fill(p, color); c.drawCircle(12, 14.5f, 2.2f, p);
                stroke(p, color, 2f);
                r.set(12 - 5.5f, 14.5f - 5.5f, 12 + 5.5f, 14.5f + 5.5f); c.drawArc(r, -140, 100, false, p);
                r.set(12 - 9.5f, 14.5f - 9.5f, 12 + 9.5f, 14.5f + 9.5f); c.drawArc(r, -140, 100, false, p);
                c.drawLine(12, 17, 12, 22, p); break;
            case TRASH:
                stroke(p, color, 2f);
                path.moveTo(4, 7); path.lineTo(20, 7); path.moveTo(9, 7); path.lineTo(9, 4); path.lineTo(15, 4); path.lineTo(15, 7);
                path.moveTo(6, 7); path.lineTo(7, 20); path.lineTo(17, 20); path.lineTo(18, 7);
                path.moveTo(10, 11); path.lineTo(10, 16); path.moveTo(14, 11); path.lineTo(14, 16);
                c.drawPath(path, p); break;
            case LOCK:
                stroke(p, color, 2f);
                path.moveTo(8, 11); path.lineTo(8, 8); r.set(8, 4, 16, 12); path.arcTo(r, 180, 180); path.lineTo(16, 11);
                c.drawPath(path, p);
                fill(p, color); r.set(5, 10.5f, 19, 21); c.drawRoundRect(r, 2.5f, 2.5f, p); break;
            case BOX:
                r.set(4, 4, 20, 20);
                if (state == 0) { stroke(p, color, 2f); r.inset(1, 1); c.drawRoundRect(r, 4, 4, p); }
                else {
                    fill(p, color); c.drawRoundRect(r, 4.5f, 4.5f, p);
                    stroke(p, Theme.ON_ACC, 2.4f);
                    if (state == 1) { path.moveTo(8, 12.3f); path.lineTo(10.8f, 15.1f); path.lineTo(16.2f, 9); }
                    else { path.moveTo(8, 12); path.lineTo(16, 12); }
                    c.drawPath(path, p);
                }
                break;
            case PLAY_CIRCLE:
                stroke(p, color, 1.8f); c.drawCircle(12, 12, 10, p);
                fill(p, color); path.moveTo(10, 7.8f); path.lineTo(16.8f, 12); path.lineTo(10, 16.2f); path.close(); c.drawPath(path, p); break;
            case COPY:
                stroke(p, color, 2f);
                r.set(9, 9, 20, 20); c.drawRoundRect(r, 2.5f, 2.5f, p);
                path.moveTo(15, 5); path.lineTo(6, 5); path.lineTo(4.5f, 6.5f); path.lineTo(4.5f, 15); path.lineTo(9, 15);
                c.drawPath(path, p); break;
            case SHARE:
                fill(p, color); c.drawCircle(18, 5.5f, 2.8f, p); c.drawCircle(6, 12, 2.8f, p); c.drawCircle(18, 18.5f, 2.8f, p);
                stroke(p, color, 1.8f); c.drawLine(8.4f, 10.8f, 15.6f, 6.7f, p); c.drawLine(8.4f, 13.2f, 15.6f, 17.3f, p); break;
            case FOLDER:
                stroke(p, color, 2f);
                path.moveTo(3, 6.5f); path.lineTo(9.5f, 6.5f); path.lineTo(11.5f, 8.8f); path.lineTo(21, 8.8f); path.lineTo(21, 19); path.lineTo(3, 19); path.close();
                c.drawPath(path, p); break;
            case DOT:
                fill(p, color); c.drawCircle(12, 12, 8, p); break;
            case CHECK_CIRCLE:
                stroke(p, color, 2f); c.drawCircle(12, 12, 9.5f, p);
                path.moveTo(7.6f, 12.4f); path.lineTo(10.7f, 15.4f); path.lineTo(16.5f, 9); c.drawPath(path, p); break;
            case ALERT:
                stroke(p, color, 2f); c.drawCircle(12, 12, 9.5f, p); c.drawLine(12, 7.2f, 12, 13, p);
                fill(p, color); c.drawCircle(12, 16.4f, 1.3f, p); break;
            case DOWN:
                stroke(p, color, 2.2f);
                path.moveTo(12, 4.5f); path.lineTo(12, 19); path.moveTo(6.5f, 13.5f); path.lineTo(12, 19); path.lineTo(17.5f, 13.5f); c.drawPath(path, p); break;
            case UP:
                stroke(p, color, 2.2f);
                path.moveTo(12, 19.5f); path.lineTo(12, 5); path.moveTo(6.5f, 10.5f); path.lineTo(12, 5); path.lineTo(17.5f, 10.5f); c.drawPath(path, p); break;
            case PLUS:
                stroke(p, color, 2.2f); c.drawLine(12, 5, 12, 19, p); c.drawLine(5, 12, 19, 12, p); break;
            case CLOSE:
                stroke(p, color, 2.2f); c.drawLine(6, 6, 18, 18, p); c.drawLine(18, 6, 6, 18, p); break;
            case SEARCH:
                stroke(p, color, 2.2f); c.drawCircle(10.5f, 10.5f, 6, p); c.drawLine(15, 15, 20, 20, p); break;
            case SORT:
                stroke(p, color, 2.2f);
                path.moveTo(4, 7); path.lineTo(20, 7); path.moveTo(4, 12); path.lineTo(15, 12); path.moveTo(4, 17); path.lineTo(10, 17);
                c.drawPath(path, p); break;
            case OPEN:
                stroke(p, color, 2f);
                path.moveTo(13, 4); path.lineTo(20, 4); path.lineTo(20, 11); path.moveTo(20, 4); path.lineTo(11, 13);
                path.moveTo(17, 14); path.lineTo(17, 19); path.lineTo(5, 19); path.lineTo(5, 7); path.lineTo(10, 7);
                c.drawPath(path, p); break;
            case FILE: case FILE_VIDEO: case FILE_AUDIO: case FILE_ARCHIVE: case FILE_DOC: case FILE_IMAGE:
                stroke(p, color, 1.8f);
                path.moveTo(6, 3.5f); path.lineTo(13.5f, 3.5f); path.lineTo(18, 8); path.lineTo(18, 20.5f); path.lineTo(6, 20.5f); path.close();
                path.moveTo(13.5f, 3.5f); path.lineTo(13.5f, 8); path.lineTo(18, 8);
                c.drawPath(path, p); path.reset();
                if (type == FILE_VIDEO) { fill(p, color); path.moveTo(10, 11.5f); path.lineTo(10, 17); path.lineTo(14.5f, 14.25f); path.close(); c.drawPath(path, p); }
                else if (type == FILE_AUDIO) {
                    fill(p, color); c.drawCircle(10.5f, 16.5f, 1.9f, p);
                    stroke(p, color, 1.6f); path.moveTo(12.4f, 16.5f); path.lineTo(12.4f, 10.5f); path.lineTo(15.2f, 11.8f); c.drawPath(path, p);
                }
                else if (type == FILE_ARCHIVE) {
                    stroke(p, color, 1.6f); c.drawLine(12, 5.5f, 12, 7.5f, p); c.drawLine(12, 9.5f, 12, 11.5f, p);
                    r.set(10.3f, 13, 13.7f, 17.5f); c.drawRoundRect(r, 1, 1, p);
                }
                else if (type == FILE_DOC) {
                    stroke(p, color, 1.6f); c.drawLine(9, 12, 15, 12, p); c.drawLine(9, 15, 15, 15, p); c.drawLine(9, 18, 13, 18, p);
                }
                else if (type == FILE_IMAGE) {
                    stroke(p, color, 1.6f); path.moveTo(8, 18); path.lineTo(11, 13.5f); path.lineTo(13, 16.2f); path.lineTo(14.4f, 14.4f); path.lineTo(16, 18); c.drawPath(path, p);
                    fill(p, color); c.drawCircle(14.2f, 11.2f, 1.2f, p);
                }
                break;
            default: break;
        }
        c.restore();
    }
}
