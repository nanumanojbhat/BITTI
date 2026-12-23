// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.os.SystemClock;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.AbsListView;
import android.widget.BaseAdapter;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.TextView;
import org.json.JSONArray;
import org.json.JSONObject;
import java.util.ArrayList;
import java.util.List;

/** Trackers tab: status dot, URL, status text, scrape numbers and a live next-announce countdown. */
final class DetTrackersPage extends LinearLayout {
    private final ListView list;
    private final TextView head1, head2, empty;
    private final List<JSONObject> items = new ArrayList<JSONObject>();
    private long fetchedAt;
    private final Adapter adapter = new Adapter();
    private boolean loaded;
    private String error;

    private final DetHost host;

    DetTrackersPage(Context c, final DetHost h) {
        super(c);
        host = h;
        setOrientation(VERTICAL);
        LinearLayout card = DetUi.vbox(c);
        card.setBackground(DetUi.rounded(c, MainActivity.SURF, 14)); card.setPadding(DetUi.dp(c, 14), DetUi.dp(c, 10), DetUi.dp(c, 8), DetUi.dp(c, 6));
        head1 = DetUi.line(c, "Trackers", 15, MainActivity.TXT, true); head2 = DetUi.line(c, "", 12, MainActivity.MUT, false);
        card.addView(head1); card.addView(head2, DetUi.lp(c, -1, -2, 0, 0, 3, 6, 4));
        LinearLayout btns = DetUi.hbox(c);
        btns.addView(DetUi.pill(c, DetGlyph.ANNOUNCE, "Re-announce", MainActivity.SURF2, new View.OnClickListener() { public void onClick(View v) { h.haptic(v, true); h.reannounce(); } }), DetUi.lp(c, 0, -2, 1, 0, 0, 6, 0));
        btns.addView(DetUi.pill(c, DetGlyph.PLUS, "Add tracker", MainActivity.SURF2, new View.OnClickListener() { public void onClick(View v) { h.haptic(v, true); h.promptAddTracker(); } }), DetUi.lp(c, 0, -2, 1, 0, 0, 6, 0));
        card.addView(btns);
        addView(card, DetUi.lp(c, -1, -2, 0, 12, 10, 12, 4));
        list = new ListView(c); list.setDivider(null); list.setDividerHeight(DetUi.dp(c, 6)); list.setSelector(android.R.color.transparent);
        list.setClipToPadding(false); list.setPadding(DetUi.dp(c, 8), DetUi.dp(c, 4), DetUi.dp(c, 8), DetUi.dp(c, 110));
        list.setOverScrollMode(OVER_SCROLL_NEVER); list.setAdapter(adapter);
        list.setOnItemLongClickListener(new android.widget.AdapterView.OnItemLongClickListener() {
            public boolean onItemLongClick(android.widget.AdapterView<?> a, View v, int pos, long id) {
                if (pos < 0 || pos >= items.size()) return false;
                String u = items.get(pos).optString("url", ""); if (u.length() == 0) return false;
                host.copy("Tracker URL", u, "Tracker URL copied"); return true;
            }
        });
        empty = DetUi.tv(c, "Loading trackers…", 14, MainActivity.MUT, false); empty.setGravity(Gravity.CENTER); empty.setPadding(DetUi.dp(c, 28), DetUi.dp(c, 30), DetUi.dp(c, 28), DetUi.dp(c, 30));
        FrameLayout fl = new FrameLayout(c);
        fl.addView(list, new FrameLayout.LayoutParams(-1, -1)); fl.addView(empty, new FrameLayout.LayoutParams(-1, -2, Gravity.CENTER));
        addView(fl, new LayoutParams(-1, 0, 1f));
    }

    void setError(String e) { error = e; refreshEmpty(); }

    void setTrackers(JSONArray a) {
        error = null; loaded = true; fetchedAt = SystemClock.uptimeMillis();
        items.clear();
        for (int i = 0; i < a.length(); i++) { JSONObject o = a.optJSONObject(i); if (o != null) items.add(o); }
        int w = 0; for (JSONObject o : items) if (o.optBoolean("working", false)) w++;
        head1.setText(items.isEmpty() ? "No trackers" : w + " of " + items.size() + (items.size() == 1 ? " tracker working" : " trackers working"));
        head2.setText(items.isEmpty() ? "Peers come from DHT and peer exchange" : "Announces refresh every 2 s while this tab is open");
        adapter.notifyDataSetChanged(); refreshEmpty();
    }

    /** Called once per second so countdowns keep ticking between fetches. */
    void tick() { if (!items.isEmpty()) adapter.notifyDataSetChanged(); }

    private void refreshEmpty() {
        String m = null;
        if (error != null) m = "Tracker details are not available right now.\n" + error;
        else if (!loaded) m = "Loading trackers…";
        else if (items.isEmpty()) m = "This torrent has no trackers.\nBITTI can still find peers through DHT and peer exchange, unless the torrent is private.";
        empty.setText(m == null ? "" : m); empty.setVisibility(m == null ? GONE : VISIBLE);
    }

    private String countdown(JSONObject o) {
        long n = o.optLong("nextIn", -1);
        if (n < 0) return "Next announce: waiting";
        long left = Math.max(0, n - (SystemClock.uptimeMillis() - fetchedAt) / 1000);
        return left == 0 ? "Announcing now" : "Next announce in " + DetUi.dur(left);
    }

    private final class Adapter extends BaseAdapter {
        public int getCount() { return items.size(); }
        public Object getItem(int i) { return items.get(i); }
        public long getItemId(int i) { return i; }
        public View getView(int i, View v, ViewGroup p) { TrackerRow r = v instanceof TrackerRow ? (TrackerRow) v : new TrackerRow(getContext()); r.bind(items.get(i), countdown(items.get(i))); return r; }
    }

    private static final class TrackerRow extends LinearLayout {
        private final DetGlyph dot; private final TextView url, def, status, stats, next;
        TrackerRow(Context c) {
            super(c);
            setOrientation(HORIZONTAL);
            setPadding(DetUi.dp(c, 12), DetUi.dp(c, 10), DetUi.dp(c, 12), DetUi.dp(c, 10)); setMinimumHeight(DetUi.dp(c, 64));
            setBackground(DetUi.rounded(c, MainActivity.SURF, 12));
            dot = new DetGlyph(c, DetGlyph.DOT, MainActivity.GRN);
            addView(dot, DetUi.lp(c, 14, 14, 0, 0, 2, 10, 0));
            LinearLayout col = DetUi.vbox(c);
            LinearLayout l1 = DetUi.hbox(c);
            url = DetUi.tv(c, "", 13, MainActivity.TXT, true); url.setMaxLines(2); url.setEllipsize(TextUtils.TruncateAt.MIDDLE);
            l1.addView(url, DetUi.lp(c, 0, -2, 1, 0, 0, 6, 0));
            def = DetUi.line(c, "default", 10, MainActivity.MUT, false); def.setPadding(DetUi.dp(c, 5), DetUi.dp(c, 1), DetUi.dp(c, 5), DetUi.dp(c, 1));
            def.setBackground(DetUi.rounded(c, DetUi.alpha(MainActivity.MUT, 0x22), 6)); def.setContentDescription("Built-in default tracker");
            l1.addView(def);
            col.addView(l1);
            status = DetUi.tv(c, "", 12, MainActivity.MUT, false); status.setMaxLines(2); status.setEllipsize(TextUtils.TruncateAt.END);
            col.addView(status, DetUi.lp(c, -1, -2, 0, 0, 3, 0, 0));
            stats = DetUi.line(c, "", 12, MainActivity.MUT, false); col.addView(stats, DetUi.lp(c, -1, -2, 0, 0, 2, 0, 0));
            next = DetUi.line(c, "", 12, MainActivity.MUT, false); col.addView(next, DetUi.lp(c, -1, -2, 0, 0, 2, 0, 0));
            addView(col, DetUi.lp(c, 0, -2, 1, 0, 0, 0, 0));
            setLayoutParams(new AbsListView.LayoutParams(-1, -2));
            DetUi.quiet(dot, url, def, status, stats, next, col);
        }
        void bind(JSONObject o, String countdown) {
            boolean w = o.optBoolean("working", false);
            dot.set(DetGlyph.DOT, w ? MainActivity.GRN : MainActivity.AMB, 0);
            dot.setContentDescription(w ? "Working" : "Not working");
            url.setText(o.optString("url", ""));
            def.setVisibility(o.optBoolean("isDefault", false) ? VISIBLE : GONE);
            String st = o.optString("status", ""); if (st.length() == 0) st = w ? "Working" : "Not contacted yet";
            status.setText(st); status.setTextColor(w ? MainActivity.GRN : MainActivity.AMB);
            int s = o.optInt("seeds", -1), l = o.optInt("leechers", -1), p = o.optInt("peersGot", 0);
            stats.setText("Seeds " + (s >= 0 ? s : "—") + "  ·  Leechers " + (l >= 0 ? l : "—") + "  ·  Peers received " + p);
            next.setText(countdown);
            setContentDescription(o.optString("url", "") + ", " + (w ? "working" : "not working") + ", " + st + ", seeds " + (s >= 0 ? String.valueOf(s) : "unknown") + ", leechers " + (l >= 0 ? String.valueOf(l) : "unknown")
                + ", " + p + " peers received, " + countdown + ". Long press to copy the URL.");
        }
    }
}
