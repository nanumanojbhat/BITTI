// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.res.ColorStateList;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.os.Build;
import android.provider.Settings;
import android.text.Editable;
import android.text.InputType;
import android.text.TextUtils;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.View;
import android.view.ViewOutlineProvider;
import android.widget.CompoundButton;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.SeekBar;
import android.widget.Switch;
import android.widget.TextView;
import org.json.JSONObject;
import java.util.Map;

/**
 * Settings pages that are not plain engine toggles (WP-SET): Appearance (theme tiles, system accent, live preview, default sort)
 * and Notifications, plus the shared building blocks used by HomeSettings and HomeBackup:
 * Rows (row/group/switch/button builders), Dlg (themed dialogs: number stepper, log-scale speed slider, choice, text) and
 * Store (the "bitti_ui" keys owned by the settings screens, and the engine options mirrored there).
 * Every colour comes from MainActivity statics or Theme tokens, read when the view is built (the page is rebuilt after recreate()).
 */
final class HomeAppearance {
    private HomeAppearance() {}

    static final String UI = "bitti_ui";

    // ================================================================== Appearance page (R2, R17)
    /** Contract from UX_PLAN 3.2: fills the Appearance sub-page. */
    static void build(final MainActivity a, LinearLayout subBody) {
        final Rows r = new Rows(a);
        final Context c = a;
        // ---- theme tiles
        subBody.addView(r.section("Theme"));
        LinearLayout box = Ui.hbox(c); box.setPadding(r.dp(8), r.dp(10), r.dp(8), r.dp(10));
        box.setBackground(Ui.rounded(c, MainActivity.SURF, 14));
        LinearLayout.LayoutParams bp = new LinearLayout.LayoutParams(-1, -2); bp.setMargins(r.dp(12), 0, r.dp(12), 0);
        String[] names = {"Dark", "AMOLED", "Light", "System"};
        int[] modes = {Theme.DARK, Theme.AMOLED, Theme.LIGHT, Theme.SYSTEM};
        for (int i = 0; i < 4; i++) {
            final int m = modes[i];
            ThemeTile t = new ThemeTile(c, m, names[i], Theme.mode() == m);
            t.setOnClickListener(new View.OnClickListener() { public void onClick(View v) {
                if (Theme.mode() == m) return;
                UiHaptic.segment(v);
                rememberPage(a, HomeSettings.ST_APPEARANCE);
                Theme.set(a, m);
            } });
            LinearLayout.LayoutParams tp = new LinearLayout.LayoutParams(0, -2, 1f); tp.setMargins(r.dp(4), 0, r.dp(4), 0);
            box.addView(t, tp);
        }
        subBody.addView(box, bp);
        subBody.addView(r.note("System follows your phone's light and dark setting. AMOLED is pure black."));

        // ---- accent
        subBody.addView(r.section("Accent"));
        if (Theme.dynamicSupported()) {
            subBody.addView(r.group(r.switchRow("Use system accent colours", "Take the accent from your wallpaper. Backgrounds stay BITTI.", Theme.dynamicAccent(), new CompoundButton.OnCheckedChangeListener() {
                public void onCheckedChanged(CompoundButton b, boolean on) {
                    if (on == Theme.dynamicAccent()) return;
                    rememberPage(a, HomeSettings.ST_APPEARANCE);
                    Theme.setDynamicAccent(a, on);
                } })));
        } else {
            LinearLayout off = r.row("Use system accent colours", "Needs Android 12 or later", null, null);
            off.setAlpha(0.5f);
            subBody.addView(r.group(off));
        }

        // ---- live preview with the tokens that are active right now
        subBody.addView(r.section("Preview"));
        subBody.addView(previewCard(r));

        // ---- list
        subBody.addView(r.section("List"));
        final TextView vSort = r.val(); vSort.setText(MainActivity.SORT_NAMES[a.sortMode()]);
        subBody.addView(r.group(r.row("Default sort", "How torrents are ordered", vSort, new View.OnClickListener() { public void onClick(View v) {
            Dlg.choice(a, "Sort torrents by", MainActivity.SORT_NAMES, a.sortMode(), new Dlg.IntCb() { public void on(int w) {
                a.setSortMode(w); vSort.setText(MainActivity.SORT_NAMES[a.sortMode()]); } }); } })));
    }

    /** Asks MainActivity (via REQUESTS_SET.md) to reopen this settings sub-page after the Activity is recreated by a theme change. */
    static void rememberPage(Context c, int page) {
        Store.ui(c).edit().putInt("reopenSub", page).putLong("reopenSubAt", System.currentTimeMillis()).apply();
    }

    private static View previewCard(Rows r) {
        Context c = r.c;
        LinearLayout card = Ui.vbox(c); card.setPadding(r.dp(16), r.dp(14), r.dp(16), r.dp(14));
        card.setBackground(Ui.rounded(c, MainActivity.SURF, 14));
        card.addView(Ui.line(c, "Sample torrent", 15, MainActivity.TXT, true));
        TextView sub = Ui.line(c, "1.4 GB of 2.3 GB  ·  62%  ·  3.2 MB/s", 12, MainActivity.MUT, false); sub.setPadding(0, r.dp(3), 0, r.dp(10));
        card.addView(sub);
        LinearLayout bar = Ui.hbox(c); bar.setWeightSum(100);
        bar.setBackground(Ui.rounded(c, MainActivity.SURF2, 3)); bar.setClipToOutline(true); bar.setOutlineProvider(ViewOutlineProvider.BACKGROUND);
        View fill = new View(c);
        GradientDrawable g = new GradientDrawable(GradientDrawable.Orientation.LEFT_RIGHT, new int[]{MainActivity.ACC, MainActivity.ACC2});
        fill.setBackground(g);
        bar.addView(fill, new LinearLayout.LayoutParams(0, r.dp(6), 62f));
        bar.addView(new View(c), new LinearLayout.LayoutParams(0, r.dp(6), 38f));
        card.addView(bar, new LinearLayout.LayoutParams(-1, r.dp(6)));
        LinearLayout chips = Ui.hbox(c); chips.setPadding(0, r.dp(14), 0, 0);
        chips.addView(r.pill("Resume", true), Ui.lp(c, -2, -2, 0, 0, 0, 8, 0));
        chips.addView(r.pill("Pause", false), Ui.lp(c, -2, -2, 0, 0, 0, 12, 0));
        chips.addView(Ui.tv(c, "Seeding", 12, MainActivity.GRN, true), Ui.lp(c, -2, -2, 0, 0, 0, 10, 0));
        chips.addView(Ui.tv(c, "Queued", 12, MainActivity.AMB, true), Ui.lp(c, -2, -2, 0, 0, 0, 10, 0));
        chips.addView(Ui.tv(c, "Error", 12, MainActivity.RED, true));
        card.addView(chips);
        card.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS);
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-1, -2); p.setMargins(r.dp(12), 0, r.dp(12), 0); card.setLayoutParams(p);
        return card;
    }

    /** Mini preview of one palette. Palette values mirror Theme.init (preview only; the live UI always reads Theme/MainActivity). */
    private static final class ThemeTile extends View {
        private static final int[][] PAL = {
            {0xFF0E1015, 0xFF171A22, 0xFF5B7CFA, 0xFFEDEFF5},   // Dark: bg, surf, acc, txt
            {0xFF000000, 0xFF0B0D12, 0xFF5B7CFA, 0xFFEDEFF5},   // AMOLED
            {0xFFF6F7FB, 0xFFFFFFFF, 0xFF3F5FE0, 0xFF12141A}    // Light
        };
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final RectF rf = new RectF(), tmp = new RectF();
        private final Path clip = new Path(), tri = new Path();
        private final int mode; private final String label; private final boolean sel;

        ThemeTile(Context c, int mode, String label, boolean sel) {
            super(c); this.mode = mode; this.label = label; this.sel = sel;
            setClickable(true); setSelected(sel);
            setContentDescription(label + " theme" + (sel ? ", selected" : ""));
            GradientDrawable mask = new GradientDrawable(); mask.setColor(0xFF000000); mask.setCornerRadius(Ui.dpf(c, 12));
            setBackground(new RippleDrawable(ColorStateList.valueOf(Theme.RIPPLE), null, mask));
        }
        @Override protected void onMeasure(int w, int h) { setMeasuredDimension(MeasureSpec.getSize(w), Ui.dp(getContext(), 104)); }
        @Override protected void onDraw(Canvas cv) {
            Context c = getContext(); float d = Ui.dpf(c, 1);
            float w = getWidth(), h = getHeight();
            // preview area
            float pad = 6 * d;
            rf.set(pad, pad, w - pad, h - 30 * d);
            clip.reset(); clip.addRoundRect(rf, 10 * d, 10 * d, Path.Direction.CW);
            cv.save(); cv.clipPath(clip);
            if (mode == Theme.SYSTEM) {
                drawPreview(cv, rf, PAL[0], d);
                tri.reset(); tri.moveTo(rf.right, rf.top); tri.lineTo(rf.right, rf.bottom); tri.lineTo(rf.left, rf.bottom); tri.close();
                cv.save(); cv.clipPath(tri); drawPreview(cv, rf, PAL[2], d); cv.restore();
            } else drawPreview(cv, rf, PAL[mode == Theme.AMOLED ? 1 : mode == Theme.LIGHT ? 2 : 0], d);
            cv.restore();
            // preview outline so the black tile stays visible on a dark surface
            p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(d); p.setColor(Theme.HAIR); p.setShader(null);
            cv.drawRoundRect(rf, 10 * d, 10 * d, p);
            // label
            p.setStyle(Paint.Style.FILL); p.setTextAlign(Paint.Align.CENTER); p.setTextSize(Ui.sp(c, 13));
            p.setTypeface(sel ? Typeface.DEFAULT_BOLD : Typeface.DEFAULT);
            p.setColor(sel ? MainActivity.ACC : MainActivity.TXT);
            cv.drawText(label, w / 2f, h - 9 * d, p);
            // selection ring
            p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(sel ? 2 * d : d); p.setColor(sel ? MainActivity.ACC : Theme.HAIR);
            tmp.set(d, d, w - d, h - d); cv.drawRoundRect(tmp, 12 * d, 12 * d, p);
        }
        private void drawPreview(Canvas cv, RectF a, int[] pal, float d) {
            p.setStyle(Paint.Style.FILL); p.setColor(pal[0]); cv.drawRect(a, p);
            // title bar
            p.setColor(pal[3]); p.setAlpha(150);
            tmp.set(a.left + 8 * d, a.top + 8 * d, a.left + 8 * d + 26 * d, a.top + 8 * d + 4 * d); cv.drawRoundRect(tmp, 2 * d, 2 * d, p);
            // card
            p.setAlpha(255); p.setColor(pal[1]);
            tmp.set(a.left + 6 * d, a.top + 18 * d, a.right - 6 * d, a.top + 18 * d + 26 * d); cv.drawRoundRect(tmp, 5 * d, 5 * d, p);
            p.setColor(pal[3]); p.setAlpha(170);
            RectF t = new RectF(a.left + 12 * d, a.top + 24 * d, a.left + 12 * d + 24 * d, a.top + 24 * d + 3.5f * d); cv.drawRoundRect(t, 2 * d, 2 * d, p);
            p.setAlpha(255); p.setColor(pal[2]);
            t.set(a.left + 12 * d, a.top + 33 * d, a.right - 22 * d, a.top + 33 * d + 4 * d); cv.drawRoundRect(t, 2 * d, 2 * d, p);
        }
    }

    // ================================================================== Notifications page (S5, S8, R7)
    static void notifications(final MainActivity a, LinearLayout subBody) {
        final Rows r = new Rows(a);
        final Context c = a;
        subBody.addView(r.section("Alerts"));
        subBody.addView(r.group(r.switchRow("Finished alerts", "Notify when a download completes", Prefs.notifyDone(c), new CompoundButton.OnCheckedChangeListener() {
            public void onCheckedChanged(CompoundButton b, boolean on) { Prefs.p(c).edit().putBoolean("notifyDone", on).apply(); } })));

        subBody.addView(r.section("Progress"));
        final TextView vChip = r.val(); vChip.setText(Store.CHIP_NAMES[Prefs.chipMode(c)]);
        String liveSub = Build.VERSION.SDK_INT < 36 ? "Shows progress as a Live Update. Needs Android 16; this phone shows the normal notification."
            : BittiService.canPromote(c) ? "Show progress as a Live Update while downloading." : "Show progress as a Live Update. Currently switched off for BITTI in Android settings.";
        subBody.addView(r.group(
            r.switchRow("Live progress", liveSub, Prefs.livePromote(c), new CompoundButton.OnCheckedChangeListener() {
                public void onCheckedChanged(CompoundButton b, boolean on) { Prefs.setLivePromote(c, on); } }),
            r.row("Chip text", "Short text in the status bar chip while Live progress is on", vChip, new View.OnClickListener() { public void onClick(View v) {
                Dlg.choice(a, "Chip text", Store.CHIP_NAMES, Prefs.chipMode(c), new Dlg.IntCb() { public void on(int w) {
                    Prefs.setChipMode(c, w); vChip.setText(Store.CHIP_NAMES[w]); } }); } })));
        subBody.addView(r.note("Auto shows the percent when one download is active and the speed when several are."));

        subBody.addView(r.section("Lock screen"));
        subBody.addView(r.group(r.switchRow("Show torrent names on lock screen", "Off: the lock screen only says how many downloads are active.", Prefs.lockNames(c), new CompoundButton.OnCheckedChangeListener() {
            public void onCheckedChanged(CompoundButton b, boolean on) { Prefs.setLockNames(c, on); } })));
        subBody.addView(r.note("Your phone's own lock-screen setting can hide more than this."));

        subBody.addView(r.section("System"));
        LinearLayout sys = r.row("Notification settings", "Channels, sounds and badges in Android settings", null, new View.OnClickListener() { public void onClick(View v) {
            try { a.startActivity(BittiService.notificationSettingsIntent(c)); }
            catch (Throwable t) { a.toast("Open Android Settings > Notifications"); } } });
        if (Build.VERSION.SDK_INT >= 36) {
            LinearLayout live = r.row("Live Updates (system)", "Allow or block promoted notifications for BITTI", null, new View.OnClickListener() { public void onClick(View v) {
                try { a.startActivity(BittiService.promotionSettingsIntent(c)); }
                catch (Throwable t) { a.toast("Open Android Settings > Notifications"); } } });
            subBody.addView(r.group(sys, live));
        } else subBody.addView(r.group(sys));
    }

    // ================================================================== Store: keys of the settings screens
    /**
     * A local mirror (bitti_ui "eng.*") of the engine options that Prefs does not own: addPublicTrackers and connRate. The engine persists
     * its own copy; the mirror lets the page show values at once, survive an engine that is down, and travel in a backup. Peer caps live in
     * Prefs (maxPeers, maxPeersGlobal) because BittiService pushes those itself.
     */
    static final class Store {
        static final String[] CHIP_NAMES = {"Auto", "Percent", "Speed", "Off"};
        static final String ENG = "eng.", DIRTY = "eng.dirty";

        static SharedPreferences ui(Context c) { return c.getApplicationContext().getSharedPreferences(UI, Context.MODE_PRIVATE); }

        static int engInt(Context c, String key, int def) { try { return ui(c).getInt(ENG + key, def); } catch (ClassCastException e) { return def; } }
        static boolean engBool(Context c, String key, boolean def) { try { return ui(c).getBoolean(ENG + key, def); } catch (ClassCastException e) { return def; } }

        /** Saves the option locally and pushes it to the engine on a worker thread; kept pending (and re-sent later) when the engine is down. */
        static void setEngInt(final Context c, String key, int v) { ui(c).edit().putInt(ENG + key, v).putBoolean(DIRTY, true).apply(); pushAsync(c); }
        static void setEngBool(final Context c, String key, boolean v) { ui(c).edit().putBoolean(ENG + key, v).putBoolean(DIRTY, true).apply(); pushAsync(c); }
        static void pushAsync(final Context c) { new Thread(new Runnable() { public void run() { pushEngine(c); } }, "bitti-set-push").start(); }

        /** Sends every mirrored engine option with one settings.set. Blocking: call off the UI thread. True when the engine accepted it. */
        static boolean pushEngine(Context c) {
            SharedPreferences sp = ui(c);
            JSONObject o = new JSONObject();
            try {
                for (Map.Entry<String, ?> e : sp.getAll().entrySet()) {
                    String k = e.getKey();
                    if (!k.startsWith(ENG) || k.equals(DIRTY)) continue;
                    Object v = e.getValue();
                    if (v instanceof Integer || v instanceof Boolean) o.put(k.substring(ENG.length()), v);
                }
            } catch (Exception ex) { return false; }
            if (o.length() == 0) { sp.edit().putBoolean(DIRTY, false).apply(); return true; }
            boolean ok = Rpc.tryCall("settings.set", o);
            if (ok) sp.edit().putBoolean(DIRTY, false).apply();
            return ok;
        }

        /** Pending local changes go to the engine first; otherwise the engine's values refresh the mirror. Blocking: call off the UI thread. */
        static void syncEngine(Context c) {
            if (!Rpc.ready()) return;
            SharedPreferences sp = ui(c);
            if (sp.getBoolean(DIRTY, false)) { pushEngine(c); return; }
            try {
                JSONObject o = Rpc.object("settings.get", null);
                SharedPreferences.Editor ed = sp.edit();
                String[] ik = {"connRate"};
                for (int i = 0; i < ik.length; i++) if (o.has(ik[i])) ed.putInt(ENG + ik[i], o.optInt(ik[i]));
                if (o.has("addPublicTrackers")) ed.putBoolean(ENG + "addPublicTrackers", o.optBoolean("addPublicTrackers", true));
                ed.apply();
            } catch (Throwable ignored) { }
        }
    }

    // ================================================================== Rows: shared row builders
    static final class Rows {
        final MainActivity a; final Context c;
        Rows(MainActivity a) { this.a = a; this.c = a; }
        int dp(float v) { return Ui.dp(c, v); }
        TextView section(String t) { TextView x = Ui.tv(c, t, 13, MainActivity.MUT, true); x.setPadding(dp(18), dp(20), dp(18), dp(6)); return x; }
        TextView note(String t) { TextView x = Ui.tv(c, t, 12, MainActivity.MUT, false); x.setPadding(dp(18), dp(8), dp(18), dp(4)); return x; }
        TextView val() { TextView t = Ui.tv(c, "", 14, MainActivity.MUT, false); t.setGravity(Gravity.END); t.setMaxWidth(dp(190)); t.setSingleLine(true); t.setEllipsize(TextUtils.TruncateAt.MIDDLE); return t; }
        LinearLayout row(String title, String sub, View right, View.OnClickListener l) {
            LinearLayout r = Ui.hbox(c); r.setPadding(dp(18), dp(12), dp(18), dp(12)); r.setMinimumHeight(dp(56)); r.setBackgroundColor(MainActivity.SURF);
            LinearLayout left = Ui.vbox(c); left.addView(Ui.tv(c, title, 15, MainActivity.TXT, false));
            if (sub != null) { TextView st = Ui.tv(c, sub, 12, MainActivity.MUT, false); st.setPadding(0, dp(2), 0, 0); left.addView(st); }
            r.addView(left, Ui.lp(c, 0, -2, 1, 0, 0, 8, 0));
            if (right != null) r.addView(right);
            if (l != null) { r.setOnClickListener(l); r.setForeground(Ui.ripple(null, Theme.RIPPLE)); }
            return r;
        }
        LinearLayout group(View... rows) {
            LinearLayout g = Ui.vbox(c); g.setBackground(Ui.rounded(c, MainActivity.SURF, 14)); g.setClipToOutline(true); g.setOutlineProvider(ViewOutlineProvider.BACKGROUND);
            for (int i = 0; i < rows.length; i++) { if (i > 0) g.addView(Ui.hair(c, MainActivity.BG)); g.addView(rows[i]); }
            LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-1, -2); p.setMargins(dp(12), 0, dp(12), 0); g.setLayoutParams(p); return g;
        }
        Switch sw(boolean on, final CompoundButton.OnCheckedChangeListener l) {
            Switch s = new Switch(c); s.setChecked(on);
            int off = Ui.alpha(MainActivity.MUT, 0xFF);
            s.setThumbTintList(new ColorStateList(new int[][]{{android.R.attr.state_checked}, {}}, new int[]{MainActivity.ACC, off}));
            s.setTrackTintList(new ColorStateList(new int[][]{{android.R.attr.state_checked}, {}}, new int[]{Ui.alpha(MainActivity.ACC, 0x66), Ui.alpha(MainActivity.MUT, 0x44)}));
            s.setOnCheckedChangeListener(new CompoundButton.OnCheckedChangeListener() { public void onCheckedChanged(CompoundButton b, boolean isOn) { UiHaptic.toggle(b, isOn); l.onCheckedChanged(b, isOn); } });
            return s;
        }
        LinearLayout switchRow(String title, String sub, boolean on, CompoundButton.OnCheckedChangeListener l) {
            final Switch s = sw(on, l); LinearLayout r = row(title, sub, s, null);
            r.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { s.toggle(); } });
            r.setForeground(Ui.ripple(null, Theme.RIPPLE));
            return r;
        }
        /** Small rounded button: primary = accent fill, otherwise a neutral surface. */
        TextView pill(String label, boolean primary) {
            TextView t = Ui.tv(c, label, 13, primary ? Theme.ON_ACC : MainActivity.TXT, true);
            t.setGravity(Gravity.CENTER); t.setPadding(dp(16), dp(8), dp(16), dp(8)); t.setMinHeight(dp(36));
            t.setBackground(Ui.rounded(c, primary ? MainActivity.ACC : MainActivity.SURF2, 18));
            return t;
        }
        /** Full button with a 48 dp target. */
        TextView button(String label, boolean primary, View.OnClickListener l) {
            TextView t = pill(label, primary); t.setTextSize(14); t.setMinHeight(dp(48)); t.setPadding(dp(18), dp(10), dp(18), dp(10));
            t.setBackground(Ui.ripple(Ui.rounded(c, primary ? MainActivity.ACC : MainActivity.SURF2, 24), Theme.RIPPLE));
            t.setClickable(true); t.setContentDescription(label); t.setOnClickListener(l); return t;
        }
    }

    // ================================================================== Dlg: themed bottom sheets (UiSheet) for number, speed, choice and text entry
    static final class Dlg {
        interface IntCb { void on(int v); }
        interface TextCb { void on(String s); }

        static UiSheet.Handle show(final MainActivity a, String title, View body, String neutralLabel, final Runnable neutral, String okLabel, final Runnable ok) {
            int pad = Ui.dp(a, 20);
            LinearLayout content = Ui.vbox(a); content.setPadding(pad, Ui.dp(a, 4), pad, Ui.dp(a, 8));
            content.addView(body, new LinearLayout.LayoutParams(-1, -2));
            LinearLayout bar = Ui.hbox(a); bar.setGravity(Gravity.CENTER_VERTICAL | Gravity.END); bar.setPadding(pad, Ui.dp(a, 6), pad, Ui.dp(a, 8));
            final UiSheet.Handle[] h = new UiSheet.Handle[1];
            if (neutralLabel != null) {
                bar.addView(dlgButton(a, neutralLabel, MainActivity.MUT, new View.OnClickListener() { public void onClick(View v) { if (neutral != null) neutral.run(); if (h[0] != null) h[0].dismiss(); } }));
                bar.addView(new View(a), new LinearLayout.LayoutParams(0, 1, 1f));
            }
            bar.addView(dlgButton(a, okLabel == null && ok == null ? "Close" : "Cancel", MainActivity.MUT, new View.OnClickListener() { public void onClick(View v) { if (h[0] != null) h[0].dismiss(); } }));
            if (okLabel != null) bar.addView(dlgButton(a, okLabel, MainActivity.ACC, new View.OnClickListener() { public void onClick(View v) { if (ok != null) ok.run(); if (h[0] != null) h[0].dismiss(); } }));
            h[0] = UiSheet.show(a, content, title, bar);
            return h[0];
        }
        private static TextView dlgButton(Context c, String label, int color, View.OnClickListener l) {
            TextView b = Ui.tv(c, label, 14, color, true); b.setGravity(Gravity.CENTER); b.setMinHeight(Ui.dp(c, 48)); b.setMinWidth(Ui.dp(c, 64));
            b.setPadding(Ui.dp(c, 14), 0, Ui.dp(c, 14), 0); b.setClickable(true); b.setContentDescription(label); b.setOnClickListener(l);
            b.setBackground(Ui.ripple(null, Theme.RIPPLE)); return b;
        }

        /** One-tap list of options; closes on selection. */
        static void choice(final MainActivity a, String title, String[] labels, int selected, final IntCb cb) {
            LinearLayout list = Ui.vbox(a);
            final UiSheet.Handle[] h = new UiSheet.Handle[1];
            for (int i = 0; i < labels.length; i++) {
                final int idx = i;
                LinearLayout row = Ui.hbox(a); row.setMinimumHeight(Ui.dp(a, 52)); row.setPadding(Ui.dp(a, 4), 0, Ui.dp(a, 4), 0);
                row.addView(Ui.tv(a, labels[i], 15, i == selected ? MainActivity.ACC : MainActivity.TXT, i == selected), Ui.lp(a, 0, -2, 1, 0, 0, 8, 0));
                if (i == selected) row.addView(new UiIconView(a, Ui.CHECK, MainActivity.ACC, null, 28, 18).plain());
                row.setClickable(true); row.setForeground(Ui.ripple(null, Theme.RIPPLE)); row.setContentDescription(labels[i] + (i == selected ? ", selected" : ""));
                row.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { UiHaptic.tap(v); if (h[0] != null) h[0].dismiss(); cb.on(idx); } });
                list.addView(row);
            }
            h[0] = show(a, title, list, null, null, null, null);
        }

        /** Free text or decimal entry. neutralLabel/neutral are optional (for example "Default"). */
        static void text(final MainActivity a, String title, String hint, String initial, int inputType, String neutralLabel, Runnable neutral, final TextCb sink) {
            final EditText e = a.field(hint, initial, false);
            e.setInputType(inputType); e.setSingleLine(true); e.setSelection(e.getText().length());
            show(a, title, e, neutralLabel, neutral, "Save", new Runnable() { public void run() { sink.on(e.getText().toString().trim()); } });
        }

        /** Stepper (minus, field, plus) with a linear slider when the range is at most 1000 wide. */
        static void number(final MainActivity a, String title, int cur, final int min, final int max, final int step, String unit, String zeroNote, final IntCb sink) {
            final int start = Math.max(min, Math.min(max, cur));
            final EditText e = a.field("0", String.valueOf(start), true); e.setGravity(Gravity.CENTER); e.setSelectAllOnFocus(true);
            final LinearLayout box = Ui.vbox(a);
            LinearLayout line = Ui.hbox(a);
            final TextView minus = stepBtn(a, "−", "Decrease"), plus = stepBtn(a, "+", "Increase");
            line.addView(minus, Ui.lp(a, 48, 48, 0, 0, 0, 8, 0));
            line.addView(e, Ui.lp(a, 0, -2, 1, 0, 0, 0, 0));
            line.addView(plus, Ui.lp(a, 48, 48, 0, 8, 0, 0, 0));
            box.addView(line);
            if (unit != null && unit.length() > 0) { TextView u = Ui.tv(a, unit, 12, MainActivity.MUT, false); u.setGravity(Gravity.CENTER); u.setPadding(0, Ui.dp(a, 6), 0, 0); box.addView(u, new LinearLayout.LayoutParams(-1, -2)); }
            final SeekBar sb = (max - min) <= 1000 ? new SeekBar(a) : null;
            final boolean[] busy = new boolean[1];
            if (sb != null) {
                sb.setMax(max - min); sb.setProgress(start - min); tint(sb);
                sb.setPadding(Ui.dp(a, 8), Ui.dp(a, 14), Ui.dp(a, 8), Ui.dp(a, 6));
                sb.setContentDescription(title);
                box.addView(sb, new LinearLayout.LayoutParams(-1, -2));
            }
            if (zeroNote != null) { TextView z = Ui.tv(a, zeroNote, 12, MainActivity.MUT, false); z.setGravity(Gravity.CENTER); z.setPadding(0, Ui.dp(a, 4), 0, 0); box.addView(z, new LinearLayout.LayoutParams(-1, -2)); }
            final Runnable[] fromField = new Runnable[1];
            minus.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { UiHaptic.segment(v); setVal(e, sb, busy, parse(e, start) - step, min, max); } });
            plus.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { UiHaptic.segment(v); setVal(e, sb, busy, parse(e, start) + step, min, max); } });
            if (sb != null) sb.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
                public void onProgressChanged(SeekBar s, int p, boolean user) { if (user && !busy[0]) { busy[0] = true; e.setText(String.valueOf(min + p)); e.setSelection(e.getText().length()); busy[0] = false; } }
                public void onStartTrackingTouch(SeekBar s) { }
                public void onStopTrackingTouch(SeekBar s) { }
            });
            e.addTextChangedListener(new TextWatcher() {
                public void beforeTextChanged(CharSequence s, int a1, int b, int c) { }
                public void onTextChanged(CharSequence s, int a1, int b, int c) { }
                public void afterTextChanged(Editable s) {
                    if (busy[0] || sb == null) return;
                    busy[0] = true; sb.setProgress(Math.max(0, Math.min(max, parse(e, start)) - min)); busy[0] = false;
                } });
            show(a, title, box, null, null, "Save", new Runnable() { public void run() { sink.on(Math.max(min, Math.min(max, parse(e, start)))); } });
        }

        private static int parse(EditText e, int def) { try { return Integer.parseInt(e.getText().toString().trim()); } catch (Exception x) { return def; } }
        private static void setVal(EditText e, SeekBar sb, boolean[] busy, int v, int min, int max) {
            v = Math.max(min, Math.min(max, v));
            busy[0] = true; e.setText(String.valueOf(v)); e.setSelection(e.getText().length()); if (sb != null) sb.setProgress(v - min); busy[0] = false;
        }
        private static TextView stepBtn(Context c, String glyph, String desc) {
            TextView t = Ui.tv(c, glyph, 22, MainActivity.TXT, true); t.setGravity(Gravity.CENTER);
            t.setBackground(Ui.ripple(Ui.rounded(c, MainActivity.SURF2, 24), Theme.RIPPLE)); t.setClickable(true); t.setContentDescription(desc); return t;
        }
        private static void tint(SeekBar sb) {
            sb.setProgressTintList(ColorStateList.valueOf(MainActivity.ACC)); sb.setThumbTintList(ColorStateList.valueOf(MainActivity.ACC));
            sb.setProgressBackgroundTintList(ColorStateList.valueOf(MainActivity.SURF2));
        }

        // ---- speed limits: log-scale slider (10 KB/s to 100000 KB/s), presets, free field in KB/s
        static String speed(int kb) {
            if (kb <= 0) return "Unlimited";
            if (kb >= 1024 && kb % 1024 == 0) return (kb / 1024) + " MB/s";
            if (kb >= 10240) return String.format(java.util.Locale.US, "%.1f MB/s", kb / 1024.0);
            return kb + " KB/s";
        }
        private static int round2(double v) {
            if (v < 100) return (int) Math.round(v);
            double mag = Math.pow(10, Math.floor(Math.log10(v)) - 1);
            return (int) (Math.round(v / mag) * mag);
        }
        private static int posOf(int kb, boolean unl) {
            if (kb <= 0) return unl ? 1000 : 0;
            int p = (int) Math.round((Math.log10(Math.max(10, kb)) - 1) / 4.0 * 999);
            return Math.max(0, Math.min(unl ? 999 : 1000, p));
        }
        private static int kbOf(int pos, boolean unl) {
            if (unl && pos >= 1000) return 0;
            return round2(Math.pow(10, 1 + 4.0 * Math.min(pos, 999) / 999.0));
        }

        /** allowUnlimited true: 0 means unlimited (download/upload). false: minimum 1 (turtle limits). */
        static void speed(final MainActivity a, String title, int cur, final boolean allowUnlimited, final IntCb sink) {
            final int[] presets = allowUnlimited ? new int[]{0, 500, 1024, 2048, 5120, 10240} : new int[]{50, 100, 250, 500, 1024, 2048};
            final int start = allowUnlimited ? Math.max(0, cur) : Math.max(1, cur);
            final TextView big = Ui.tv(a, speed(start), 24, MainActivity.TXT, true); big.setGravity(Gravity.CENTER); big.setPadding(0, 0, 0, Ui.dp(a, 6));
            final SeekBar sb = new SeekBar(a); sb.setMax(1000); sb.setProgress(posOf(start, allowUnlimited)); tint(sb);
            sb.setPadding(Ui.dp(a, 8), Ui.dp(a, 10), Ui.dp(a, 8), Ui.dp(a, 10)); sb.setContentDescription(title);
            final EditText e = a.field("Custom, KB/s", start > 0 ? String.valueOf(start) : "", true); e.setGravity(Gravity.CENTER);
            final boolean[] busy = new boolean[1];
            final LinearLayout box = Ui.vbox(a);
            box.addView(big, new LinearLayout.LayoutParams(-1, -2));
            box.addView(sb, new LinearLayout.LayoutParams(-1, -2));
            final TextView[] chips = new TextView[presets.length];
            LinearLayout r1 = Ui.hbox(a), r2 = Ui.hbox(a);
            for (int i = 0; i < presets.length; i++) {
                final int kb = presets[i];
                TextView ch = Ui.tv(a, speed(kb), 13, MainActivity.TXT, true); ch.setGravity(Gravity.CENTER); ch.setMinHeight(Ui.dp(a, 44));
                ch.setClickable(true); ch.setContentDescription(speed(kb)); chips[i] = ch;
                ch.setOnClickListener(new View.OnClickListener() { public void onClick(View v) {
                    UiHaptic.tap(v); busy[0] = true; sb.setProgress(posOf(kb, allowUnlimited)); e.setText(kb > 0 ? String.valueOf(kb) : ""); busy[0] = false;
                    big.setText(speed(kb)); mark(a, chips, presets, kb); } });
                (i < 3 ? r1 : r2).addView(ch, Ui.lp(a, 0, 44, 1, 3, 3, 3, 3));
            }
            mark(a, chips, presets, start);
            box.addView(r1, new LinearLayout.LayoutParams(-1, -2)); box.addView(r2, new LinearLayout.LayoutParams(-1, -2));
            TextView cl = Ui.tv(a, "Custom", 12, MainActivity.MUT, false); cl.setPadding(Ui.dp(a, 4), Ui.dp(a, 12), 0, Ui.dp(a, 4)); box.addView(cl);
            box.addView(e, new LinearLayout.LayoutParams(-1, -2));
            sb.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
                public void onProgressChanged(SeekBar s, int p, boolean user) {
                    if (!user || busy[0]) return;
                    int kb = kbOf(p, allowUnlimited); busy[0] = true; e.setText(kb > 0 ? String.valueOf(kb) : ""); busy[0] = false;
                    big.setText(speed(kb)); mark(a, chips, presets, kb);
                }
                public void onStartTrackingTouch(SeekBar s) { }
                public void onStopTrackingTouch(SeekBar s) { UiHaptic.tick(s); }
            });
            e.addTextChangedListener(new TextWatcher() {
                public void beforeTextChanged(CharSequence s, int a1, int b, int c) { }
                public void onTextChanged(CharSequence s, int a1, int b, int c) { }
                public void afterTextChanged(Editable s) {
                    if (busy[0]) return;
                    int kb = 0; try { kb = Integer.parseInt(s.toString().trim()); } catch (Exception x) { }
                    if (!allowUnlimited) kb = Math.max(1, kb);
                    busy[0] = true; sb.setProgress(posOf(kb, allowUnlimited)); busy[0] = false;
                    big.setText(speed(kb)); mark(a, chips, presets, kb);
                } });
            show(a, title, box, null, null, "Save", new Runnable() { public void run() {
                int kb = 0; try { kb = Integer.parseInt(e.getText().toString().trim()); } catch (Exception x) { }
                sink.on(allowUnlimited ? Math.max(0, kb) : Math.max(1, kb)); } });
        }
        private static void mark(Context c, TextView[] chips, int[] presets, int kb) {
            for (int i = 0; i < chips.length; i++) {
                boolean on = presets[i] == kb;
                chips[i].setTextColor(on ? Theme.ON_ACC : MainActivity.TXT);
                chips[i].setBackground(Ui.rounded(c, on ? MainActivity.ACC : MainActivity.SURF2, 12));
            }
        }
    }
}
