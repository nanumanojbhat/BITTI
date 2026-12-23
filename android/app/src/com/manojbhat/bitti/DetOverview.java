// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.app.AlertDialog;
import android.content.Context;
import android.content.DialogInterface;
import android.text.InputType;
import android.util.TypedValue;
import android.view.View;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import org.json.JSONObject;
import java.util.Locale;

/** Overview tab: live graph, stat cards, magnet and folder buttons. */
final class DetOverview extends ScrollView {
    private final DetHost host;
    private final DetGraph graph;
    private final DetWhy why;
    private final DetFinish finish; private final android.view.View make;
    private final DetStat size, down, up, ratio, seeds, leechers, avail, pieces, active, added, done, conn, trk, queue, limits, path, hash, comment, priv;
    private JSONObject last;

    DetOverview(Context c, DetHost h) {
        super(c);
        host = h;
        setOverScrollMode(OVER_SCROLL_NEVER); setClipToPadding(false);
        LinearLayout col = DetUi.vbox(c);
        col.setPadding(DetUi.dp(c, 12), DetUi.dp(c, 12), DetUi.dp(c, 12), DetUi.dp(c, 110));
        addView(col, new LayoutParams(-1, -2));

        finish = new DetFinish(c, h);
        col.addView(finish, DetUi.lp(c, -1, -2, 0, 0, 0, 0, 8));
        why = new DetWhy(c, h);
        col.addView(why, DetUi.lp(c, -1, -2, 0, 0, 0, 0, 8));

        LinearLayout gcard = DetUi.vbox(c);
        gcard.setBackground(DetUi.rounded(c, MainActivity.SURF, 14)); gcard.setPadding(DetUi.dp(c, 12), DetUi.dp(c, 10), DetUi.dp(c, 12), DetUi.dp(c, 8));
        TextView gt = DetUi.line(c, "Speed, last 2 minutes", 11, MainActivity.MUT, false);
        gcard.addView(gt, DetUi.lp(c, -1, -2, 0, 0, 0, 0, 6));
        graph = new DetGraph(c); gcard.addView(graph, new LinearLayout.LayoutParams(-1, DetUi.dp(c, 150)));
        col.addView(gcard, DetUi.lp(c, -1, -2, 0, 0, 0, 0, 8));

        DetGrid grid = new DetGrid(c);
        size = add(grid, "Size"); down = add(grid, "Downloaded"); up = add(grid, "Uploaded"); ratio = add(grid, "Share ratio");
        seeds = add(grid, "Seeds"); leechers = add(grid, "Leechers"); avail = add(grid, "Availability"); pieces = add(grid, "Pieces");
        active = add(grid, "Time active"); added = add(grid, "Added"); done = add(grid, "Completed"); conn = add(grid, "Connectable");
        trk = add(grid, "Trackers working"); queue = add(grid, "Queue position"); priv = add(grid, "Private torrent"); limits = add(grid, "Speed limits");
        limits.tappable(new View.OnClickListener() { public void onClick(View v) { editLimits(); } });
        limits.setContentDescription("Speed limits, tap to edit");
        path = add(grid, "Save path"); path.setTag("wide"); path.small();
        path.tappable(new View.OnClickListener() { public void onClick(View v) { if (last != null) host.copy("Save path", last.optString("savePath"), "Save path copied"); } });
        hash = add(grid, "Info hash"); hash.setTag("wide"); hash.small();
        hash.tappable(new View.OnClickListener() { public void onClick(View v) { if (last != null) host.copy("Info hash", last.optString("hash"), "Info hash copied"); } });
        comment = add(grid, "Comment"); comment.setTag("wide"); comment.small(); comment.setVisibility(View.GONE);
        col.addView(grid, DetUi.lp(c, -1, -2, 0, 0, 0, 0, 10));

        LinearLayout row = DetUi.hbox(c);
        row.addView(DetUi.pill(c, DetGlyph.COPY, "Copy magnet", MainActivity.SURF2, new View.OnClickListener() { public void onClick(View v) { host.copyMagnet(); } }), DetUi.lp(c, 0, -2, 1, 0, 0, 6, 0));
        row.addView(DetUi.pill(c, DetGlyph.SHARE, "Share", MainActivity.SURF2, new View.OnClickListener() { public void onClick(View v) { host.shareMagnet(); } }), DetUi.lp(c, 0, -2, 1, 0, 0, 6, 0));
        row.addView(DetUi.pill(c, DetGlyph.FOLDER, "Open folder", MainActivity.SURF2, new View.OnClickListener() { public void onClick(View v) { host.openFolder(); } }), DetUi.lp(c, 0, -2, 1, 0, 0, 0, 0));
        col.addView(row);
        make = DetFinish.btn(c, "Make a parcel for someone with missing pieces", new View.OnClickListener() { public void onClick(View v) { host.parcelMake(); } });
        col.addView(make, DetUi.lp(c, -1, -2, 0, 0, 8, 0, 0));
    }

    private DetStat add(DetGrid g, String label) { DetStat s = new DetStat(getContext(), label); g.addView(s); return s; }

    void setGraph(float[] dl, float[] ul) { graph.setData(dl, ul); }

    /** True while this tab is the visible one on a resumed screen (the "why is it slow" card only talks to the engine then). */
    void setActive(boolean a) { why.setActive(a); finish.setActive(a); }

    private static String num(double v) { return String.format(Locale.US, "%.2f", v); }

    void update(JSONObject t) {
        last = t;
        why.onSnapshot(t); finish.update(t); make.setVisibility(t.optInt("havePieces", 0) > 0 && !t.optBoolean("isPrivate") ? View.VISIBLE : View.GONE);
        double sz = t.optDouble("size", 0), dn = Math.max(t.optDouble("downloaded", 0), t.optDouble("completedBytes", 0)), wanted = t.optDouble("wantedSize", 0), wdone = t.optDouble("wantedDone", 0);
        size.set(Fmt.size(sz), t.has("wantedSize") && wanted > 0 && wanted < sz - 1 ? "Selected " + Fmt.size(wanted) : "", MainActivity.TXT);
        down.set(Fmt.size(dn), t.has("wantedSize") && wanted > 0 ? DetUi.pct(wdone / wanted) + " of selected" : DetUi.pct(t.optDouble("progress", 0)) + " done", MainActivity.TXT);
        up.set(Fmt.size(t.optDouble("uploaded", 0)), "", MainActivity.TXT);
        double ra = t.optDouble("ratio", 0);
        ratio.set(num(ra), "", ra >= 1 ? MainActivity.GRN : MainActivity.TXT);
        int peers = t.optInt("peers", 0), sd = t.optInt("seeds", 0), ss = t.optInt("swarmSeeds", -1), sp = t.optInt("swarmPeers", -1);
        seeds.set(sd + " / " + (ss >= 0 ? String.valueOf(ss) : "—"), "connected / swarm", sd > 0 ? MainActivity.GRN : MainActivity.TXT);
        int lc = Math.max(0, peers - sd), ls = (sp >= 0 && ss >= 0) ? Math.max(0, sp - ss) : -1;
        leechers.set(lc + " / " + (ls >= 0 ? String.valueOf(ls) : "—"), "connected / swarm", MainActivity.TXT);
        if (t.has("availability")) { double av = t.optDouble("availability", 0); avail.set(num(av), av >= 1 ? "complete copy in the swarm" : av > 0 ? "not every piece is available" : "", av >= 1 ? MainActivity.GRN : av > 0 ? MainActivity.AMB : MainActivity.TXT); }
        else avail.set("—", "", MainActivity.MUT);
        int np = t.optInt("numPieces", 0);
        if (np > 0) pieces.set(t.optInt("havePieces", 0) + " / " + np, "piece size " + Fmt.size(t.optDouble("pieceLen", 0)), MainActivity.TXT);
        else pieces.set("—", t.optBoolean("hasMeta", true) ? "" : "waiting for metadata", MainActivity.MUT);
        active.set(t.has("activeSecs") ? DetUi.dur(t.optLong("activeSecs", 0)) : "—", "", MainActivity.TXT);
        added.set(DetUi.date(t.optLong("addedTime", 0)), "", MainActivity.TXT); added.val.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        long ct = t.optLong("completedTime", 0);
        done.set(ct > 0 ? DetUi.date(ct) : "Not yet", "", ct > 0 ? MainActivity.TXT : MainActivity.MUT); done.val.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        if (t.has("connectable")) { boolean cn = t.optBoolean("connectable"); conn.set(cn ? "Yes" : "Not yet", cn ? "incoming connections work" : "no incoming connection seen", cn ? MainActivity.GRN : MainActivity.AMB); }
        else conn.set("—", "", MainActivity.MUT);
        if (t.has("trackersTotal")) { int w = t.optInt("trackersWorking", 0), tt = t.optInt("trackersTotal", 0); trk.set(w + " / " + tt, tt == 0 ? "DHT and PEX only" : "", tt > 0 && w == 0 ? MainActivity.AMB : MainActivity.TXT); }
        else trk.set("—", "", MainActivity.MUT);
        queue.set(t.has("queuePos") && t.optInt("queuePos", -1) >= 0 ? "#" + (t.optInt("queuePos") + 1) : "—", "", MainActivity.TXT);
        priv.set(t.has("isPrivate") ? (t.optBoolean("isPrivate") ? "Yes" : "No") : "—", t.optBoolean("isPrivate") ? "DHT and PEX are off" : "", t.optBoolean("isPrivate") ? MainActivity.AMB : MainActivity.TXT);
        int dl = t.optInt("dlLimit", 0), ul = t.optInt("ulLimit", 0);
        limits.set("↓ " + (dl > 0 ? dl + " KiB/s" : "no limit"), "↑ " + (ul > 0 ? ul + " KiB/s" : "no limit") + " · tap to edit", (dl > 0 || ul > 0) ? MainActivity.AMB : MainActivity.TXT);
        path.set(t.optString("savePath", "—"), "tap to copy", MainActivity.TXT);
        hash.set(t.optString("hash", "—"), "tap to copy", MainActivity.TXT);
        String cm = t.optString("comment", "");
        if (cm.length() == 0) comment.setVisibility(View.GONE); else { comment.set(cm, "", MainActivity.TXT); comment.setVisibility(View.VISIBLE); }
    }

    private void editLimits() {
        if (last == null) return;
        final Context c = getContext();
        LinearLayout box = DetUi.vbox(c); box.setPadding(DetUi.dp(c, 20), DetUi.dp(c, 8), DetUi.dp(c, 20), 0);
        box.addView(DetUi.tv(c, "Download limit (KiB/s, 0 = unlimited)", 13, MainActivity.MUT, false));
        final EditText ed = field(c, String.valueOf(last.optInt("dlLimit", 0)));
        box.addView(ed, DetUi.lp(c, -1, -2, 0, 0, 4, 0, 12));
        box.addView(DetUi.tv(c, "Upload limit (KiB/s, 0 = unlimited)", 13, MainActivity.MUT, false));
        final EditText eu = field(c, String.valueOf(last.optInt("ulLimit", 0)));
        box.addView(eu, DetUi.lp(c, -1, -2, 0, 0, 4, 0, 0));
        new AlertDialog.Builder(c, Theme.dialogTheme()).setTitle("Speed limits for this torrent").setView(box)
            .setNegativeButton("Cancel", null)
            .setPositiveButton("Save", new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) {
                host.rpc("torrents.setLimits", DetUi.json("id", host.torrentId(), "dlKiB", parse(ed), "ulKiB", parse(eu)), "Speed limits saved");
            } }).show();
    }
    private static int parse(EditText e) { try { return Math.max(0, Integer.parseInt(e.getText().toString().trim())); } catch (Exception x) { return 0; } }
    private EditText field(Context c, String text) {
        EditText e = DetUi.edit(c, text, null, InputType.TYPE_CLASS_NUMBER, false);
        e.setContentDescription("Limit in KiB per second");
        return e;
    }
}
