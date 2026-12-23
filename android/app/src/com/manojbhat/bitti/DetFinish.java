// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;
import org.json.JSONArray;
import org.json.JSONObject;

/** First card of the Overview tab: whether this download can finish, why it is not faster, and when full copies tend to be online. Everything comes from the engine. */
final class DetFinish extends LinearLayout {
    private final DetHost host; private final PieceMap map; private final TextView head, real, speedLab, speed, diary; private final Shares shares; private final LinearLayout btns;
    private long lastDoc; private boolean active, busy;

    DetFinish(Context c, DetHost h) {
        super(c); host = h; setOrientation(VERTICAL); setBackground(DetUi.rounded(c, MainActivity.SURF, 16)); int p = DetUi.dp(c, 16); setPadding(p, p, p, p);
        map = new PieceMap(c); addView(map, new LayoutParams(-1, DetUi.dp(c, 22)));
        head = DetUi.tv(c, "", 16, MainActivity.TXT, true); head.setLineSpacing(0, 1.15f); addView(head, DetUi.lp(c, -1, -2, 0, 0, 12, 0, 0));
        real = DetUi.tv(c, "", 14, MainActivity.AMB, true); real.setLineSpacing(0, 1.12f); addView(real, DetUi.lp(c, -1, -2, 0, 0, 8, 0, 0));
        speedLab = DetUi.line(c, "Why not faster?", 12, MainActivity.MUT, true); addView(speedLab, DetUi.lp(c, -1, -2, 0, 0, 18, 0, 0));
        shares = new Shares(c); addView(shares, DetUi.lp(c, -1, DetUi.dp(c, 6), 0, 0, 8, 0, 0));
        speed = DetUi.tv(c, "", 13, MainActivity.TXT, false); speed.setLineSpacing(0, 1.15f); addView(speed, DetUi.lp(c, -1, -2, 0, 0, 8, 0, 0));
        diary = DetUi.tv(c, "", 13, MainActivity.MUT, false); diary.setLineSpacing(0, 1.15f); addView(diary, DetUi.lp(c, -1, -2, 0, 0, 12, 0, 0));
        btns = DetUi.hbox(c);
        btns.addView(btn(c, "Copy what I need", new OnClickListener() { public void onClick(View v) { host.parcelNeed(); } }), DetUi.lp(c, 0, -2, 1, 0, 0, 8, 0));
        btns.addView(btn(c, "Open a parcel", new OnClickListener() { public void onClick(View v) { host.parcelOpen(); } }), DetUi.lp(c, 0, -2, 1, 0, 0, 0, 0));
        addView(btns, DetUi.lp(c, -1, -2, 0, 0, 14, 0, 0));
        DetUi.quiet(map, shares); setVisibility(GONE);
    }
    static TextView btn(Context c, String s, OnClickListener l) {
        TextView t = DetUi.line(c, s, 13, MainActivity.TXT, true); t.setGravity(android.view.Gravity.CENTER); t.setMinHeight(DetUi.dp(c, 48)); t.setPadding(DetUi.dp(c, 8), 0, DetUi.dp(c, 8), 0);
        t.setBackground(DetUi.ripple(c, DetUi.rounded(c, MainActivity.SURF2, 12), 12)); t.setClickable(true); t.setFocusable(true); t.setOnClickListener(l); DetUi.asButton(t); return t;
    }
    void setActive(boolean a) { active = a; }
    private static void put(TextView t, String s, int col) { t.setText(s); t.setTextColor(col); t.setVisibility(s.length() == 0 ? GONE : VISIBLE); }

    void update(JSONObject t) {
        String m = t.optString("map", ""), st = t.optString("state"), wait = t.optString("waitWhy", ""), dia = t.optString("diary", ""), rt = t.optString("realityText", "");
        boolean done = t.optDouble("progress", 0) >= 0.9999, dl = st.equals("downloading"); int nobody = t.optInt("missNobody", 0), rl = t.optInt("reality", 0); double reach = t.optDouble("reach", -1);
        boolean show = m.length() > 0 && !done && !st.equals("checking") || rl >= 2 || dia.length() > 0;
        setVisibility(show ? VISIBLE : GONE); if (!show) return;
        boolean open = m.length() > 0 && !done; map.setVisibility(open ? VISIBLE : GONE);
        if (open) {
            map.set(m, Theme.DL, !dl); String f = t.optString("finishText", "");
            String s = wait.length() > 0 ? wait + "." : dl ? (f.length() > 0 ? f : "No peer is connected yet, so it is not known whether this can finish.") : "Paused. Resume to see whether connected peers can finish this.";
            put(head, s, nobody > 0 || wait.length() > 0 ? MainActivity.AMB : reach >= 1 && dl ? MainActivity.GRN : MainActivity.TXT);
        } else put(head, "", MainActivity.TXT);
        put(real, rl >= 2 ? rt + (rl >= 3 && st.equals("paused") ? " Resume only if you trust it." : "") : "", rl >= 3 ? MainActivity.RED : MainActivity.AMB);
        String sp = dl && !done ? t.optString("speedText", "") : ""; int v = sp.length() == 0 ? GONE : VISIBLE; speedLab.setVisibility(v); shares.setVisibility(v); put(speed, sp, MainActivity.TXT);
        put(diary, dia, MainActivity.MUT); btns.setVisibility(open && !t.optBoolean("isPrivate") ? VISIBLE : GONE);
        long now = android.os.SystemClock.uptimeMillis();
        if (v == VISIBLE && active && !busy && now - lastDoc > 2500 && Rpc.ready()) {
            busy = true; lastDoc = now; final int id = host.torrentId();
            host.bg(new Runnable() { public void run() { JSONObject o = null; try { o = Rpc.object("torrents.doctor", Rpc.id(id)); } catch (Throwable ignored) { } final JSONObject r = o;
                host.ui(new Runnable() { public void run() { busy = false; if (r != null) shares.set(r.optJSONArray("shares")); } }); } });
        }
    }

    /** One bar, split by the measured share of each cause. */
    private static final class Shares extends View {
        private JSONArray a; private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        Shares(Context c) { super(c); }
        void set(JSONArray x) { a = x; invalidate(); }
        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), x = 0, g = h * 0.3f; int sum = 0; p.setColor(MainActivity.SURF2); c.drawRoundRect(0, 0, w, h, h / 2, h / 2, p); if (a == null) return;
            for (int i = 0; i < a.length(); i++) sum += a.optJSONObject(i).optInt("pct"); if (sum <= 0) return;
            for (int i = 0; i < a.length(); i++) { JSONObject o = a.optJSONObject(i); String k = o.optString("cause"); float q = w * o.optInt("pct") / sum;
                p.setColor(k.equals("limit") || k.equals("disk") ? MainActivity.AMB : k.equals("remote") ? Theme.DL : k.equals("choked") ? 0xFFA78BFA : MainActivity.MUT); if (q > g * 2) c.drawRoundRect(x, 0, x + q - g, h, h / 2, h / 2, p); x += q; }
        }
    }
}
