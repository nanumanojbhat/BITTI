// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.SharedPreferences;
import android.content.res.Configuration;
import android.graphics.drawable.ColorDrawable;
import android.os.Build;
import android.view.View;
import android.view.Window;

/**
 * Palette switcher. The ten classic colours stay in MainActivity (BG, SURF, SURF2, TXT, MUT, ACC, ACC2, GRN, RED, AMB) as
 * non-final statics, so every existing "MainActivity.BG" reference reads the live value. Theme.init(Context) assigns them
 * (and the extra tokens below) from the persisted mode. Default is DARK, which is exactly the original palette.
 * Prefs live in the existing "bitti_ui" SharedPreferences: int "themeMode", boolean "dynamicAccent".
 */
final class Theme {
    static final int DARK = 0, AMOLED = 1, LIGHT = 2, SYSTEM = 3;
    static final String PREFS = "bitti_ui", KEY_MODE = "themeMode", KEY_DYN = "dynamicAccent";

    // Extra tokens (not in MainActivity). Values are live: read them when building views, never cache in a static final.
    /** Divider / hairline. */
    static int HAIR = 0xFF1E2230;
    /** Popup, menu and sheet surface. */
    static int POP = 0xFF1D2231;
    /** Snackbar surface. */
    static int SNK = 0xFF2B3144;
    /** Text / glyph colour on an ACC fill (primary buttons). */
    static int ON_ACC = 0xFF0E1015;
    /** Scrim behind sheets and dialogs. */
    static int SCRIM = 0x99000000;
    /** Ripple colour for tappable surfaces (use instead of 0x33FFFFFF). */
    static int RIPPLE = 0x33FFFFFF;

    /** Colour of a downloading torrent (speed text, button). Dark palettes: #7AA2FF; light: the accent. */
    static int DL = 0xFF7AA2FF;

    private static int mode = DARK;
    private static boolean dynamic = false;
    private static boolean light = false;
    private static int version = 0;

    private Theme() {}

    /** Reads the persisted mode, resolves System against the current uiMode, and assigns every palette field. Cheap; call first in onCreate. */
    static void init(Context c) {
        SharedPreferences sp = c.getApplicationContext().getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        int m = sp.getInt(KEY_MODE, DARK);
        if (m < DARK || m > SYSTEM) m = DARK;
        mode = m;
        dynamic = sp.getBoolean(KEY_DYN, false);
        int r = resolve(c);
        light = r == LIGHT;
        int prev = sig();
        switch (r) {
            case AMOLED:
            default: // DARK and AMOLED share one palette (same as the Windows app); AMOLED has a pure black background
                MainActivity.BG = r == AMOLED ? 0xFF000000 : 0xFF0B0D12; MainActivity.SURF = 0xFF151923; MainActivity.SURF2 = 0xFF232938;
                MainActivity.TXT = 0xFFF2F4F8; MainActivity.MUT = 0xFF9AA3B5;
                MainActivity.ACC = 0xFF86A0FF; MainActivity.ACC2 = 0xFF7AA2FF;
                MainActivity.GRN = 0xFF4ADE80; MainActivity.RED = 0xFFFF6B6B; MainActivity.AMB = 0xFFFFB547;
                DL = 0xFF7AA2FF;
                HAIR = 0xFF1A1F2B; POP = 0xFF1C212D; SNK = 0xFF262D3D; ON_ACC = 0xFF0E1015; SCRIM = 0xB3000000; RIPPLE = 0x33FFFFFF;
                break;
            case LIGHT:
                MainActivity.BG = 0xFFF6F7FB; MainActivity.SURF = 0xFFFFFFFF; MainActivity.SURF2 = 0xFFE8EBF4;
                MainActivity.TXT = 0xFF12141A; MainActivity.MUT = 0xFF5B6275;
                MainActivity.ACC = 0xFF3F5FE0; MainActivity.ACC2 = 0xFF2F4BC4;
                MainActivity.GRN = 0xFF0B7A4D; MainActivity.RED = 0xFFC62A39; MainActivity.AMB = 0xFF9A5B00; DL = 0xFF3F5FE0;
                HAIR = 0xFFE1E5EF; POP = 0xFFFFFFFF; SNK = 0xFFDCE0EC; ON_ACC = 0xFFFFFFFF; SCRIM = 0x66000000; RIPPLE = 0x22000000;
                break;
        }
        if (dynamic && Build.VERSION.SDK_INT >= 31) applyDynamicAccent(c);
        if (sig() != prev) version++;
    }

    private static int sig() { return (MainActivity.BG * 31 + MainActivity.ACC) * 31 + MainActivity.TXT; }

    /** API 31+: ACC from system_accent1 (300 dark / 600 light), ACC2 from system_accent3. Falls back to brand ACC if contrast vs BG is under 3.0. */
    private static void applyDynamicAccent(Context c) {
        try {
            int a = c.getResources().getColor(light ? android.R.color.system_accent1_600 : android.R.color.system_accent1_300, c.getTheme());
            int b = c.getResources().getColor(light ? android.R.color.system_accent3_600 : android.R.color.system_accent3_300, c.getTheme());
            a = 0xFF000000 | a; b = 0xFF000000 | b;
            if (contrast(a, MainActivity.BG) >= 3.0) {
                MainActivity.ACC = a;
                MainActivity.ACC2 = b;
                // pick the text colour that reads better on the accent fill
                ON_ACC = contrast(0xFF0E1015, a) >= contrast(0xFFFFFFFF, a) ? 0xFF0E1015 : 0xFFFFFFFF;
            }
        } catch (RuntimeException e) { /* resource missing on this ROM: keep brand accent */ }
    }

    /** The concrete palette in use: DARK, AMOLED or LIGHT (System resolved against the current uiMode; night maps to DARK). */
    static int resolve(Context c) {
        if (mode != SYSTEM) return mode;
        int night = c.getResources().getConfiguration().uiMode & Configuration.UI_MODE_NIGHT_MASK;
        return night == Configuration.UI_MODE_NIGHT_NO ? LIGHT : DARK;
    }

    /** The stored mode: DARK, AMOLED, LIGHT or SYSTEM. */
    static int mode() { return mode; }
    static boolean isLight() { return light; }
    static boolean isAmoled() { return !light && MainActivity.BG == 0xFF000000; }
    static boolean dynamicAccent() { return dynamic; }
    /** True when the stored mode is SYSTEM (MainActivity.onConfigurationChanged should then call init + recreate). */
    static boolean followsSystem() { return mode == SYSTEM; }
    /** Bumped whenever init() changes the palette; an Activity in the back stack compares it in onResume and recreates if different. */
    static int version() { return version; }

    /** Saves the mode, re-inits the palette and recreates the given Activity. Other open Activities should check version() in onResume. */
    static void set(Activity a, int newMode) {
        if (newMode < DARK || newMode > SYSTEM) newMode = DARK;
        a.getApplicationContext().getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putInt(KEY_MODE, newMode).apply();
        init(a);
        a.recreate();
    }

    /** Saves the dynamic-accent switch (no effect below API 31), re-inits and recreates. */
    static void setDynamicAccent(Activity a, boolean on) {
        a.getApplicationContext().getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putBoolean(KEY_DYN, on).apply();
        init(a);
        a.recreate();
    }

    /** True when the system can provide dynamic accent colours (API 31+). */
    static boolean dynamicSupported() { return Build.VERSION.SDK_INT >= 31; }

    /** Dialog theme id for AlertDialog/TimePickerDialog constructors: DEVICE_DEFAULT_LIGHT on Light, otherwise DARK. */
    static int dialogTheme() { return light ? AlertDialog.THEME_DEVICE_DEFAULT_LIGHT : AlertDialog.THEME_DEVICE_DEFAULT_DARK; }

    /**
     * Call in onCreate after Theme.init and before setContentView: paints the window background with BG (no flash behind
     * the content after a recreate) and sets status/navigation bar icon colours (dark icons on Light).
     */
    static void applyWindow(Activity a) {
        Window w = a.getWindow();
        w.setBackgroundDrawable(new ColorDrawable(MainActivity.BG));
        applyBars(a);
    }

    /** Status and navigation bar icon colours for the current palette. */
    @SuppressWarnings("deprecation")
    static void applyBars(Activity a) {
        Window w = a.getWindow();
        w.getDecorView();   // installs the decor view; getInsetsController() is null-unsafe before it exists
        if (Build.VERSION.SDK_INT >= 30) {
            try {
                android.view.WindowInsetsController ic = w.getInsetsController();
                if (ic != null) {
                    int mask = android.view.WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS | android.view.WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
                    ic.setSystemBarsAppearance(light ? mask : 0, mask);
                }
            } catch (Throwable ignored) { }
        } else {
            View d = w.getDecorView();
            int f = d.getSystemUiVisibility();
            int bits = View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR | View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
            d.setSystemUiVisibility(light ? (f | bits) : (f & ~bits));
        }
    }

    /** WCAG relative luminance contrast ratio (1..21) between two opaque colours. */
    static double contrast(int fg, int bg) {
        double l1 = lum(fg), l2 = lum(bg);
        double hi = Math.max(l1, l2), lo = Math.min(l1, l2);
        return (hi + 0.05) / (lo + 0.05);
    }
    private static double lum(int c) {
        return 0.2126 * lin((c >> 16) & 255) + 0.7152 * lin((c >> 8) & 255) + 0.0722 * lin(c & 255);
    }
    private static double lin(int v) {
        double s = v / 255.0;
        return s <= 0.03928 ? s / 12.92 : Math.pow((s + 0.055) / 1.055, 2.4);
    }
}
