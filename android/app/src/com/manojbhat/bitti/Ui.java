// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;

/** Shared view helpers and the hand-drawn icon set (all icons are Canvas paths, drawn on a 24-unit grid). */
final class Ui {
    static final int PLAY = 0, PAUSE = 1, CHECK = 2, CLOSE = 3, PLUS = 4, TRASH = 5, MORE = 6, SEARCH = 7, TUNE = 8, SORT = 9, TURTLE = 10,
            FILE = 11, LINK = 12, LINK_ADD = 13, RECHECK = 14, BOLT = 15, SEQ = 16, COPY = 17, SHARE = 18, INFO = 19, SELECT_ALL = 20, BACK = 21,
            CLIPBOARD = 22, ARROW_DOWN = 23, ARROW_UP = 24, OPEN = 25, QUEUE = 26, CHART = 27, GEAR = 28, POWER = 29, FOLDER = 30, BANDWIDTH = 31,
            DROP = 32, SCREEN = 33, WIFI = 34, SHIELD = 35, BATTERY = 36, CLOCK = 37, GLOBE = 38, CHEV_RIGHT = 39, CHEV_UP = 40, CHEV_DOWN = 41,
            CHEV_UP_BAR = 42, CHEV_DOWN_BAR = 43, LOGO = 44, DOT = 45;

    private static final Path P = new Path();
    private static final RectF R = new RectF();
    private static float sx, sy, su;
    private static float X(float v) { return sx + v * su; }
    private static float Y(float v) { return sy + v * su; }

    static int dp(Context c, float v) { return (int) (v * c.getResources().getDisplayMetrics().density + 0.5f); }
    static float dpf(Context c, float v) { return v * c.getResources().getDisplayMetrics().density; }
    static float sp(Context c, float v) { return TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, v, c.getResources().getDisplayMetrics()); }
    static int alpha(int color, int a) { return (color & 0x00FFFFFF) | (a << 24); }

    static TextView tv(Context c, String s, float sp, int color, boolean bold) {
        TextView t = new TextView(c); t.setText(s); t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp); t.setTextColor(color);
        if (bold) t.setTypeface(Typeface.DEFAULT_BOLD);
        t.setIncludeFontPadding(false);
        return t;
    }
    static TextView line(Context c, String s, float sp, int color, boolean bold) {
        TextView t = tv(c, s, sp, color, bold); t.setSingleLine(true); t.setEllipsize(TextUtils.TruncateAt.END); return t;
    }
    static GradientDrawable rounded(Context c, int color, float rDp) {
        GradientDrawable g = new GradientDrawable(); g.setColor(color); g.setCornerRadius(dpf(c, rDp)); return g;
    }
    static GradientDrawable oval(int color) { GradientDrawable g = new GradientDrawable(); g.setShape(GradientDrawable.OVAL); g.setColor(color); return g; }
    static Drawable ripple(Drawable content, int rippleColor) {
        return new RippleDrawable(ColorStateList.valueOf(rippleColor), content, null);
    }
    static LinearLayout vbox(Context c) { LinearLayout l = new LinearLayout(c); l.setOrientation(LinearLayout.VERTICAL); return l; }
    static LinearLayout hbox(Context c) { LinearLayout l = new LinearLayout(c); l.setOrientation(LinearLayout.HORIZONTAL); l.setGravity(Gravity.CENTER_VERTICAL); return l; }
    static LinearLayout.LayoutParams lp(Context c, int w, int h, float weight, int l, int t, int r, int b) {
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(w > 0 ? dp(c, w) : w, h > 0 ? dp(c, h) : h, weight); p.setMargins(dp(c, l), dp(c, t), dp(c, r), dp(c, b)); return p;
    }
    static View hair(Context c, int color) { View v = new View(c); v.setBackgroundColor(color); v.setLayoutParams(new LinearLayout.LayoutParams(-1, Math.max(1, dp(c, 1)))); return v; }

    /** Draws icon `type` centred on (cx, cy) inside a size x size box. The paint's shader is cleared; its style is left as FILL. */
    static void icon(Canvas c, int type, float cx, float cy, float size, int color, Paint p) {
        su = size / 24f; sx = cx - 12 * su; sy = cy - 12 * su;
        float u = su;
        p.setShader(null); p.setColor(color);
        p.setStrokeWidth(2f * u); p.setStrokeCap(Paint.Cap.ROUND); p.setStrokeJoin(Paint.Join.ROUND);
        p.setStyle(Paint.Style.STROKE);
        Path q = P; q.reset();
        switch (type) {
            case PLAY:
                p.setStyle(Paint.Style.FILL_AND_STROKE); p.setStrokeWidth(1.8f * u);
                q.moveTo(X(8.5f), Y(5.5f)); q.lineTo(X(18.5f), Y(12)); q.lineTo(X(8.5f), Y(18.5f)); q.close(); c.drawPath(q, p); break;
            case PAUSE:
                p.setStyle(Paint.Style.FILL);
                R.set(X(6.5f), Y(5), X(10.5f), Y(19)); c.drawRoundRect(R, 1.4f * u, 1.4f * u, p);
                R.set(X(13.5f), Y(5), X(17.5f), Y(19)); c.drawRoundRect(R, 1.4f * u, 1.4f * u, p); break;
            case CHECK:
                q.moveTo(X(5), Y(12.5f)); q.lineTo(X(10), Y(17.5f)); q.lineTo(X(19), Y(7.5f)); c.drawPath(q, p); break;
            case CLOSE:
                c.drawLine(X(6), Y(6), X(18), Y(18), p); c.drawLine(X(18), Y(6), X(6), Y(18), p); break;
            case PLUS:
                c.drawLine(X(12), Y(5), X(12), Y(19), p); c.drawLine(X(5), Y(12), X(19), Y(12), p); break;
            case TRASH:
                c.drawLine(X(5), Y(7), X(19), Y(7), p);
                q.moveTo(X(9.5f), Y(7)); q.lineTo(X(9.5f), Y(4.5f)); q.lineTo(X(14.5f), Y(4.5f)); q.lineTo(X(14.5f), Y(7)); c.drawPath(q, p);
                q.reset(); q.moveTo(X(7), Y(7)); q.lineTo(X(8), Y(19)); q.lineTo(X(16), Y(19)); q.lineTo(X(17), Y(7)); c.drawPath(q, p);
                c.drawLine(X(10.5f), Y(10.5f), X(10.5f), Y(15.5f), p); c.drawLine(X(13.5f), Y(10.5f), X(13.5f), Y(15.5f), p); break;
            case MORE:
                p.setStyle(Paint.Style.FILL);
                c.drawCircle(X(12), Y(5.5f), 1.9f * u, p); c.drawCircle(X(12), Y(12), 1.9f * u, p); c.drawCircle(X(12), Y(18.5f), 1.9f * u, p); break;
            case SEARCH:
                c.drawCircle(X(10.5f), Y(10.5f), 5.8f * u, p); c.drawLine(X(14.8f), Y(14.8f), X(19.5f), Y(19.5f), p); break;
            case TUNE: {
                float[] ky = {6, 12, 18}, kx = {9, 15, 8};
                for (int i = 0; i < 3; i++) {
                    c.drawLine(X(4), Y(ky[i]), X(kx[i] - 3f), Y(ky[i]), p); c.drawLine(X(kx[i] + 3f), Y(ky[i]), X(20), Y(ky[i]), p);
                    c.drawCircle(X(kx[i]), Y(ky[i]), 2.2f * u, p);
                }
                break; }
            case SORT:
                c.drawLine(X(4), Y(7), X(20), Y(7), p); c.drawLine(X(4), Y(12), X(15), Y(12), p); c.drawLine(X(4), Y(17), X(10), Y(17), p); break;
            case TURTLE:
                p.setStyle(Paint.Style.FILL);
                R.set(X(3.5f), Y(6), X(17.5f), Y(22)); q.addArc(R, 180, 180); q.close(); c.drawPath(q, p);
                c.drawCircle(X(20), Y(11.5f), 2.5f * u, p);
                p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(2.4f * u);
                c.drawLine(X(7.5f), Y(14.5f), X(7.5f), Y(18.5f), p); c.drawLine(X(14), Y(14.5f), X(14), Y(18.5f), p);
                c.drawLine(X(17), Y(12.5f), X(18.5f), Y(12), p); c.drawLine(X(3.5f), Y(13.5f), X(1.8f), Y(15), p); break;
            case FILE:
                q.moveTo(X(7), Y(3)); q.lineTo(X(14), Y(3)); q.lineTo(X(19), Y(8)); q.lineTo(X(19), Y(21)); q.lineTo(X(7), Y(21)); q.close(); c.drawPath(q, p);
                q.reset(); q.moveTo(X(14), Y(3)); q.lineTo(X(14), Y(8)); q.lineTo(X(19), Y(8)); c.drawPath(q, p); break;
            case LINK:
            case LINK_ADD: {
                c.save(); c.rotate(-45, X(type == LINK ? 12 : 10.5f), Y(type == LINK ? 12 : 10.5f));
                float o = type == LINK ? 0 : -1.5f;
                R.set(X(2.5f + o), Y(8.8f + o), X(13 + o), Y(13.8f + o)); c.drawRoundRect(R, 2.5f * u, 2.5f * u, p);
                R.set(X(11 + o), Y(8.8f + o), X(21.5f + o), Y(13.8f + o)); c.drawRoundRect(R, 2.5f * u, 2.5f * u, p);
                c.restore();
                if (type == LINK_ADD) { c.drawLine(X(18.5f), Y(15), X(18.5f), Y(22), p); c.drawLine(X(15), Y(18.5f), X(22), Y(18.5f), p); }
                break; }
            case RECHECK: {
                R.set(X(5), Y(5), X(19), Y(19)); q.addArc(R, -50, 280); c.drawPath(q, p);
                float a = (float) Math.toRadians(230), ex = 12 + 7 * (float) Math.cos(a), ey = 12 + 7 * (float) Math.sin(a);
                float tx = -(float) Math.sin(a), ty = (float) Math.cos(a);
                q.reset(); p.setStyle(Paint.Style.FILL);
                q.moveTo(X(ex + tx * 4.2f), Y(ey + ty * 4.2f)); q.lineTo(X(ex - ty * 3.6f), Y(ey + tx * 3.6f)); q.lineTo(X(ex + ty * 3.6f), Y(ey - tx * 3.6f)); q.close();
                c.drawPath(q, p); break; }
            case BOLT:
                p.setStyle(Paint.Style.FILL);
                q.moveTo(X(13.5f), Y(2.5f)); q.lineTo(X(5.5f), Y(13.5f)); q.lineTo(X(11), Y(13.5f)); q.lineTo(X(10), Y(21.5f)); q.lineTo(X(18.5f), Y(10)); q.lineTo(X(13), Y(10)); q.close();
                c.drawPath(q, p); break;
            case SEQ:
                c.drawLine(X(4), Y(6), X(13), Y(6), p); c.drawLine(X(4), Y(12), X(13), Y(12), p); c.drawLine(X(4), Y(18), X(13), Y(18), p);
                c.drawLine(X(18), Y(5), X(18), Y(19), p); q.moveTo(X(14.5f), Y(15.5f)); q.lineTo(X(18), Y(19)); q.lineTo(X(21.5f), Y(15.5f)); c.drawPath(q, p); break;
            case COPY:
                R.set(X(4), Y(4), X(15), Y(16)); c.drawRoundRect(R, 2 * u, 2 * u, p);
                q.moveTo(X(15), Y(8)); q.lineTo(X(18), Y(8)); q.lineTo(X(20), Y(10)); q.lineTo(X(20), Y(20)); q.lineTo(X(9), Y(20)); q.lineTo(X(9), Y(16)); c.drawPath(q, p); break;
            case SHARE:
                p.setStrokeWidth(1.8f * u);
                c.drawLine(X(8), Y(11), X(16), Y(6.5f), p); c.drawLine(X(8), Y(13), X(16), Y(17.5f), p);
                p.setStyle(Paint.Style.FILL);
                c.drawCircle(X(18), Y(5.5f), 2.6f * u, p); c.drawCircle(X(6), Y(12), 2.6f * u, p); c.drawCircle(X(18), Y(18.5f), 2.6f * u, p); break;
            case INFO:
                c.drawCircle(X(12), Y(12), 9 * u, p); c.drawLine(X(12), Y(11), X(12), Y(17), p);
                p.setStyle(Paint.Style.FILL); c.drawCircle(X(12), Y(7.6f), 1.3f * u, p); break;
            case SELECT_ALL:
                R.set(X(4), Y(4), X(20), Y(20)); c.drawRoundRect(R, 3 * u, 3 * u, p);
                q.moveTo(X(8), Y(12.3f)); q.lineTo(X(11), Y(15.3f)); q.lineTo(X(16.3f), Y(9)); c.drawPath(q, p); break;
            case BACK:
                c.drawLine(X(19), Y(12), X(5), Y(12), p); q.moveTo(X(11), Y(6)); q.lineTo(X(5), Y(12)); q.lineTo(X(11), Y(18)); c.drawPath(q, p); break;
            case CLIPBOARD:
                R.set(X(6), Y(5), X(18), Y(21)); c.drawRoundRect(R, 2 * u, 2 * u, p);
                R.set(X(9), Y(3), X(15), Y(7)); p.setStyle(Paint.Style.FILL); c.drawRoundRect(R, 1.5f * u, 1.5f * u, p); break;
            case ARROW_DOWN:
                c.drawLine(X(12), Y(5), X(12), Y(19), p); q.moveTo(X(6), Y(13)); q.lineTo(X(12), Y(19)); q.lineTo(X(18), Y(13)); c.drawPath(q, p); break;
            case ARROW_UP:
                c.drawLine(X(12), Y(19), X(12), Y(5), p); q.moveTo(X(6), Y(11)); q.lineTo(X(12), Y(5)); q.lineTo(X(18), Y(11)); c.drawPath(q, p); break;
            case OPEN:
                c.drawLine(X(5), Y(7), X(19), Y(7), p); c.drawLine(X(5), Y(12), X(19), Y(12), p); c.drawLine(X(5), Y(17), X(13), Y(17), p); break;
            case QUEUE:
                c.drawLine(X(9.5f), Y(6), X(20), Y(6), p); c.drawLine(X(9.5f), Y(12), X(20), Y(12), p); c.drawLine(X(9.5f), Y(18), X(20), Y(18), p);
                p.setStyle(Paint.Style.FILL); c.drawCircle(X(5), Y(6), 1.6f * u, p); c.drawCircle(X(5), Y(12), 1.6f * u, p); c.drawCircle(X(5), Y(18), 1.6f * u, p); break;
            case CHART:
                p.setStyle(Paint.Style.FILL);
                R.set(X(4), Y(13), X(8), Y(20)); c.drawRoundRect(R, 1.2f * u, 1.2f * u, p);
                R.set(X(10), Y(8), X(14), Y(20)); c.drawRoundRect(R, 1.2f * u, 1.2f * u, p);
                R.set(X(16), Y(4), X(20), Y(20)); c.drawRoundRect(R, 1.2f * u, 1.2f * u, p); break;
            case GEAR:
                c.drawCircle(X(12), Y(12), 3 * u, p); c.drawCircle(X(12), Y(12), 7.3f * u, p);
                for (int i = 0; i < 8; i++) {
                    float a = (float) (i * Math.PI / 4), ca = (float) Math.cos(a), sa = (float) Math.sin(a);
                    c.drawLine(X(12 + 7.3f * ca), Y(12 + 7.3f * sa), X(12 + 10 * ca), Y(12 + 10 * sa), p);
                }
                break;
            case POWER:
                R.set(X(4), Y(4), X(20), Y(20)); q.addArc(R, -55, 290); c.drawPath(q, p); c.drawLine(X(12), Y(3), X(12), Y(12), p); break;
            case FOLDER:
                q.moveTo(X(3), Y(6)); q.lineTo(X(9), Y(6)); q.lineTo(X(11.5f), Y(8.5f)); q.lineTo(X(21), Y(8.5f)); q.lineTo(X(21), Y(19)); q.lineTo(X(3), Y(19)); q.close(); c.drawPath(q, p); break;
            case BANDWIDTH:
                c.drawLine(X(8), Y(19), X(8), Y(5), p); q.moveTo(X(4.5f), Y(8.5f)); q.lineTo(X(8), Y(5)); q.lineTo(X(11.5f), Y(8.5f)); c.drawPath(q, p);
                q.reset(); c.drawLine(X(16), Y(5), X(16), Y(19), p); q.moveTo(X(12.5f), Y(15.5f)); q.lineTo(X(16), Y(19)); q.lineTo(X(19.5f), Y(15.5f)); c.drawPath(q, p); break;
            case DROP:
                p.setStyle(Paint.Style.FILL);
                q.moveTo(X(12), Y(2.5f)); q.cubicTo(X(12), Y(2.5f), X(5.5f), Y(10), X(5.5f), Y(14.8f)); q.cubicTo(X(5.5f), Y(18.6f), X(8.4f), Y(21.5f), X(12), Y(21.5f));
                q.cubicTo(X(15.6f), Y(21.5f), X(18.5f), Y(18.6f), X(18.5f), Y(14.8f)); q.cubicTo(X(18.5f), Y(10), X(12), Y(2.5f), X(12), Y(2.5f)); q.close(); c.drawPath(q, p); break;
            case SCREEN:
                R.set(X(3), Y(4.5f), X(21), Y(16.5f)); c.drawRoundRect(R, 2 * u, 2 * u, p);
                c.drawLine(X(8), Y(20), X(16), Y(20), p); c.drawLine(X(12), Y(16.5f), X(12), Y(20), p);
                c.drawLine(X(7), Y(9), X(17), Y(9), p); c.drawLine(X(7), Y(12.5f), X(13), Y(12.5f), p); break;
            case WIFI:
                p.setStrokeWidth(2.2f * u);
                for (int i = 1; i <= 3; i++) { float r = 4 * i; R.set(X(12 - r), Y(19 - r), X(12 + r), Y(19 + r)); q.reset(); q.addArc(R, -135, 90); c.drawPath(q, p); }
                p.setStyle(Paint.Style.FILL); c.drawCircle(X(12), Y(19), 1.7f * u, p); break;
            case SHIELD:
                p.setStyle(Paint.Style.FILL);
                q.moveTo(X(12), Y(2.8f)); q.lineTo(X(19.5f), Y(5.8f)); q.lineTo(X(19.5f), Y(12)); q.cubicTo(X(19.5f), Y(16.6f), X(16), Y(19.8f), X(12), Y(21.4f));
                q.cubicTo(X(8), Y(19.8f), X(4.5f), Y(16.6f), X(4.5f), Y(12)); q.lineTo(X(4.5f), Y(5.8f)); q.close(); c.drawPath(q, p); break;
            case BATTERY:
                R.set(X(7), Y(5), X(17), Y(21)); c.drawRoundRect(R, 2 * u, 2 * u, p);
                p.setStyle(Paint.Style.FILL); R.set(X(10), Y(2.5f), X(14), Y(5)); c.drawRect(R, p); R.set(X(9.5f), Y(12.5f), X(14.5f), Y(18.5f)); c.drawRect(R, p); break;
            case CLOCK:
                c.drawCircle(X(12), Y(12), 9 * u, p); q.moveTo(X(12), Y(6.5f)); q.lineTo(X(12), Y(12)); q.lineTo(X(16), Y(14.5f)); c.drawPath(q, p); break;
            case GLOBE:
                c.drawCircle(X(12), Y(12), 9 * u, p); R.set(X(8), Y(3), X(16), Y(21)); c.drawOval(R, p); c.drawLine(X(3), Y(12), X(21), Y(12), p); break;
            case CHEV_RIGHT:
                q.moveTo(X(9), Y(5)); q.lineTo(X(16), Y(12)); q.lineTo(X(9), Y(19)); c.drawPath(q, p); break;
            case CHEV_UP:
                q.moveTo(X(5), Y(15)); q.lineTo(X(12), Y(8)); q.lineTo(X(19), Y(15)); c.drawPath(q, p); break;
            case CHEV_DOWN:
                q.moveTo(X(5), Y(9)); q.lineTo(X(12), Y(16)); q.lineTo(X(19), Y(9)); c.drawPath(q, p); break;
            case CHEV_UP_BAR:
                c.drawLine(X(6), Y(5), X(18), Y(5), p); q.moveTo(X(6), Y(17)); q.lineTo(X(12), Y(11)); q.lineTo(X(18), Y(17)); c.drawPath(q, p); break;
            case CHEV_DOWN_BAR:
                c.drawLine(X(6), Y(19), X(18), Y(19), p); q.moveTo(X(6), Y(7)); q.lineTo(X(12), Y(13)); q.lineTo(X(18), Y(7)); c.drawPath(q, p); break;
            case DOT:
                p.setStyle(Paint.Style.FILL); c.drawCircle(X(12), Y(12), 4 * u, p); break;
            default: break;
        }
        p.setStyle(Paint.Style.FILL);
    }
}
