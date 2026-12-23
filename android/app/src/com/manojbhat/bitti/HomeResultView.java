// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.widget.AbsListView;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;
import org.json.JSONObject;

/** One web-search result card: title (2 lines), provider chip, size, an Add button that becomes "Added". */
final class HomeResultView extends FrameLayout {
    interface OnAdd { void onAdd(JSONObject result); }
    private final TextView title, chip, meta, btn;
    private JSONObject r;
    /** Resolved at each use: a static array would capture the palette at class load and go stale after a theme switch. */
    private static int chipColor(String provider) {
        boolean light = Theme.isLight();
        int[] c = {MainActivity.ACC, MainActivity.ACC2, MainActivity.GRN, MainActivity.AMB, light ? 0xFF1F7F99 : 0xFF4DC9E6, light ? 0xFFB02F6E : 0xFFE667A8};
        return c[(provider.hashCode() & 0x7fffffff) % c.length];
    }

    HomeResultView(final Context c, final OnAdd cb) {
        super(c);
        setLayoutParams(new AbsListView.LayoutParams(-1, -2));
        LinearLayout card = Ui.hbox(c); card.setBackground(Ui.rounded(c, MainActivity.SURF, 14)); card.setPadding(Ui.dp(c, 14), Ui.dp(c, 12), Ui.dp(c, 10), Ui.dp(c, 12));
        LinearLayout left = Ui.vbox(c);
        title = Ui.tv(c, "", 15, MainActivity.TXT, true); title.setMaxLines(2); title.setEllipsize(TextUtils.TruncateAt.END);
        left.addView(title);
        LinearLayout row = Ui.hbox(c);
        chip = Ui.line(c, "", 11, Theme.ON_ACC, true); chip.setPadding(Ui.dp(c, 8), Ui.dp(c, 3), Ui.dp(c, 8), Ui.dp(c, 3));
        meta = Ui.line(c, "", 12, MainActivity.MUT, false);
        row.addView(chip, Ui.lp(c, -2, -2, 0, 0, 0, 8, 0)); row.addView(meta, Ui.lp(c, 0, -2, 1, 0, 0, 0, 0));
        left.addView(row, Ui.lp(c, -1, -2, 0, 0, 8, 0, 0));
        card.addView(left, Ui.lp(c, 0, -2, 1, 0, 0, 8, 0));
        btn = Ui.tv(c, "Add", 14, Theme.ON_ACC, true); btn.setGravity(Gravity.CENTER); btn.setMinWidth(Ui.dp(c, 72)); btn.setMinHeight(Ui.dp(c, 44));
        btn.setPadding(Ui.dp(c, 14), 0, Ui.dp(c, 14), 0);
        btn.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { if (r != null && v.isEnabled()) cb.onAdd(r); } });
        btn.setAccessibilityDelegate(new View.AccessibilityDelegate() {
            @Override public void onInitializeAccessibilityNodeInfo(View host, android.view.accessibility.AccessibilityNodeInfo info) {
                super.onInitializeAccessibilityNodeInfo(host, info); info.setClassName(android.widget.Button.class.getName());
            }
        });
        card.addView(btn, Ui.lp(c, -2, -2, 0, 0, 0, 0, 0));
        addView(card, new FrameLayout.LayoutParams(-1, -2));
        setPadding(Ui.dp(c, 12), Ui.dp(c, 4), Ui.dp(c, 12), Ui.dp(c, 4));
    }

    void bind(JSONObject res, boolean added, boolean hasLink) {
        r = res; Context c = getContext();
        title.setText(res.optString("title", "(untitled)"));
        String prov = res.optString("provider", "");
        chip.setVisibility(prov.length() == 0 ? GONE : VISIBLE); chip.setText(prov);
        chip.setTextColor(Theme.ON_ACC); chip.setBackground(Ui.rounded(c, chipColor(prov), 9));
        String size = res.optString("size", "").trim();
        if (size.matches("\\d+(\\.\\d+)?")) { try { size = Fmt.size(Double.parseDouble(size)); } catch (Exception ignored) { } }
        String det = res.optString("detail", "").trim();
        meta.setText(size.length() > 0 && det.length() > 0 ? size + "  ·  " + det : size.length() > 0 ? size : det);
        if (!hasLink) { btn.setText("No link"); btn.setEnabled(false); btn.setBackground(Ui.rounded(c, MainActivity.SURF2, 12)); btn.setTextColor(MainActivity.MUT); }
        else if (added) { btn.setText("Added"); btn.setEnabled(false); btn.setBackground(Ui.rounded(c, Ui.alpha(MainActivity.GRN, 0x33), 12)); btn.setTextColor(MainActivity.GRN); }
        else { btn.setText("Add"); btn.setEnabled(true); btn.setBackground(Ui.ripple(Ui.rounded(c, MainActivity.ACC, 12), Theme.RIPPLE)); btn.setTextColor(Theme.ON_ACC); }
        btn.setContentDescription((added ? "Added " : "Add ") + res.optString("title", ""));
    }
}
