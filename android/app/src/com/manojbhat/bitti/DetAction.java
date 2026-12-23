// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.text.TextUtils;
import android.view.Gravity;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;

/** Large one-tap action button: 52dp disc with a drawn glyph and a caption, optionally highlighted (toggle on) or destructive. */
final class DetAction extends LinearLayout {
    private final DetGlyph glyph;
    private final TextView label;
    private final FrameLayout disc;
    private boolean on, danger;
    private int type;

    DetAction(Context c, int glyphType, String text) {
        super(c);
        type = glyphType;
        setOrientation(VERTICAL); setGravity(Gravity.CENTER_HORIZONTAL);
        setPadding(DetUi.dp(c, 4), DetUi.dp(c, 6), DetUi.dp(c, 4), DetUi.dp(c, 4));
        setMinimumWidth(DetUi.dp(c, 64));
        disc = new FrameLayout(c);
        glyph = new DetGlyph(c, glyphType, MainActivity.TXT);
        disc.addView(glyph, new FrameLayout.LayoutParams(DetUi.dp(c, 26), DetUi.dp(c, 26), Gravity.CENTER));
        addView(disc, new LinearLayout.LayoutParams(DetUi.dp(c, 52), DetUi.dp(c, 52)));
        label = DetUi.line(c, text, 11, MainActivity.MUT, false);
        label.setGravity(Gravity.CENTER);
        label.setPadding(0, DetUi.dp(c, 5), 0, 0);
        addView(label, new LinearLayout.LayoutParams(-1, -2));
        setClickable(true); setFocusable(true);
        setContentDescription(text);
        DetUi.quiet(disc, glyph, label); DetUi.asButton(this);
        restyle();
    }

    void setLabel(String s) { label.setText(s); setContentDescription(s); }
    void setGlyph(int t) { type = t; restyle(); }
    void setOn(boolean v) { if (on != v) { on = v; restyle(); } }
    void setDanger(boolean v) { danger = v; restyle(); }
    boolean isOn() { return on; }

    @Override public void setEnabled(boolean e) { super.setEnabled(e); setAlpha(e ? 1f : 0.4f); }

    private void restyle() {
        Context c = getContext();
        if (on) disc.setBackground(DetUi.ripple(c, DetUi.gradient(c, 18), 18));
        else disc.setBackground(DetUi.ripple(c, DetUi.rounded(c, danger ? DetUi.blend(MainActivity.SURF, MainActivity.RED, 0.10f) : MainActivity.SURF2, 18), 18));
        glyph.set(type, on ? Theme.ON_ACC : danger ? MainActivity.RED : MainActivity.TXT, 0);
        label.setTextColor(on ? MainActivity.TXT : MainActivity.MUT);
        label.setEllipsize(TextUtils.TruncateAt.END);
    }
}
