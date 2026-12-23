// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.app.Activity;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.drawable.GradientDrawable;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;

/** One remove confirmation for every entry point: a checkbox "Also delete downloaded files" and a red warning when it is on. */
final class RemoveSheet {
    interface Done { void onConfirm(boolean deleteFiles); }

    private RemoveSheet() { }

    /** Draws the checkbox: rounded square, filled with the accent (or red for destructive) and a tick when on. */
    private static final class Box extends View {
        boolean on; int onColor = MainActivity.ACC;
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        Box(Context c) { super(c); }
        @Override protected void onDraw(Canvas cv) {
            float w = getWidth(), h = getHeight(), r = Ui.dpf(getContext(), 6), s = Ui.dpf(getContext(), 2);
            p.setStyle(on ? Paint.Style.FILL : Paint.Style.STROKE); p.setStrokeWidth(s);
            p.setColor(on ? onColor : MainActivity.MUT);
            cv.drawRoundRect(s / 2, s / 2, w - s / 2, h - s / 2, r, r, p);
            if (on) {
                p.setStyle(Paint.Style.STROKE); p.setColor(0xFFFFFFFF); p.setStrokeCap(Paint.Cap.ROUND); p.setStrokeWidth(Ui.dpf(getContext(), 2.4f));
                cv.drawLine(w * 0.26f, h * 0.52f, w * 0.43f, h * 0.69f, p);
                cv.drawLine(w * 0.43f, h * 0.69f, w * 0.75f, h * 0.31f, p);
            }
        }
    }

    /**
     * @param what    short description ("Big Buck Bunny" / "3 torrents")
     * @param sizeTxt downloaded size on disk, or null
     */
    static void show(final Activity a, final int[] ids, String what, String sizeTxt, final Done done) {
        final Context c = a;
        LinearLayout col = Ui.vbox(c);
        TextView msg = Ui.tv(c, "“" + what + "” will be removed from BITTI.", 14, MainActivity.MUT, false);
        col.addView(msg, Ui.lp(c, -1, -2, 0, 20, 2, 20, 12));

        final TextView last = Ui.tv(c, "", 14, MainActivity.AMB, true); last.setLineSpacing(0, 1.12f); last.setVisibility(View.GONE); last.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        col.addView(last, Ui.lp(c, -1, -2, 0, 20, 0, 20, 12));
        new Thread(new Runnable() { public void run() { // is this the last visible full copy?
            for (int i = 0; i < ids.length && i < 50; i++) try { org.json.JSONObject r = Rpc.object("torrents.lastCopy", Rpc.id(ids[i])); if (r.optBoolean("warn")) { final String s = r.optString("text"); a.runOnUiThread(new Runnable() { public void run() { last.setText(s); last.setVisibility(View.VISIBLE); } }); return; } } catch (Throwable ignored) { return; }
        } }, "bitti-lastcopy").start();

        final LinearLayout row = Ui.hbox(c);
        row.setBackground(Ui.ripple(Ui.rounded(c, MainActivity.SURF2, 14), 0x22FFFFFF));
        row.setClickable(true); row.setMinimumHeight(Ui.dp(c, 60));
        final Box box = new Box(c);
        row.addView(box, Ui.lp(c, 24, 24, 0, 16, 0, 14, 0));
        LinearLayout tx = Ui.vbox(c);
        tx.addView(Ui.tv(c, "Also delete downloaded files", 15, MainActivity.TXT, true));
        tx.addView(Ui.tv(c, sizeTxt == null ? "Frees the space on your phone" : "Frees " + sizeTxt + " on your phone", 12, MainActivity.MUT, false));
        row.addView(tx, Ui.lp(c, 0, -2, 1, 0, 10, 12, 10));
        col.addView(row, Ui.lp(c, -1, -2, 0, 16, 0, 16, 0));
        row.setContentDescription("Also delete downloaded files");

        final LinearLayout warn = Ui.hbox(c);
        GradientDrawable wb = Ui.rounded(c, Ui.alpha(MainActivity.RED, 0x26), 12);
        warn.setBackground(wb);
        TextView wt = Ui.tv(c, "Files are deleted from your phone for good. This cannot be undone.", 13, MainActivity.RED, false);
        warn.addView(wt, Ui.lp(c, 0, -2, 1, 14, 11, 14, 11));
        col.addView(warn, Ui.lp(c, -1, -2, 0, 16, 10, 16, 6));
        warn.setVisibility(View.GONE);
        warn.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);

        LinearLayout foot = Ui.hbox(c);
        final TextView cancel = Ui.tv(c, "Cancel", 15, MainActivity.TXT, true);
        cancel.setGravity(Gravity.CENTER);
        cancel.setBackground(Ui.ripple(Ui.rounded(c, MainActivity.SURF2, 14), 0x22FFFFFF));
        final TextView ok = Ui.tv(c, "Remove", 15, 0xFFFFFFFF, true);
        ok.setGravity(Gravity.CENTER);
        final GradientDrawable okBg = Ui.rounded(c, MainActivity.ACC, 14);
        ok.setBackground(Ui.ripple(okBg, 0x33FFFFFF));
        foot.addView(cancel, Ui.lp(c, 0, 52, 1, 16, 12, 6, 16));
        foot.addView(ok, Ui.lp(c, 0, 52, 1, 6, 12, 16, 16));

        final UiSheet.Handle h = UiSheet.show(a, col, "Remove torrent" + (what.endsWith("torrents") ? "s" : ""), foot);
        row.setOnClickListener(new View.OnClickListener() { public void onClick(View v) {
            box.on = !box.on; box.onColor = MainActivity.RED; box.invalidate();
            UiHaptic.toggle(row, box.on);
            warn.setVisibility(box.on ? View.VISIBLE : View.GONE);
            ok.setText(box.on ? "Delete files" : "Remove");
            okBg.setColor(box.on ? MainActivity.RED : MainActivity.ACC);
        } });
        cancel.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { h.dismiss(); } });
        ok.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { boolean f = box.on; h.dismiss(); done.onConfirm(f); } });
    }
}
