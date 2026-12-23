// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.AdapterView;
import android.widget.BaseAdapter;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.TextView;
import org.json.JSONArray;
import org.json.JSONObject;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.List;

/** Peers tab: live list refreshed every 2 s, sorted by speed, with a summary header and a friendly empty state. */
final class DetPeersPage extends LinearLayout {
    private final ListView list;
    private final TextView head1, head2, empty;
    private final List<JSONObject> peers = new ArrayList<JSONObject>();
    private final Adapter adapter = new Adapter();
    private String state = "";
    private String error = null;
    private boolean loaded;

    private final DetHost host;

    DetPeersPage(Context c, final DetHost h) {
        super(c);
        host = h;
        setOrientation(VERTICAL);
        LinearLayout card = DetUi.hbox(c);
        card.setBackground(DetUi.rounded(c, MainActivity.SURF, 14)); card.setPadding(DetUi.dp(c, 14), DetUi.dp(c, 8), DetUi.dp(c, 8), DetUi.dp(c, 8));
        LinearLayout t = DetUi.vbox(c);
        head1 = DetUi.line(c, "Peers", 15, MainActivity.TXT, true);
        head2 = DetUi.line(c, "", 12, MainActivity.MUT, false);
        t.addView(head1); t.addView(head2, DetUi.lp(c, -1, -2, 0, 0, 3, 0, 0));
        card.addView(t, DetUi.lp(c, 0, -2, 1, 0, 0, 8, 0));
        card.addView(DetUi.pill(c, DetGlyph.PLUS, "Add peer", MainActivity.SURF2, new View.OnClickListener() { public void onClick(View v) { h.haptic(v, true); h.promptAddPeer(); } }), new LayoutParams(-2, -2));
        addView(card, DetUi.lp(c, -1, -2, 0, 12, 10, 12, 4));
        list = new ListView(c); list.setDivider(null); list.setDividerHeight(DetUi.dp(c, 6)); list.setSelector(android.R.color.transparent);
        list.setClipToPadding(false); list.setPadding(DetUi.dp(c, 8), DetUi.dp(c, 4), DetUi.dp(c, 8), DetUi.dp(c, 110));
        list.setOverScrollMode(OVER_SCROLL_NEVER); list.setAdapter(adapter);
        list.setOnItemLongClickListener(new AdapterView.OnItemLongClickListener() {
            public boolean onItemLongClick(AdapterView<?> a, View v, int pos, long id) {
                if (pos < 0 || pos >= peers.size()) return false;
                String ad = peers.get(pos).optString("addr", ""); if (ad.length() == 0) return false;
                host.copy("Peer address", ad, "Address copied: " + ad); return true;
            }
        });
        empty = DetUi.tv(c, "", 14, MainActivity.MUT, false); empty.setGravity(Gravity.CENTER); empty.setPadding(DetUi.dp(c, 28), DetUi.dp(c, 30), DetUi.dp(c, 28), DetUi.dp(c, 30));
        empty.setLineSpacing(0, 1.15f);
        FrameLayout fl = new FrameLayout(c);
        fl.addView(list, new FrameLayout.LayoutParams(-1, -1)); fl.addView(empty, new FrameLayout.LayoutParams(-1, -2, Gravity.CENTER));
        addView(fl, new LayoutParams(-1, 0, 1f));
        refreshEmpty();
    }

    void setState(String st) { if (st != null && !st.equals(state)) { state = st; refreshEmpty(); } }

    void setError(String e) { error = e; refreshEmpty(); }

    void setPeers(JSONArray a) {
        error = null; loaded = true;
        peers.clear();
        for (int i = 0; i < a.length(); i++) { JSONObject o = a.optJSONObject(i); if (o != null) peers.add(o); }
        Collections.sort(peers, new Comparator<JSONObject>() {
            public int compare(JSONObject x, JSONObject y) {
                double sx = x.optDouble("dl", 0) + x.optDouble("ul", 0), sy = y.optDouble("dl", 0) + y.optDouble("ul", 0);
                if (sx != sy) return sx > sy ? -1 : 1;
                double px = x.optDouble("progress", 0), py = y.optDouble("progress", 0);
                if (px != py) return px > py ? -1 : 1;
                return x.optString("addr").compareTo(y.optString("addr"));
            }
        });
        int seeds = 0; double dl = 0, ul = 0;
        for (JSONObject o : peers) { if (o.optDouble("progress", 0) >= 0.999) seeds++; dl += o.optDouble("dl", 0); ul += o.optDouble("ul", 0); }
        head1.setText(peers.size() + (peers.size() == 1 ? " peer" : " peers") + " · " + seeds + (seeds == 1 ? " seed" : " seeds") + " · " + (peers.size() - seeds) + " leechers");
        head2.setText("↓ " + Fmt.speed(dl) + "   ↑ " + Fmt.speed(ul) + "   · refreshes every 2 s");
        adapter.notifyDataSetChanged();
        refreshEmpty();
    }

    private void refreshEmpty() {
        String m = null;
        if (error != null) m = "Peer details are not available right now.\n" + error;
        else if (peers.isEmpty()) {
            if (!loaded) m = "Loading peers…";
            else if ("paused".equals(state)) m = "No peers yet\nThis torrent is paused. Resume it and BITTI will connect to peers.";
            else if ("checking".equals(state)) m = "No peers yet\nBITTI is checking the files on disk first. Peers are contacted right after.";
            else if ("metadata".equals(state)) m = "No peers yet\nBITTI is still looking for people who have this torrent's details. This can take a minute.";
            else m = "No peers yet\nBITTI is searching through trackers, DHT and peer exchange. This can take a minute.\nIf it stays empty: check your internet connection, tap Re-announce on the Trackers tab, and make sure Wi-Fi only is not holding the torrent back.";
        }
        if (peers.isEmpty() && loaded) { head1.setText("No peers connected"); head2.setText("↓ 0 B/s   ↑ 0 B/s"); }
        empty.setText(m == null ? "" : m); empty.setVisibility(m == null ? GONE : VISIBLE);
    }

    private final class Adapter extends BaseAdapter {
        public int getCount() { return peers.size(); }
        public Object getItem(int i) { return peers.get(i); }
        public long getItemId(int i) { return i; }
        public View getView(int i, View v, ViewGroup p) { PeerRow r = v instanceof PeerRow ? (PeerRow) v : new PeerRow(getContext()); r.bind(peers.get(i)); return r; }
    }

    private static final class PeerRow extends LinearLayout {
        private final DetGlyph lock; private final TextView addr, inc, info, down, up, pct; private final DetBar bar;
        PeerRow(Context c) {
            super(c);
            setOrientation(HORIZONTAL); setGravity(Gravity.CENTER_VERTICAL);
            setPadding(DetUi.dp(c, 10), DetUi.dp(c, 8), DetUi.dp(c, 10), DetUi.dp(c, 8)); setMinimumHeight(DetUi.dp(c, 64));
            setBackground(DetUi.rounded(c, MainActivity.SURF, 12));
            LinearLayout left = DetUi.vbox(c);
            LinearLayout l1 = DetUi.hbox(c);
            lock = new DetGlyph(c, DetGlyph.LOCK, MainActivity.GRN);
            l1.addView(lock, new LayoutParams(DetUi.dp(c, 14), DetUi.dp(c, 14)));
            addr = DetUi.line(c, "", 14, MainActivity.TXT, true); addr.setEllipsize(TextUtils.TruncateAt.MIDDLE);
            l1.addView(addr, DetUi.lp(c, 0, -2, 1, 6, 0, 4, 0));
            inc = DetUi.line(c, "IN", 10, MainActivity.ACC, true); inc.setPadding(DetUi.dp(c, 5), DetUi.dp(c, 1), DetUi.dp(c, 5), DetUi.dp(c, 1));
            inc.setBackground(DetUi.rounded(c, DetUi.alpha(MainActivity.ACC, 0x33), 6)); inc.setContentDescription("Incoming connection");
            l1.addView(inc);
            left.addView(l1);
            info = DetUi.line(c, "", 12, MainActivity.MUT, false); left.addView(info, DetUi.lp(c, -1, -2, 0, 0, 3, 0, 5));
            bar = new DetBar(c); left.addView(bar, new LayoutParams(-1, DetUi.dp(c, 3)));
            addView(left, DetUi.lp(c, 0, -2, 1, 0, 0, 10, 0));
            LinearLayout right = DetUi.vbox(c); right.setGravity(Gravity.END);
            down = DetUi.line(c, "", 12, MainActivity.GRN, true); up = DetUi.line(c, "", 12, MainActivity.ACC, true); pct = DetUi.line(c, "", 11, MainActivity.MUT, false);
            down.setGravity(Gravity.END); up.setGravity(Gravity.END); pct.setGravity(Gravity.END);
            right.addView(down); right.addView(up, DetUi.lp(c, -2, -2, 0, 0, 2, 0, 0)); right.addView(pct, DetUi.lp(c, -2, -2, 0, 0, 2, 0, 0));
            addView(right, new LayoutParams(-2, -2));
            setLayoutParams(new android.widget.AbsListView.LayoutParams(-1, -2));
            DetUi.quiet(lock, addr, inc, info, bar, down, up, pct, left, right);
        }
        void bind(JSONObject o) {
            boolean enc = o.optBoolean("encrypted", false);
            lock.set(DetGlyph.LOCK, enc ? MainActivity.GRN : MainActivity.MUT, 0);
            lock.setContentDescription(enc ? "Encrypted connection" : "Unencrypted connection");
            addr.setText(o.optString("addr", "?"));
            inc.setVisibility(o.optBoolean("incoming", false) ? VISIBLE : GONE);
            String client = o.optString("client", ""); if (client.length() == 0) client = "Unknown client";
            String tr = o.optString("transport", ""), fl = o.optString("flags", "");
            info.setText(client + (tr.length() > 0 ? " · " + tr : "") + (fl.length() > 0 ? " · " + fl : ""));
            double p = o.optDouble("progress", 0);
            bar.set((float) p, p >= 0.999 ? MainActivity.GRN : MainActivity.ACC, p < 0.999);
            double d = o.optDouble("dl", 0), u = o.optDouble("ul", 0);
            down.setText("↓ " + Fmt.speed(d)); up.setText("↑ " + Fmt.speed(u)); pct.setText(DetUi.pct(p));
            down.setAlpha(d > 0 ? 1f : 0.55f); up.setAlpha(u > 0 ? 1f : 0.55f);
            setContentDescription(o.optString("addr", "Peer") + ", " + client + (tr.length() > 0 ? ", " + tr : "") + ", " + Fmt.sayPct(p) + " complete, downloading from them " + Fmt.saySpeed(d)
                + ", uploading to them " + Fmt.saySpeed(u) + (enc ? ", encrypted" : ", not encrypted") + (o.optBoolean("incoming", false) ? ", incoming connection" : "") + ". Long press to copy the address.");
        }
    }
}
