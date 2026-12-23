// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.view.Gravity;
import android.view.View;
import android.widget.CompoundButton;
import android.widget.LinearLayout;
import android.widget.Switch;
import android.widget.TextView;
import org.json.JSONArray;
import org.json.JSONObject;

/** "Session status": the speed graph (here only), big live speeds, counts, totals, seeds/peers, turtle mode, DHT nodes. */
final class HomeSession {
    private final MainActivity a;
    private final Context c;
    private final HomeGraph graph;
    private final TextView tvDown, tvUp, tvTurtleSub;
    private final TextView[] stat = new TextView[8];
    private final LinearLayout[] cells = new LinearLayout[6];
    private final TextView vDownTot, vUpTot, vRatio, vDht, vPort, vNet, vSeeds, vPeers, vLeech;
    private final Switch swTurtle;
    private boolean setting;

    HomeSession(MainActivity host, LinearLayout body) {
        a = host; c = host;
        LinearLayout card = Ui.vbox(c); card.setBackground(Ui.rounded(c, MainActivity.SURF, 16)); card.setPadding(dp(16), dp(14), dp(16), dp(12));
        LinearLayout sp = Ui.hbox(c);
        LinearLayout dcol = Ui.vbox(c); dcol.addView(Ui.tv(c, "Download", 11, MainActivity.MUT, true));
        tvDown = Ui.line(c, "0 B/s", 24, MainActivity.ACC, true); tvDown.setPadding(0, dp(2), 0, 0); dcol.addView(tvDown);
        LinearLayout ucol = Ui.vbox(c); ucol.addView(Ui.tv(c, "Upload", 11, MainActivity.MUT, true));
        tvUp = Ui.line(c, "0 B/s", 24, MainActivity.GRN, true); tvUp.setPadding(0, dp(2), 0, 0); ucol.addView(tvUp);
        sp.addView(dcol, Ui.lp(c, 0, -2, 1, 0, 0, 8, 0)); sp.addView(ucol, Ui.lp(c, 0, -2, 1, 0, 0, 0, 0));
        card.addView(sp);
        graph = new HomeGraph(c); card.addView(graph, Ui.lp(c, -1, 150, 0, 0, 10, 0, 0));
        LinearLayout leg = Ui.hbox(c);
        leg.addView(new Dot(c, MainActivity.ACC), Ui.lp(c, 10, 10, 0, 0, 0, 6, 0)); leg.addView(Ui.tv(c, "Download", 12, MainActivity.MUT, false), Ui.lp(c, -2, -2, 0, 0, 0, 16, 0));
        leg.addView(new Dot(c, MainActivity.GRN), Ui.lp(c, 10, 10, 0, 0, 0, 6, 0)); leg.addView(Ui.tv(c, "Upload", 12, MainActivity.MUT, false));
        card.addView(leg, Ui.lp(c, -2, -2, 0, 0, 6, 0, 0));
        body.addView(card, Ui.lp(c, -1, -2, 0, 12, 4, 12, 0));

        body.addView(section("Torrents"));
        LinearLayout g1 = Ui.vbox(c);
        String[] names = {"Total", "Downloading", "Seeding", "Paused", "Queued", "Errors"};
        LinearLayout r1 = Ui.hbox(c), r2 = Ui.hbox(c);
        for (int i = 0; i < 6; i++) {
            LinearLayout cell = Ui.vbox(c); cell.setPadding(dp(14), dp(12), dp(10), dp(12)); cell.setBackground(Ui.rounded(c, MainActivity.SURF, 14));
            cell.setFocusable(true); cell.setContentDescription(names[i]); cells[i] = cell;
            stat[i] = Ui.tv(c, "0", 22, MainActivity.TXT, true); cell.addView(stat[i]);
            TextView l = Ui.line(c, names[i], 12, MainActivity.MUT, false); l.setPadding(0, dp(2), 0, 0); cell.addView(l);
            stat[i].setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO); l.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
            (i < 3 ? r1 : r2).addView(cell, Ui.lp(c, 0, -2, 1, i % 3 == 0 ? 0 : 8, 0, 0, 0));
        }
        g1.addView(r1, Ui.lp(c, -1, -2, 0, 0, 0, 0, 8)); g1.addView(r2);
        body.addView(g1, Ui.lp(c, -1, -2, 0, 12, 0, 12, 0));

        body.addView(section("Connections"));
        vSeeds = val(); vPeers = val(); vLeech = val(); vDht = val(); vPort = val(); vNet = val();
        body.addView(group(row("Seeds connected", vSeeds), row("Peers connected", vPeers), row("Leechers connected", vLeech), row("DHT nodes", vDht), row("Listening port", vPort), row("Network", vNet)));

        body.addView(section("Totals"));
        vDownTot = val(); vUpTot = val(); vRatio = val();
        body.addView(group(row("Downloaded", vDownTot), row("Uploaded", vUpTot), row("Overall ratio", vRatio)));

        body.addView(section("Speed"));
        swTurtle = new Switch(c); swTurtle.setContentDescription("Turtle mode");
        LinearLayout tr = row("Turtle mode", swTurtle);
        tvTurtleSub = Ui.tv(c, "", 12, MainActivity.MUT, false); tvTurtleSub.setPadding(0, dp(2), 0, 0);
        ((LinearLayout) tr.getChildAt(0)).addView(tvTurtleSub);
        tr.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { swTurtle.toggle(); } });
        swTurtle.setOnCheckedChangeListener(new CompoundButton.OnCheckedChangeListener() { public void onCheckedChanged(CompoundButton b, boolean on) { if (!setting) a.setTurtle(on); } });
        body.addView(group(tr));
        View pad = new View(c); body.addView(pad, new LinearLayout.LayoutParams(-1, dp(24)));
    }

    private int dp(float v) { return Ui.dp(c, v); }
    private TextView section(String t) { TextView x = Ui.tv(c, t, 13, MainActivity.MUT, true); x.setPadding(dp(18), dp(20), dp(18), dp(6)); if (android.os.Build.VERSION.SDK_INT >= 28) x.setAccessibilityHeading(true); x.setContentDescription(t); return x; }
    private TextView val() { TextView t = Ui.tv(c, "—", 14, MainActivity.TXT, false); t.setGravity(Gravity.END); t.setSingleLine(true); return t; }
    private LinearLayout row(String title, View right) {
        LinearLayout r = Ui.hbox(c); r.setPadding(dp(18), dp(12), dp(18), dp(12)); r.setMinimumHeight(dp(52)); r.setBackgroundColor(MainActivity.SURF);
        LinearLayout left = Ui.vbox(c); left.addView(Ui.tv(c, title, 15, MainActivity.TXT, false));
        r.addView(left, Ui.lp(c, 0, -2, 1, 0, 0, 8, 0)); r.addView(right); return r;
    }
    private LinearLayout group(View... rows) {
        LinearLayout g = Ui.vbox(c); g.setBackground(Ui.rounded(c, MainActivity.SURF, 14)); g.setClipToOutline(true); g.setOutlineProvider(android.view.ViewOutlineProvider.BACKGROUND);
        for (int i = 0; i < rows.length; i++) { if (i > 0) g.addView(Ui.hair(c, MainActivity.BG)); g.addView(rows[i]); }
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-1, -2); p.setMargins(dp(12), 0, dp(12), 0); g.setLayoutParams(p); return g;
    }
    private static final class Dot extends View {
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        Dot(Context c, int col) { super(c); p.setColor(col); setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO); }
        @Override protected void onDraw(Canvas cv) { cv.drawCircle(getWidth() / 2f, getHeight() / 2f, getWidth() / 2f, p); }
    }

    /** Called once a second while the page is visible. */
    void refresh() {
        JSONObject st = BittiService.stats; JSONArray ls = BittiService.list;
        boolean ok = BittiService.ready && st != null;
        tvDown.setText(ok ? Fmt.speed(st.optDouble("dlRate")) : "—"); tvUp.setText(ok ? Fmt.speed(st.optDouble("ulRate")) : "—");
        graph.setData(BittiService.history());
        int[] n = BittiService.counts(); int queued = 0; double dTot = 0, uTot = 0;
        if (ls != null) for (int i = 0; i < ls.length(); i++) {
            JSONObject t = ls.optJSONObject(i); if (t == null) continue;
            if (t.optString("state").equals("queued")) queued++;
            dTot += Math.max(0, t.optDouble("downloaded", 0)); uTot += Math.max(0, t.optDouble("uploaded", 0));
        }
        if (n != null && n.length >= 7) {
            stat[0].setText(String.valueOf(n[0])); stat[1].setText(String.valueOf(n[1])); stat[2].setText(String.valueOf(n[2])); stat[3].setText(String.valueOf(n[3]));
            stat[4].setText(String.valueOf(queued)); stat[5].setText(String.valueOf(n[4]));
            String[] cn = {"Total", "Downloading", "Seeding", "Paused", "Queued", "Errors"};
            for (int i = 0; i < 6; i++) cells[i].setContentDescription(cn[i] + ", " + stat[i].getText());
            stat[5].setTextColor(n[4] > 0 ? MainActivity.RED : MainActivity.TXT);
            vSeeds.setText(String.valueOf(n[5])); vPeers.setText(String.valueOf(n[6])); vLeech.setText(String.valueOf(Math.max(0, n[6] - n[5])));
        }
        int dht = ok ? st.optInt("dhtNodes", -1) : -1, port = ok ? st.optInt("port", 0) : 0; String net = ok ? st.optString("network", "") : "";
        vDht.setText(dht >= 0 ? String.valueOf(dht) : "—"); vPort.setText(port > 0 ? String.valueOf(port) : "—"); vNet.setText(net.length() > 0 ? net : "—");
        vDownTot.setText(Fmt.size(dTot)); vUpTot.setText(Fmt.size(uTot)); vRatio.setText(dTot > 0 ? Fmt.ratio(uTot / dTot) : "—");
        boolean tur = Prefs.turtle(c);
        if (swTurtle.isChecked() != tur && System.currentTimeMillis() > a.turtleHold()) { setting = true; swTurtle.setChecked(tur); setting = false; }
        tvTurtleSub.setText("Limits ↓ " + Prefs.turtleDl(c) + " KB/s  ↑ " + Prefs.turtleUl(c) + " KB/s");
    }
}
