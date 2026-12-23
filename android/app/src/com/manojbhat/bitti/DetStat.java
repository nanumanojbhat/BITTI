// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.text.TextUtils;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;

/** One stat card: small label, value, optional sub line. */
final class DetStat extends LinearLayout {
    final TextView lab, val, sub;

    DetStat(Context c, String label) {
        super(c);
        setOrientation(VERTICAL);
        setBackground(DetUi.rounded(c, MainActivity.SURF, 14));
        setPadding(DetUi.dp(c, 12), DetUi.dp(c, 10), DetUi.dp(c, 12), DetUi.dp(c, 10));
        setMinimumHeight(DetUi.dp(c, 64));
        lab = DetUi.line(c, label, 11, MainActivity.MUT, false);
        val = DetUi.tv(c, "—", 16, MainActivity.TXT, true); val.setMaxLines(2); val.setEllipsize(TextUtils.TruncateAt.END);
        sub = DetUi.tv(c, "", 11, MainActivity.MUT, false); sub.setMaxLines(2); sub.setEllipsize(TextUtils.TruncateAt.END); sub.setVisibility(GONE);
        addView(lab, new LayoutParams(-1, -2));
        addView(val, DetUi.lp(c, -1, -2, 0, 0, 3, 0, 0));
        addView(sub, DetUi.lp(c, -1, -2, 0, 0, 2, 0, 0));
        setContentDescription(label);
        DetUi.quiet(lab, val, sub);
    }

    void set(String v, String s, int color) {
        val.setText(v); val.setTextColor(color);
        if (s == null || s.length() == 0) sub.setVisibility(GONE); else { sub.setText(s); sub.setVisibility(VISIBLE); }
        setContentDescription(lab.getText() + ": " + v + (s == null || s.length() == 0 ? "" : ", " + s));
    }
    void small() { val.setTextSize(android.util.TypedValue.COMPLEX_UNIT_SP, 13); val.setMaxLines(3); }
    void tappable(View.OnClickListener l) {
        setBackground(DetUi.ripple(getContext(), DetUi.rounded(getContext(), MainActivity.SURF, 14), 14));
        setClickable(true); setFocusable(true); setOnClickListener(l);
    }
}
