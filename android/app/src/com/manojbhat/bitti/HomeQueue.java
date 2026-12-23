// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.AbsListView;
import android.widget.BaseAdapter;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.TextView;
import org.json.JSONArray;
import org.json.JSONObject;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.List;

/** "Modify queue": incomplete torrents in queue order, each with move to top / up / down / bottom (torrents.queueMove). */
final class HomeQueue {
    private final MainActivity a;
    private final Context c;
    private final List<JSONObject> items = new ArrayList<JSONObject>();
    private final ListView lv;
    private final TextView empty;
    private final BaseAdapter adapter;
    private static final String[] WHERE = {"top", "up", "down", "bottom"};
    private static final int[] ICON = {Ui.CHEV_UP_BAR, Ui.CHEV_UP, Ui.CHEV_DOWN, Ui.CHEV_DOWN_BAR};
    private static final String[] DESC = {"Move to top", "Move up", "Move down", "Move to bottom"};
    private long frozenUntil;

    HomeQueue(MainActivity host, ListView lv, TextView empty) {
        a = host; c = host; this.lv = lv; this.empty = empty;
        adapter = new BaseAdapter() {
            public int getCount() { return items.size(); }
            public Object getItem(int i) { return items.get(i); }
            public long getItemId(int i) { return items.get(i).optInt("id"); }
            public boolean hasStableIds() { return true; }
            public View getView(int i, View v, ViewGroup p) { QRow r = v instanceof QRow ? (QRow) v : new QRow(c); r.bind(items.get(i), i + 1); return r; }
        };
        lv.setAdapter(adapter);
    }

    void refresh() {
        if (System.currentTimeMillis() < frozenUntil) return;
        JSONArray ls = BittiService.list; items.clear();
        if (ls != null) for (int i = 0; i < ls.length(); i++) {
            JSONObject t = ls.optJSONObject(i); if (t == null) continue;
            String s = t.optString("state");
            if (s.equals("seeding") || s.equals("finished")) continue;
            items.add(t);
        }
        Collections.sort(items, new Comparator<JSONObject>() {
            public int compare(JSONObject x, JSONObject y) { int a1 = x.optInt("queuePos", 1 << 20), b1 = y.optInt("queuePos", 1 << 20); return a1 != b1 ? (a1 < b1 ? -1 : 1) : (x.optInt("id") - y.optInt("id")); }
        });
        adapter.notifyDataSetChanged();
        empty.setVisibility(items.isEmpty() ? View.VISIBLE : View.GONE);
    }

    private void move(final JSONObject t, final int w) {
        final int id = t.optInt("id");
        a.view().performHapticFeedback(android.view.HapticFeedbackConstants.CLOCK_TICK);
        frozenUntil = System.currentTimeMillis() + 900;
        a.bg(new Runnable() { public void run() {
            try { Rpc.call("torrents.queueMove", Rpc.id(id).put("where", WHERE[w])); a.refreshNow(); a.post(new Runnable() { public void run() { frozenUntil = 0; refresh(); } }); }
            catch (Throwable e) { frozenUntil = 0; a.snackErr("Could not move: " + e.getMessage()); }
        } });
    }

    private final class Arrow extends View {
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG); private final int type;
        Arrow(Context cx, int type, String desc) { super(cx); this.type = type; setContentDescription(desc); setClickable(true); setBackground(Ui.ripple(null, Theme.RIPPLE)); }
        @Override public void onInitializeAccessibilityNodeInfo(android.view.accessibility.AccessibilityNodeInfo info) { super.onInitializeAccessibilityNodeInfo(info); info.setClassName(android.widget.Button.class.getName()); }
        @Override protected void onMeasure(int w, int h) { setMeasuredDimension(Ui.dp(getContext(), 48), Ui.dp(getContext(), 44)); }
        @Override protected void onDraw(Canvas cv) { Ui.icon(cv, type, getWidth() / 2f, getHeight() / 2f, Ui.dpf(getContext(), 22), MainActivity.TXT, p); }
    }

    private final class QRow extends LinearLayout {
        private final TextView pos, name, state; private JSONObject t;
        private final Arrow[] arrows = new Arrow[4];
        QRow(Context cx) {
            super(cx); setOrientation(VERTICAL); setLayoutParams(new AbsListView.LayoutParams(-1, -2));
            setPadding(Ui.dp(cx, 16), Ui.dp(cx, 10), Ui.dp(cx, 8), Ui.dp(cx, 6));
            LinearLayout top = Ui.hbox(cx);
            pos = Ui.tv(cx, "1", 13, MainActivity.ACC, true); pos.setGravity(Gravity.CENTER); pos.setBackground(Ui.oval(Ui.alpha(MainActivity.ACC, 0x26)));
            top.addView(pos, Ui.lp(cx, 30, 30, 0, 0, 0, 12, 0));
            name = Ui.tv(cx, "", 15, MainActivity.TXT, true); name.setMaxLines(2); name.setEllipsize(TextUtils.TruncateAt.END);
            top.addView(name, Ui.lp(cx, 0, -2, 1, 0, 0, 8, 0));
            addView(top);
            LinearLayout bot = Ui.hbox(cx);
            state = Ui.line(cx, "", 12.5f, MainActivity.MUT, false);
            bot.addView(state, Ui.lp(cx, 0, -2, 1, 42, 0, 4, 0));
            for (int i = 0; i < 4; i++) {
                final int w = i; Arrow ar = new Arrow(cx, ICON[i], DESC[i]); arrows[i] = ar;
                ar.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { if (t != null) move(t, w); } });
                bot.addView(ar);
            }
            addView(bot);
            addView(Ui.hair(cx, Theme.HAIR));
        }
        void bind(JSONObject o, int n) {
            t = o; pos.setText(String.valueOf(n)); name.setText(o.optString("name", o.optString("hash", "")));
            pos.setContentDescription("Queue position " + n);
            for (int i = 0; i < 4; i++) arrows[i].setContentDescription(DESC[i] + ", " + Fmt.shortName(name.getText().toString(), 40));
            String s = o.optString("state"); state.setText(Fmt.state(s) + "  ·  " + Fmt.pct(o.optDouble("progress", 0)) + (o.optBoolean("forceStart", false) ? "  ·  Force start" : ""));
            state.setTextColor(RowView.colorFor(s));
        }
    }
}
