// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.app.Activity;
import android.graphics.Insets;
import android.os.Build;
import android.view.DisplayCutout;
import android.view.View;
import android.view.WindowInsets;

/**
 * One window-insets helper for every Activity root. apply(root) pads the root by system bars + display cutout
 * (left/top/right) and by max(navigation bar, IME) at the bottom, and records the latest values in the public statics.
 * The statics describe the most recently applied window (activities are shown one at a time).
 */
final class UiInsets {
    private UiInsets() {}

    /** Optional callback after each application of insets (all values in px). */
    interface Listener { void onInsets(int left, int top, int right, int bottom, boolean imeVisible); }

    static int left, top, right, bottom;
    /** Height of the IME inset (0 when hidden). */
    static int ime;
    /** System-gesture insets (API 30+; 0 below): the edge strips where the back gesture starts. */
    static int gestureLeft, gestureRight;

    static void apply(View root) { apply(root, null); }

    static void apply(final View root, final Listener l) {
        if (Build.VERSION.SDK_INT >= 30 && root.getContext() instanceof Activity) {
            ((Activity) root.getContext()).getWindow().setDecorFitsSystemWindows(false);
        }
        root.setOnApplyWindowInsetsListener(new View.OnApplyWindowInsetsListener() {
            public WindowInsets onApplyWindowInsets(View v, WindowInsets in) {
                compute(in);
                v.setPadding(left, top, right, bottom);
                if (l != null) l.onInsets(left, top, right, bottom, ime > 0);
                return in;
            }
        });
        root.requestApplyInsets();
    }

    @SuppressWarnings("deprecation")
    private static void compute(WindowInsets in) {
        if (Build.VERSION.SDK_INT >= 30) {
            Insets bars = in.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            Insets keyboard = in.getInsets(WindowInsets.Type.ime());
            Insets gest = in.getInsets(WindowInsets.Type.systemGestures());
            left = bars.left; top = bars.top; right = bars.right;
            ime = keyboard.bottom;
            bottom = Math.max(bars.bottom, keyboard.bottom);
            gestureLeft = gest.left; gestureRight = gest.right;
        } else {
            int l = in.getSystemWindowInsetLeft(), t = in.getSystemWindowInsetTop(), r = in.getSystemWindowInsetRight(), b = in.getSystemWindowInsetBottom();
            if (Build.VERSION.SDK_INT >= 28) {
                DisplayCutout dc = in.getDisplayCutout();
                if (dc != null) {
                    l = Math.max(l, dc.getSafeInsetLeft()); r = Math.max(r, dc.getSafeInsetRight()); t = Math.max(t, dc.getSafeInsetTop());
                }
            }
            left = l; top = t; right = r; bottom = b;
            ime = 0; gestureLeft = 0; gestureRight = 0;
        }
    }
}
