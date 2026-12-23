// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.app.AlertDialog;
import android.content.Context;
import android.content.DialogInterface;
import android.text.InputType;
import android.view.View;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;
import org.json.JSONObject;
import java.util.ArrayList;
import java.util.List;

/** The two manual "add" dialogs of the details screen: tracker URLs (Trackers tab) and a peer address (Peers tab). */
final class DetAdd {
    private DetAdd() { }

    private interface Validator { boolean ok(String s); }
    private interface Sender { String send(int id, List<String> items); }

    static void tracker(final DetHost h) {
        JSONObject t = h.snapshot();
        String note = "One URL per line. udp://, http:// or https://.";
        if (t != null && t.optBoolean("isPrivate", false)) note += "\nThis torrent is private: the engine may ignore extra trackers.";
        ask(h, "Add tracker", note, "udp://tracker.example.org:6969/announce", true, "Add",
            new Validator() { public boolean ok(String s) { return Rpc.isTrackerUrl(s); } },
            new Sender() { public String send(int id, List<String> items) { return Rpc.addTrackers(id, items); } },
            "Tracker added.", "Trackers added.", "Not a tracker URL: ");
    }

    static void peer(final DetHost h) {
        ask(h, "Add peer", "ip:port, [ipv6]:port or host:port. One per line.", "203.0.113.5:6881", true, "Add",
            new Validator() { public boolean ok(String s) { return Rpc.isPeerAddr(s); } },
            new Sender() { public String send(int id, List<String> items) { return Rpc.addPeers(id, items); } },
            "Peer added. BITTI will try to connect.", "Peers added. BITTI will try to connect.", "Not an address: ");
    }

    private static void ask(final DetHost h, String title, String note, String hint, boolean multi, String okLabel,
                            final Validator v, final Sender sender, final String okOne, final String okMany, final String badPrefix) {
        final Context c = h.ctx();
        LinearLayout box = DetUi.vbox(c); box.setPadding(DetUi.dp(c, 20), DetUi.dp(c, 8), DetUi.dp(c, 20), 0);
        TextView nt = DetUi.tv(c, note, 13, MainActivity.MUT, false); nt.setLineSpacing(0, 1.1f);
        box.addView(nt, DetUi.lp(c, -1, -2, 0, 0, 0, 0, 10));
        final EditText ed = DetUi.edit(c, "", hint, InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_MULTI_LINE | InputType.TYPE_TEXT_VARIATION_URI | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS, multi);
        ed.setContentDescription(title);
        box.addView(ed, new LinearLayout.LayoutParams(-1, -2));
        final TextView err = DetUi.tv(c, "", 12, MainActivity.RED, false); err.setVisibility(View.GONE);
        box.addView(err, DetUi.lp(c, -1, -2, 0, 0, 6, 0, 0));
        final AlertDialog d = new AlertDialog.Builder(c, Theme.dialogTheme()).setTitle(title).setView(box)
            .setNegativeButton("Cancel", null).setPositiveButton(okLabel, null).create();
        d.setOnShowListener(new DialogInterface.OnShowListener() {
            public void onShow(DialogInterface di) {
                ed.requestFocus();
                d.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(new View.OnClickListener() { public void onClick(View b) {
                    final List<String> items = Rpc.splitList(ed.getText().toString());
                    if (items.isEmpty()) { err.setText("Nothing entered."); err.setVisibility(View.VISIBLE); h.haptic(b, false); return; }
                    List<String> good = new ArrayList<String>();
                    for (String s : items) {
                        if (!v.ok(s)) { err.setText(badPrefix + (s.length() > 60 ? s.substring(0, 59) + "…" : s)); err.setVisibility(View.VISIBLE); h.haptic(b, false); return; }
                        good.add(s);
                    }
                    d.dismiss(); h.haptic(b, true);
                    final List<String> send = good; final int id = h.torrentId();
                    h.bg(new Runnable() { public void run() {
                        final String e = sender.send(id, send);
                        h.ui(new Runnable() { public void run() {
                            if (e != null) h.snack(e, true);
                            else h.snack(send.size() == 1 ? okOne : okMany, false);
                        } });
                    } });
                } });
            }
        });
        d.show();
        if (d.getWindow() != null) d.getWindow().setSoftInputMode(android.view.WindowManager.LayoutParams.SOFT_INPUT_STATE_VISIBLE | android.view.WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
    }
}
