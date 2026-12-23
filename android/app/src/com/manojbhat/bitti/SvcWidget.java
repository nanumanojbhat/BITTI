// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.app.PendingIntent;
import android.appwidget.AppWidgetManager;
import android.appwidget.AppWidgetProvider;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.res.ColorStateList;
import android.os.Build;
import android.os.Bundle;
import android.os.SystemClock;
import android.util.SizeF;
import android.view.View;
import android.widget.RemoteViews;
import org.json.JSONArray;
import org.json.JSONObject;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * Home-screen widget (UX_PLAN R9). Two layouts: small (2x1: speeds, active count, one pause/resume button) and large (4x2: the same plus
 * the three busiest downloads with a progress bar; a tap opens that torrent). No bitmaps (RemoteViews bitmap memory cap), only text,
 * vector drawables and ProgressBars. Colours come from the active Theme at update time. Updated by BittiService after every poll,
 * throttled here to once per 3 s and skipped when nothing visible changed or no widget is placed.
 * Compile-checked only: the launcher behaviour (sizes, rounded corners, preview) is UNVERIFIED on the device.
 */
public class SvcWidget extends AppWidgetProvider {
    private static final Object LOCK = new Object();
    private static long lastAt = -100000;
    private static String lastKey = "";

    /** UX_PLAN contract: throttled to once per 3 s, skipped when no widget is placed or nothing changed. */
    static void update(Context c) { update(c, false); }

    /** Called by the service tick. force = true ignores the 3 s throttle and the "nothing changed" check. Safe from any thread. */
    static void update(Context c, boolean force) {
        synchronized (LOCK) {
            try {
                Context app = c.getApplicationContext();
                long now = SystemClock.elapsedRealtime();
                if (!force && now - lastAt < 3000) return;
                AppWidgetManager mgr = AppWidgetManager.getInstance(app);
                int[] ids = mgr.getAppWidgetIds(new ComponentName(app, SvcWidget.class));
                if (ids == null || ids.length == 0) { lastKey = ""; return; }
                lastAt = now;
                Data d = Data.read(app);
                String key = d.key();
                if (!force && key.equals(lastKey)) return;
                lastKey = key;
                render(app, mgr, ids, d);
            } catch (Throwable t) { BittiService.dlog(c, "widget: " + t); }
        }
    }

    @Override public void onUpdate(Context c, AppWidgetManager mgr, int[] ids) { renderNow(c, mgr, ids); }
    @Override public void onAppWidgetOptionsChanged(Context c, AppWidgetManager mgr, int id, Bundle options) { renderNow(c, mgr, new int[] { id }); }
    @Override public void onEnabled(Context c) { update(c, true); }

    private static void renderNow(Context c, AppWidgetManager mgr, int[] ids) {
        synchronized (LOCK) {
            try { Context app = c.getApplicationContext(); Data d = Data.read(app); lastKey = d.key(); lastAt = SystemClock.elapsedRealtime(); render(app, mgr, ids, d); }
            catch (Throwable t) { BittiService.dlog(c, "widget: " + t); }
        }
    }

    // ---------------------------------------------------------------------------------------------- data
    private static final class Row { int id; String name; int pct; }

    private static final class Data {
        boolean up, anyRunning;
        String speed, count, hold;
        List<Row> rows = new ArrayList<Row>();
        String key() {
            StringBuilder k = new StringBuilder();
            k.append(up).append(anyRunning).append('|').append(speed).append('|').append(count).append('|').append(hold);
            for (Row r : rows) k.append('|').append(r.id).append(r.name).append(r.pct);
            k.append('|').append(Theme.mode()).append(MainActivity.ACC).append(MainActivity.BG);
            return k.toString();
        }
        static Data read(Context c) {
            Theme.init(c);                                      // the widget follows the app's mode (and the system one when mode = System)
            Data d = new Data();
            d.up = BittiService.running;
            d.hold = BittiService.policyReason == null ? "" : BittiService.policyReason;
            d.anyRunning = d.up && BittiService.anyRunning() && d.hold.length() == 0;
            JSONObject st = BittiService.stats;
            int[] n = BittiService.counts();
            if (!d.up) { d.speed = "Stopped"; d.count = "Tap to start"; }
            else if (!BittiService.ready) { d.speed = "Starting"; d.count = "Engine starting"; }
            else if (d.hold.length() > 0) { d.speed = d.hold; d.count = n[0] + (n[0] == 1 ? " torrent" : " torrents"); }
            else {
                double dl = st == null ? 0 : st.optDouble("dlRate"), ul = st == null ? 0 : st.optDouble("ulRate");
                if (d.anyRunning) d.speed = "↓ " + BittiService.speed(dl) + "  ↑ " + BittiService.speed(ul);
                else d.speed = n[3] > 0 && n[3] >= n[0] - n[4] && n[0] > 0 ? "Paused" : "Idle";
                int active = n[1] + n[2];
                d.count = n[0] == 0 ? "No torrents" : active + " active · " + n[0] + " total";
            }
            JSONArray ls = BittiService.list;
            List<JSONObject> dls = new ArrayList<JSONObject>();
            if (d.up && ls != null) for (int i = 0; i < ls.length(); i++) {
                JSONObject t = ls.optJSONObject(i);
                if (t != null && t.optString("state").equals("downloading")) dls.add(t);
            }
            Collections.sort(dls, new Comparator<JSONObject>() {
                public int compare(JSONObject a, JSONObject b) { return Double.compare(b.optDouble("dlRate", 0), a.optDouble("dlRate", 0)); }
            });
            for (int i = 0; i < dls.size() && i < 3; i++) {
                Row r = new Row(); JSONObject t = dls.get(i);
                r.id = t.optInt("id", -1); r.name = t.optString("name"); r.pct = (int) Math.round(Math.max(0, Math.min(1, t.optDouble("progress", 0))) * 100);
                d.rows.add(r);
            }
            return d;
        }
    }

    // ---------------------------------------------------------------------------------------------- rendering
    private static void render(Context c, AppWidgetManager mgr, int[] ids, Data d) {
        for (int i = 0; i < ids.length; i++) {
            RemoteViews rv;
            if (Build.VERSION.SDK_INT >= 31) {
                Map<SizeF, RemoteViews> m = new HashMap<SizeF, RemoteViews>();
                m.put(new SizeF(110f, 40f), fill(c, new RemoteViews(c.getPackageName(), R.layout.svc_widget_small), d, false));
                m.put(new SizeF(250f, 110f), fill(c, new RemoteViews(c.getPackageName(), R.layout.svc_widget_large), d, true));
                rv = new RemoteViews(m);
            } else {
                Bundle o = mgr.getAppWidgetOptions(ids[i]);
                boolean large = o != null && o.getInt(AppWidgetManager.OPTION_APPWIDGET_MIN_WIDTH, 0) >= 250 && o.getInt(AppWidgetManager.OPTION_APPWIDGET_MIN_HEIGHT, 0) >= 110;
                rv = fill(c, new RemoteViews(c.getPackageName(), large ? R.layout.svc_widget_large : R.layout.svc_widget_small), d, large);
            }
            mgr.updateAppWidget(ids[i], rv);
        }
    }

    private static RemoteViews fill(Context c, RemoteViews v, Data d, boolean large) {
        int txt = MainActivity.TXT, mut = MainActivity.MUT, acc = MainActivity.ACC;
        int bgRes = Theme.isLight() ? R.drawable.svc_widget_bg_light : Theme.isAmoled() ? R.drawable.svc_widget_bg_amoled : R.drawable.svc_widget_bg;
        v.setInt(android.R.id.background, "setBackgroundResource", bgRes);
        v.setTextViewText(R.id.svc_w_title, "BITTI");
        v.setTextColor(R.id.svc_w_title, acc);
        v.setTextViewText(R.id.svc_w_speed, d.speed);
        v.setTextColor(R.id.svc_w_speed, txt);
        v.setTextViewText(R.id.svc_w_count, d.count);
        v.setTextColor(R.id.svc_w_count, mut);

        // one button: pause all while something runs, otherwise start / resume
        boolean pause = d.anyRunning;
        v.setImageViewResource(R.id.svc_w_btn, pause ? R.drawable.svc_w_pause : R.drawable.svc_w_play);
        v.setInt(R.id.svc_w_btn, "setColorFilter", Theme.ON_ACC);
        if (Build.VERSION.SDK_INT >= 31) v.setColorStateList(R.id.svc_w_btn, "setBackgroundTintList", ColorStateList.valueOf(acc));
        v.setContentDescription(R.id.svc_w_btn, pause ? "Pause all" : d.up ? "Resume all" : "Start BITTI");
        Intent bi = new Intent(c, BittiService.class);
        if (d.up) bi.setAction(pause ? BittiService.ACTION_PAUSE_ALL : BittiService.ACTION_RESUME_ALL);
        v.setOnClickPendingIntent(R.id.svc_w_btn, PendingIntent.getForegroundService(c, 21, bi, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT));

        // a tap anywhere else opens BITTI (a PendingIntent to the activity, not a broadcast trampoline)
        Intent open = new Intent(c, MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_SINGLE_TOP | Intent.FLAG_ACTIVITY_CLEAR_TOP);
        v.setOnClickPendingIntent(android.R.id.background, PendingIntent.getActivity(c, 20, open, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT));
        v.setContentDescription(android.R.id.background, "BITTI. " + d.speed + ". " + d.count);

        if (large) {
            int[] row = { R.id.svc_w_row1, R.id.svc_w_row2, R.id.svc_w_row3 };
            int[] name = { R.id.svc_w_name1, R.id.svc_w_name2, R.id.svc_w_name3 };
            int[] pct = { R.id.svc_w_pct1, R.id.svc_w_pct2, R.id.svc_w_pct3 };
            int[] bar = { R.id.svc_w_bar1, R.id.svc_w_bar2, R.id.svc_w_bar3 };
            for (int i = 0; i < 3; i++) {
                if (i < d.rows.size()) {
                    Row r = d.rows.get(i);
                    v.setViewVisibility(row[i], View.VISIBLE);
                    v.setTextViewText(name[i], r.name); v.setTextColor(name[i], txt);
                    v.setTextViewText(pct[i], r.pct + "%"); v.setTextColor(pct[i], mut);
                    v.setProgressBar(bar[i], 100, r.pct, false);
                    if (Build.VERSION.SDK_INT >= 31) {
                        v.setColorStateList(bar[i], "setProgressTintList", ColorStateList.valueOf(acc));
                        v.setColorStateList(bar[i], "setProgressBackgroundTintList", ColorStateList.valueOf(MainActivity.SURF2));
                    }
                    v.setContentDescription(row[i], r.name + ", " + r.pct + " percent");
                    if (r.id >= 0) v.setOnClickPendingIntent(row[i], BittiService.detailsPi(c, r.id, false, 3000 + (r.id & 0xFFFF)));
                } else v.setViewVisibility(row[i], View.GONE);
            }
            v.setViewVisibility(R.id.svc_w_empty, d.rows.isEmpty() ? View.VISIBLE : View.GONE);
            v.setTextColor(R.id.svc_w_empty, mut);
        }
        return v;
    }
}
