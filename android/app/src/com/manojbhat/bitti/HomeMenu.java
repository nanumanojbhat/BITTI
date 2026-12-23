// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.app.Activity;
import android.app.Dialog;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.drawable.ColorDrawable;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.PopupWindow;
import android.widget.ScrollView;
import android.widget.TextView;
import java.util.List;

/** Dark dropdown menu (anchored popup) and bottom sheet, both built from the same item list with Canvas icons. */
final class HomeMenu {
    static final class Item {
        final int id, icon; final String label; boolean danger, checked, enabled = true;
        Item(int id, int icon, String label) { this.id = id; this.icon = icon; this.label = label; }
        Item danger() { danger = true; return this; }
        Item checked(boolean b) { checked = b; return this; }
        Item enabled(boolean b) { enabled = b; return this; }
    }
    interface Pick { void onPick(int id); }

    /** Draws one icon; used for menu rows. */
    private static final class Glyph extends View {
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG); private final int type, color;
        Glyph(Context c, int type, int color) { super(c); this.type = type; this.color = color; }
        @Override protected void onDraw(Canvas cv) { Ui.icon(cv, type, getWidth() / 2f, getHeight() / 2f, getWidth() * 0.9f, color, p); }
    }

    private static View row(final Context c, final Item it, int minH, final Runnable onClick) {
        LinearLayout r = Ui.hbox(c); r.setPadding(Ui.dp(c, 16), 0, Ui.dp(c, 16), 0); r.setMinimumHeight(Ui.dp(c, minH));
        int col = !it.enabled ? Ui.alpha(MainActivity.MUT, 0x88) : it.danger ? MainActivity.RED : MainActivity.TXT;
        if (it.icon >= 0) r.addView(new Glyph(c, it.icon, it.danger ? MainActivity.RED : it.enabled ? MainActivity.MUT : Ui.alpha(MainActivity.MUT, 0x88)), Ui.lp(c, 22, 22, 0, 0, 0, 16, 0));
        TextView t = Ui.line(c, it.label, 15, col, false); r.addView(t, Ui.lp(c, 0, -2, 1, 0, 0, 0, 0));
        if (it.checked) r.addView(new Glyph(c, Ui.CHECK, MainActivity.ACC), Ui.lp(c, 20, 20, 0, 12, 0, 0, 0));
        r.setBackground(Ui.ripple(null, Theme.RIPPLE));
        r.setContentDescription(it.label + (it.checked ? ", selected" : ""));
        r.setClickable(it.enabled);
        if (it.enabled) r.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { onClick.run(); } });
        return r;
    }

    /** Dropdown whose top-right corner sits at (rightX, topY) in window coordinates. Scales and fades from that corner. */
    static void popup(final Activity a, View root, float rightX, float topY, List<Item> items, final Pick pick) {
        final Context c = a;
        final PopupWindow[] pw = new PopupWindow[1];
        final View[] content = new View[1];
        final float[] pivot = new float[2];
        final boolean[] closing = new boolean[1];
        final Runnable close = new Runnable() { public void run() {
            if (closing[0] || pw[0] == null) return; closing[0] = true;
            long dur = UiMotion.dur(c, 110);
            if (dur == 0 || content[0] == null) { pw[0].dismiss(); return; }
            content[0].animate().alpha(0f).scaleX(0.92f).scaleY(0.92f).setInterpolator(UiMotion.EMPH_ACCEL).setDuration(dur)
                .withEndAction(new Runnable() { public void run() { try { pw[0].dismiss(); } catch (RuntimeException ignored) { } } }).start();
        } };
        LinearLayout col = Ui.vbox(c); col.setPadding(0, Ui.dp(c, 6), 0, Ui.dp(c, 6));
        col.setBackground(Ui.rounded(c, Theme.POP, 14));
        for (final Item it : items) col.addView(row(c, it, 48, new Runnable() { public void run() { close.run(); pick.onPick(it.id); } }), new LinearLayout.LayoutParams(-1, -2));
        ScrollView sv = new ScrollView(c); sv.setOverScrollMode(View.OVER_SCROLL_NEVER); sv.addView(col);
        content[0] = sv;
        int mw = Math.min(Ui.dp(c, 248), root.getWidth() - Ui.dp(c, 16)), maxH = root.getHeight() - Ui.dp(c, 16);
        sv.measure(View.MeasureSpec.makeMeasureSpec(mw, View.MeasureSpec.EXACTLY), View.MeasureSpec.makeMeasureSpec(maxH, View.MeasureSpec.AT_MOST));
        int mh = sv.getMeasuredHeight();
        pw[0] = new PopupWindow(sv, mw, mh, true);
        pw[0].setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT)); pw[0].setOutsideTouchable(true); pw[0].setElevation(Ui.dp(c, 10));
        pw[0].setAnimationStyle(0);
        int x = (int) Math.max(Ui.dp(c, 8), Math.min(rightX - mw, root.getWidth() - mw - Ui.dp(c, 8)));
        int y = (int) Math.max(Ui.dp(c, 8), Math.min(topY, root.getHeight() - mh - Ui.dp(c, 8)));
        pivot[0] = Math.max(0, Math.min(mw, rightX - x)); pivot[1] = Math.max(0, Math.min(mh, topY - y));
        long dur = UiMotion.dur(c, 200);
        if (dur > 0) { sv.setPivotX(pivot[0]); sv.setPivotY(pivot[1]); sv.setAlpha(0f); sv.setScaleX(0.8f); sv.setScaleY(0.8f); }
        pw[0].showAtLocation(root, Gravity.TOP | Gravity.START, x, y);
        if (dur > 0) sv.animate().alpha(1f).scaleX(1f).scaleY(1f).setInterpolator(UiMotion.EMPH_DECEL).setDuration(dur).start();
    }

    /** Bottom sheet with an optional title and subtitle. */
    static Dialog sheet(Activity a, String title, String sub, List<Item> items, final Pick pick) {
        final Context c = a;
        final Dialog dlg = new Dialog(a, Theme.isLight() ? android.R.style.Theme_DeviceDefault_Light_Dialog_NoActionBar : android.R.style.Theme_DeviceDefault_Dialog_NoActionBar);
        dlg.requestWindowFeature(Window.FEATURE_NO_TITLE);
        final LinearLayout col = Ui.vbox(c); col.setPadding(0, Ui.dp(c, 8), 0, Ui.dp(c, 12));
        float r = Ui.dpf(c, 22);
        android.graphics.drawable.GradientDrawable bg = new android.graphics.drawable.GradientDrawable(); bg.setColor(MainActivity.SURF);
        bg.setCornerRadii(new float[]{r, r, r, r, 0, 0, 0, 0}); col.setBackground(bg);
        View grab = new View(c); grab.setBackground(Ui.rounded(c, MainActivity.SURF2, 2));
        col.addView(grab, Ui.lp(c, 36, 4, 0, 0, 0, 0, 8)); ((LinearLayout.LayoutParams) grab.getLayoutParams()).gravity = Gravity.CENTER_HORIZONTAL;
        if (title != null) {
            TextView t = Ui.tv(c, title, 16, MainActivity.TXT, true); t.setMaxLines(2); t.setEllipsize(android.text.TextUtils.TruncateAt.END);
            col.addView(t, Ui.lp(c, -1, -2, 0, 20, 6, 20, sub == null ? 8 : 2));
            if (sub != null) col.addView(Ui.line(c, sub, 12, MainActivity.MUT, false), Ui.lp(c, -1, -2, 0, 20, 0, 20, 8));
        }
        LinearLayout list = Ui.vbox(c);
        for (final Item it : items) list.addView(row(c, it, 52, new Runnable() { public void run() { dlg.dismiss(); pick.onPick(it.id); } }), new LinearLayout.LayoutParams(-1, -2));
        ScrollView sv = new ScrollView(c); sv.setOverScrollMode(View.OVER_SCROLL_NEVER); sv.addView(list);
        col.addView(sv, new LinearLayout.LayoutParams(-1, -2));
        FrameLayout host = new FrameLayout(c); host.addView(col, new FrameLayout.LayoutParams(-1, -2));
        // S12: keep the last row clear of the gesture bar. The window's own insets decide (0 when the dialog already sits above the bar).
        final int basePad = Ui.dp(c, 12);
        host.setOnApplyWindowInsetsListener(new View.OnApplyWindowInsetsListener() {
            @SuppressWarnings("deprecation")
            public android.view.WindowInsets onApplyWindowInsets(View v, android.view.WindowInsets in) {
                int nav = android.os.Build.VERSION.SDK_INT >= 30 ? in.getInsets(android.view.WindowInsets.Type.systemBars()).bottom : in.getSystemWindowInsetBottom();
                col.setPadding(0, Ui.dp(c, 8), 0, basePad + nav);
                return in;
            }
        });
        dlg.setContentView(host);
        Window w = dlg.getWindow();
        w.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
        int sw = c.getResources().getDisplayMetrics().widthPixels; // read at call time, so a rotation or unfold gives the new width
        w.setLayout(Math.min(sw, Ui.dp(c, 520)), ViewGroup.LayoutParams.WRAP_CONTENT);
        w.setGravity(Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL);
        w.addFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND); w.setDimAmount(((Theme.SCRIM >>> 24) & 0xFF) / 255f);
        w.setWindowAnimations(android.R.style.Animation_InputMethod);
        dlg.setCanceledOnTouchOutside(true);
        host.setContentDescription(title == null ? "Menu" : title);
        dlg.show();
        return dlg;
    }
}
