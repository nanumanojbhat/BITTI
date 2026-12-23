// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.os.SystemClock;
import android.view.Gravity;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;
import org.json.JSONArray;
import org.json.JSONObject;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.Iterator;
import java.util.List;

/**
 * "Why is it slow / no peers" card at the top of the Overview tab. Appears while a torrent is downloading with few
 * peers, asks the engine why (torrents.diagnose hints, plus session.stats counters), and falls back to plain checks
 * on the torrent snapshot when the engine does not know those methods. Every field is optional on purpose: the engine
 * may add or lack counters, and nothing here may throw on a missing one.
 */
final class DetWhy extends LinearLayout {
    private static final long DIAG_EVERY = 7000, STATS_EVERY = 15000, DISMISS_MS = 10L * 60L * 1000L;
    private static final JSONObject NONE = new JSONObject();

    private final DetHost host;
    private final TextView title, sub, hints, facts;
    private boolean shown, active, inflight;
    private long lastDiag, lastStats, dismissedUntil;
    private JSONObject diag, stats, snap;

    DetWhy(Context c, DetHost h) {
        super(c);
        host = h;
        setOrientation(VERTICAL);
        setBackground(DetUi.rounded(c, MainActivity.SURF, 14));
        setPadding(DetUi.dp(c, 14), DetUi.dp(c, 8), DetUi.dp(c, 6), DetUi.dp(c, 10));
        setVisibility(GONE);

        LinearLayout head = DetUi.hbox(c);
        DetGlyph g = new DetGlyph(c, DetGlyph.ALERT, MainActivity.AMB);
        head.addView(g, new LayoutParams(DetUi.dp(c, 20), DetUi.dp(c, 20)));
        LinearLayout tx = DetUi.vbox(c);
        title = DetUi.line(c, "", 15, MainActivity.TXT, true);
        sub = DetUi.line(c, "", 12, MainActivity.MUT, false);
        tx.addView(title); tx.addView(sub, DetUi.lp(c, -1, -2, 0, 0, 2, 0, 0));
        head.addView(tx, DetUi.lp(c, 0, -2, 1, 10, 0, 4, 0));
        FrameLayout x = new FrameLayout(c);
        x.addView(new DetGlyph(c, DetGlyph.CLOSE, MainActivity.MUT), new FrameLayout.LayoutParams(DetUi.dp(c, 16), DetUi.dp(c, 16), Gravity.CENTER));
        x.setBackground(DetUi.ripple(c, DetUi.rounded(c, 0x00000000, 24), 24)); x.setClickable(true); x.setFocusable(true);
        x.setContentDescription("Hide this tip for ten minutes"); DetUi.asButton(x);
        x.setOnClickListener(new OnClickListener() { public void onClick(View v) { dismissedUntil = SystemClock.uptimeMillis() + DISMISS_MS; setShown(false); } });
        head.addView(x, new LayoutParams(DetUi.dp(c, 48), DetUi.dp(c, 48)));
        addView(head);
        DetUi.quiet(g);

        hints = DetUi.tv(c, "", 13, MainActivity.TXT, false); hints.setLineSpacing(0, 1.12f);
        addView(hints, DetUi.lp(c, -1, -2, 0, 0, 2, 8, 0));
        facts = DetUi.tv(c, "", 12, MainActivity.MUT, false); facts.setLineSpacing(0, 1.12f);
        addView(facts, DetUi.lp(c, -1, -2, 0, 0, 8, 8, 0));

        LinearLayout btns = DetUi.hbox(c);
        btns.addView(btn(c, "Re-announce", "Ask the trackers and the DHT for peers now", new OnClickListener() { public void onClick(View v) {
            host.haptic(v, true); host.reannounce(); lastDiag = 0; } }), DetUi.lp(c, 0, -2, 1, 0, 0, 6, 0));
        btns.addView(btn(c, "Add tracker", "Add a tracker by hand", new OnClickListener() { public void onClick(View v) { host.haptic(v, true); host.promptAddTracker(); } }), DetUi.lp(c, 0, -2, 1, 0, 0, 6, 0));
        btns.addView(btn(c, "Add peer", "Add a peer by ip and port", new OnClickListener() { public void onClick(View v) { host.haptic(v, true); host.promptAddPeer(); } }), DetUi.lp(c, 0, -2, 1, 0, 0, 8, 0));
        addView(btns, DetUi.lp(c, -1, -2, 0, 0, 10, 0, 0));
    }

    private static TextView btn(Context c, String label, String desc, OnClickListener l) {
        TextView t = DetUi.line(c, label, 12, MainActivity.TXT, true); t.setGravity(Gravity.CENTER); t.setMinHeight(DetUi.dp(c, 48));
        t.setPadding(DetUi.dp(c, 8), 0, DetUi.dp(c, 8), 0);
        t.setBackground(DetUi.ripple(c, DetUi.rounded(c, MainActivity.SURF2, 12), 12)); t.setClickable(true); t.setFocusable(true);
        t.setContentDescription(desc); t.setOnClickListener(l); DetUi.asButton(t);
        return t;
    }

    /** True while the Overview tab is the visible page of a resumed screen. Diagnostics are only fetched then. */
    void setActive(boolean a) { active = a; if (a && shown) lastDiag = Math.min(lastDiag, SystemClock.uptimeMillis() - DIAG_EVERY + 800); }

    private void setShown(boolean s) {
        if (s == shown) return;
        shown = s; setVisibility(s ? VISIBLE : GONE);
        if (s) { diag = null; lastDiag = 0; }
    }

    /** Called with every snapshot (about once a second). */
    void onSnapshot(JSONObject t) {
        snap = t;
        long now = SystemClock.uptimeMillis();
        String st = t.optString("state", "");
        int peers = t.optInt("peers", 0);
        double rate = t.optDouble("dlRate", 0);
        boolean working = "downloading".equals(st) || "metadata".equals(st);
        boolean old = !t.has("activeSecs") || t.optLong("activeSecs", 0) >= 6;
        boolean low = peers == 0 || (peers < 4 && rate < 64 * 1024);
        boolean healthy = peers >= 6 || rate >= 256 * 1024;
        boolean want;
        if (!working || now < dismissedUntil) want = false;
        else if (shown) want = !healthy;
        else want = low && old;
        setShown(want);
        if (!shown) return;
        paintHeader(t);
        if (active && !inflight && now - lastDiag >= DIAG_EVERY && Rpc.ready()) fetch(now);
        else if (diag == null && stats == null) render();
    }

    private void paintHeader(JSONObject t) {
        int peers = t.optInt("peers", 0), ss = t.optInt("swarmSeeds", -1), sp = t.optInt("swarmPeers", -1);
        String ttl = peers == 0 ? "No peers connected" : "Only " + peers + (peers == 1 ? " peer" : " peers") + " connected";
        title.setText(ttl);
        String s = "Why it is slow, and what you can try";
        if (ss >= 0) s = "Swarm: " + ss + (ss == 1 ? " seed" : " seeds") + (sp >= 0 ? ", " + Math.max(0, sp - ss) + " leechers" : "") + " (tracker count)";
        sub.setText(s);
    }

    private void fetch(long now) {
        inflight = true; lastDiag = now;
        final boolean withStats = now - lastStats >= STATS_EVERY;
        final int id = host.torrentId();
        host.bg(new Runnable() { public void run() {
            final JSONObject d = Rpc.diagnose(id);
            final JSONObject s = withStats ? Rpc.sessionStats() : null;
            host.ui(new Runnable() { public void run() {
                inflight = false;
                long n = SystemClock.uptimeMillis();
                if (d != null) diag = d; else lastDiag = n + 20000; // engine without diagnose: ask again much later, show local checks
                if (withStats) { lastStats = n; if (s != null) stats = s; }
                if (shown) render();
            } });
        } });
    }

    // ---------------------------------------------------------------- rendering
    private static JSONObject obj(JSONObject o, String k) { JSONObject r = o == null ? null : o.optJSONObject(k); return r == null ? NONE : r; }

    private void render() {
        JSONObject t = snap == null ? NONE : snap;
        List<String> hs = new ArrayList<String>();
        JSONArray ha = diag == null ? null : diag.optJSONArray("hints");
        if (ha != null) for (int i = 0; i < ha.length() && hs.size() < 4; i++) { String s = ha.optString(i, ""); if (s.length() > 0) hs.add(s); }
        if (hs.isEmpty()) hs.addAll(localHints(t, diag != null));
        StringBuilder hb = new StringBuilder();
        for (int i = 0; i < hs.size(); i++) { if (i > 0) hb.append('\n'); hb.append("• ").append(hs.get(i)); }
        hints.setText(hb.toString());

        List<String> f = new ArrayList<String>();
        JSONObject cand = obj(diag, "candidates");
        if (cand.has("known")) f.add("Peer addresses: " + cand.optInt("known") + " known, " + cand.optInt("tried") + " tried, " + cand.optInt("untried") + " not tried yet");
        JSONObject conn = obj(diag, "connections");
        if (conn.has("attempts")) {
            String fl = failures(obj(conn, "failures"));
            f.add("Connections: " + conn.optInt("attempts") + " tried, " + conn.optInt("succeeded") + " worked" + (fl.length() > 0 ? " (failed: " + fl + ")" : ""));
        }
        JSONObject trk = obj(diag, "trackers");
        if (trk.has("total")) {
            String e = "";
            JSONArray errs = trk.optJSONArray("errors");
            if (errs != null && errs.length() > 0) { JSONObject e0 = errs.optJSONObject(0); if (e0 != null && e0.optString("error").length() > 0) e = ". Most common error: " + e0.optString("error") + (e0.optInt("count", 0) > 1 ? " (" + e0.optInt("count") + ")" : ""); }
            f.add("Trackers: " + trk.optInt("working") + " of " + trk.optInt("total") + " working" + e);
        }
        JSONObject net = obj(diag, "network"), dht = obj(diag, "dht");
        StringBuilder nb = new StringBuilder();
        if (dht.has("nodes")) nb.append("DHT ").append(dht.optBoolean("enabled", true) ? dht.optInt("nodes") + " nodes" : "off");
        if (net.has("incomingSeen")) { if (nb.length() > 0) nb.append(" · "); nb.append(net.optBoolean("incomingSeen") ? "incoming seen" : "no incoming seen"); }
        String up = net.optString("upnp", ""), pm = net.optString("natpmp", "");
        if (up.length() > 0) { if (nb.length() > 0) nb.append(" · "); nb.append(up); }
        if (pm.length() > 0) { if (nb.length() > 0) nb.append(" · "); nb.append(pm); }
        if (nb.length() > 0) f.add(nb.toString());
        if (stats != null) {
            StringBuilder sb = new StringBuilder("Engine: ");
            JSONObject sd = obj(stats, "dht"), st = obj(stats, "trackers"), dn = obj(stats, "dns");
            boolean any = false;
            if (sd.has("nodes")) { sb.append("DHT ").append(sd.optInt("nodes")).append(" nodes"); any = true; }
            if (st.has("ok") || st.has("failed")) { sb.append(any ? " · " : "").append("trackers ").append(st.optInt("ok")).append(" ok, ").append(st.optInt("failed")).append(" failed"); any = true; }
            if (dn.has("failures")) { sb.append(any ? " · " : "").append("DNS failures ").append(dn.optInt("failures")); any = true; }
            if (stats.has("halfOpen")) { sb.append(any ? " · " : "").append(stats.optInt("halfOpen")).append(" connecting"); any = true; }
            if (any) f.add(sb.toString());
        }
        StringBuilder fb = new StringBuilder();
        for (int i = 0; i < f.size(); i++) { if (i > 0) fb.append('\n'); fb.append(f.get(i)); }
        facts.setText(fb.toString());
        facts.setVisibility(f.isEmpty() ? GONE : VISIBLE);
    }

    /** "timeout 14, refused 2": the three most frequent connection failure reasons. */
    private static String failures(JSONObject fl) {
        final List<String[]> items = new ArrayList<String[]>();
        Iterator<String> it = fl.keys();
        while (it.hasNext()) {
            String k = it.next(); int n = fl.optInt(k, 0);
            if (n > 0) items.add(new String[]{pretty(k), String.valueOf(n)});
        }
        Collections.sort(items, new Comparator<String[]>() { public int compare(String[] a, String[] b) { return Integer.parseInt(b[1]) - Integer.parseInt(a[1]); } });
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < items.size() && i < 3; i++) { if (i > 0) sb.append(", "); sb.append(items.get(i)[0]).append(' ').append(items.get(i)[1]); }
        return sb.toString();
    }
    private static String pretty(String k) {
        if ("badHandshake".equals(k)) return "bad handshake";
        if ("utp".equals(k)) return "uTP";
        return k;
    }

    /** Plain checks on the torrents.list item, used when the engine gave no hints. */
    private static List<String> localHints(JSONObject t, boolean engineAnswered) {
        List<String> h = new ArrayList<String>();
        int peers = t.optInt("peers", 0), seeds = t.optInt("seeds", 0), ss = t.optInt("swarmSeeds", -1);
        if (t.has("hasMeta") && !t.optBoolean("hasMeta", true)) h.add("Waiting for peers that can send the torrent's file list (metadata).");
        if (t.optInt("trackersTotal", 0) > 0 && t.optInt("trackersWorking", 0) == 0) h.add("No tracker has answered yet. Check that the phone is online, then tap Re-announce.");
        if (ss > 0 && seeds == 0) h.add("The trackers list " + ss + " seeds but none are connected. Mobile networks often block incoming connections; many peers cannot be reached.");
        if (t.has("knownPeers") && t.optInt("knownPeers", 0) == 0 && peers == 0) h.add("No peer addresses are known yet. Trackers and the DHT have not returned any.");
        else if (t.has("knownPeers") && t.optInt("triedPeers", 0) > 0 && peers == 0) h.add("BITTI tried " + t.optInt("triedPeers") + " addresses and none accepted. The swarm may be dead, or unreachable from this network.");
        if (t.optBoolean("isPrivate", false)) h.add("Private torrent: only its own tracker can supply peers.");
        if (t.has("connectable") && !t.optBoolean("connectable", true)) h.add("Incoming connections have not been seen. This is normal on mobile data; try Wi-Fi if the speed stays low.");
        if (h.isEmpty()) h.add(peers == 0 ? "Peers are still being found. Give it a minute, then tap Re-announce." : "Few peers so far. More usually arrive within a minute.");
        if (!engineAnswered) h.add("Detailed engine diagnostics are not available right now.");
        return h;
    }
}
