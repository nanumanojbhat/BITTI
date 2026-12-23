// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;
import org.json.JSONObject;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

/** Small view/format helpers for the details screen. */
final class DetUi {
    private DetUi() { }

    static float density(Context c) { return c.getResources().getDisplayMetrics().density; }
    static int dp(Context c, float v) { return (int) (v * density(c) + 0.5f); }
    /** Text size in px that follows the user's font scale. */
    static float spPx(Context c, float sp) { return TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, sp, c.getResources().getDisplayMetrics()); }

    static GradientDrawable rounded(Context c, int color, float rDp) {
        GradientDrawable g = new GradientDrawable(); g.setColor(color); g.setCornerRadius(dp(c, rDp)); return g;
    }
    static GradientDrawable gradient(Context c, float rDp) {
        GradientDrawable g = new GradientDrawable(GradientDrawable.Orientation.TL_BR, new int[]{MainActivity.ACC, MainActivity.ACC2});
        g.setCornerRadius(dp(c, rDp)); return g;
    }
    /** Rounded background with a ripple on press. */
    static Drawable ripple(Context c, Drawable content, float rDp) {
        return new RippleDrawable(ColorStateList.valueOf(Theme.RIPPLE), content, rounded(c, Color.WHITE, rDp));
    }
    static TextView tv(Context c, String s, float sp, int color, boolean bold) {
        TextView t = new TextView(c); t.setText(s); t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp); t.setTextColor(color);
        if (bold) t.setTypeface(Typeface.DEFAULT_BOLD);
        t.setIncludeFontPadding(false);
        return t;
    }
    static TextView line(Context c, String s, float sp, int color, boolean bold) {
        TextView t = tv(c, s, sp, color, bold); t.setSingleLine(true); t.setEllipsize(TextUtils.TruncateAt.END); return t;
    }
    static LinearLayout vbox(Context c) { LinearLayout l = new LinearLayout(c); l.setOrientation(LinearLayout.VERTICAL); return l; }
    static LinearLayout hbox(Context c) { LinearLayout l = new LinearLayout(c); l.setOrientation(LinearLayout.HORIZONTAL); l.setGravity(Gravity.CENTER_VERTICAL); return l; }
    static LinearLayout.LayoutParams lp(Context c, int w, int h, float weight, int l, int t, int r, int b) {
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(w, h, weight); p.setMargins(dp(c, l), dp(c, t), dp(c, r), dp(c, b)); return p;
    }

    /** Pill-style button with a drawn glyph (at least 48dp high). */
    static LinearLayout pill(Context c, int glyph, String label, int bg, View.OnClickListener l) {
        LinearLayout p = hbox(c); p.setGravity(Gravity.CENTER); p.setMinimumHeight(dp(c, 48));
        p.setPadding(dp(c, 12), dp(c, 6), dp(c, 12), dp(c, 6));
        p.setBackground(ripple(c, rounded(c, bg, 14), 14));
        DetGlyph g = new DetGlyph(c, glyph, MainActivity.TXT);
        p.addView(g, new LinearLayout.LayoutParams(dp(c, 20), dp(c, 20)));
        TextView t = line(c, label, 13, MainActivity.TXT, true); t.setPadding(dp(c, 8), 0, 0, 0);
        p.addView(t, new LinearLayout.LayoutParams(-2, -2));
        p.setClickable(true); p.setFocusable(true); p.setContentDescription(label); p.setOnClickListener(l);
        quiet(g, t); asButton(p);
        return p;
    }

    static int stateColor(String st) {
        if ("downloading".equals(st)) return MainActivity.ACC;
        if ("seeding".equals(st) || "finished".equals(st)) return MainActivity.GRN;
        if ("error".equals(st)) return MainActivity.RED;
        if ("checking".equals(st) || "metadata".equals(st)) return MainActivity.AMB;
        return MainActivity.MUT;
    }
    static int blend(int a, int b, float t) {
        if (t < 0) t = 0; if (t > 1) t = 1;
        int ar = Color.alpha(a), rr = Color.red(a), gg = Color.green(a), bb = Color.blue(a);
        return Color.argb((int) (ar + (Color.alpha(b) - ar) * t), (int) (rr + (Color.red(b) - rr) * t),
                (int) (gg + (Color.green(b) - gg) * t), (int) (bb + (Color.blue(b) - bb) * t));
    }
    static int alpha(int color, int a) { return (color & 0x00FFFFFF) | (a << 24); }

    static String dur(long s) {
        if (s < 0) return "—";
        if (s < 60) return s + "s";
        if (s < 3600) return (s / 60) + "m " + (s % 60) + "s";
        if (s < 86400) return (s / 3600) + "h " + ((s % 3600) / 60) + "m";
        return (s / 86400) + "d " + ((s % 86400) / 3600) + "h";
    }
    static String date(long unix) {
        if (unix <= 0) return "—";
        return new SimpleDateFormat("d MMM yyyy, HH:mm", Locale.getDefault()).format(new Date(unix * 1000L));
    }
    static String pct(double p) {
        if (p < 0) p = 0; if (p > 1) p = 1;
        if (p >= 0.9995) return "100%";
        return String.format(Locale.US, "%.1f%%", p * 100);
    }
    static String baseName(String path) { int i = path.lastIndexOf('/'); return i >= 0 ? path.substring(i + 1) : path; }
    static boolean isAudio(String p) { String s = p.toLowerCase(Locale.US); return s.endsWith(".mp3") || s.endsWith(".flac") || s.endsWith(".m4a") || s.endsWith(".ogg") || s.endsWith(".opus") || s.endsWith(".wav") || s.endsWith(".aac"); }
    static boolean isVideo(String p) { String s = p.toLowerCase(Locale.US); return s.endsWith(".mp4") || s.endsWith(".mkv") || s.endsWith(".webm") || s.endsWith(".avi") || s.endsWith(".mov") || s.endsWith(".m4v") || s.endsWith(".ts") || s.endsWith(".3gp"); }
    static boolean isMedia(String p) { return isAudio(p) || isVideo(p); }

    // ------------------------------------------------------------------ accessibility helpers
    /** Hides decorative children from TalkBack so the parent's own description is the only thing spoken. */
    static void quiet(View... vs) { for (View v : vs) if (v != null) v.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO); }
    /** Makes TalkBack announce a clickable view as a button. */
    static void asButton(View v) { setClassName(v, "android.widget.Button"); }
    /** Overrides the role (class name) a view reports to accessibility services. */
    static void setClassName(View v, final String cls) {
        v.setAccessibilityDelegate(new View.AccessibilityDelegate() {
            @Override public void onInitializeAccessibilityNodeInfo(View host, android.view.accessibility.AccessibilityNodeInfo info) {
                super.onInitializeAccessibilityNodeInfo(host, info); info.setClassName(cls);
            }
        });
    }
    /** Custom TalkBack action ids must carry a non-zero top byte. */
    static int actionId(int n) { return 0x7F0D0000 | n; }
    static void hideKeyboard(View v) {
        try { android.view.inputmethod.InputMethodManager m = (android.view.inputmethod.InputMethodManager) v.getContext().getSystemService(Context.INPUT_METHOD_SERVICE); if (m != null) m.hideSoftInputFromWindow(v.getWindowToken(), 0); } catch (Throwable ignored) { }
    }

    /** Single-line or multi-line themed text field used by the dialogs. */
    static android.widget.EditText edit(Context c, String text, String hint, int inputType, boolean multi) {
        android.widget.EditText e = new android.widget.EditText(c); e.setText(text); e.setHint(hint); e.setInputType(inputType);
        if (multi) { e.setSingleLine(false); e.setMinLines(2); e.setMaxLines(5); e.setGravity(Gravity.TOP | Gravity.START); } else e.setSingleLine(true);
        e.setTextColor(MainActivity.TXT); e.setHintTextColor(MainActivity.MUT); e.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
        e.setBackground(rounded(c, MainActivity.SURF2, 10)); e.setPadding(dp(c, 12), dp(c, 10), dp(c, 12), dp(c, 10));
        e.setMinHeight(dp(c, 48)); e.setSelectAllOnFocus(!multi);
        return e;
    }
    static android.app.AlertDialog.Builder dialog(Context c) { return new android.app.AlertDialog.Builder(c, Theme.dialogTheme()); }

    static JSONObject json(Object... kv) {
        JSONObject o = new JSONObject();
        try { for (int i = 0; i + 1 < kv.length; i += 2) o.put((String) kv[i], kv[i + 1]); } catch (Exception ignored) { }
        return o;
    }
    static String errMsg(Throwable t) {
        if (t instanceof Rpc.RpcError && ((Rpc.RpcError) t).code == -32601) return Rpc.UNSUPPORTED;
        String m = t.getMessage(); return m == null || m.length() == 0 ? t.getClass().getSimpleName() : m;
    }
}
