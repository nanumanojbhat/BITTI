// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.Manifest;
import android.content.Context;
import android.content.pm.PackageManager;
import android.os.Build;
import android.os.PowerManager;
import android.view.Gravity;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

/**
 * First-run card (R5): one full-screen overlay with three rows (Downloads access, Notifications, Keep running), each with one
 * sentence of why and a button that turns into a green tick once done. "Not now" / "Done" closes it and it never returns
 * (bitti_ui.onboarded = true). The existing banners stay as the later reminder. Permission state is re-read in onResume because
 * the grants happen in system screens.
 */
final class HomeOnboard {
    private HomeOnboard() {}

    private static View overlay;
    private static LinearLayout rowsBox;
    private static TextView closeBtn;


    // ---- state of the three steps
    private static boolean filesDone() { return Prefs.hasAllFiles(); }
    private static boolean notifNeeded() { return Build.VERSION.SDK_INT >= 33; }
    private static boolean notifDone(MainActivity a) { return !notifNeeded() || a.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) == PackageManager.PERMISSION_GRANTED; }
    private static boolean liveNeeded() { return Build.VERSION.SDK_INT >= 36; }
    private static boolean liveDone(MainActivity a) {
        if (!liveNeeded()) return true;
        try { return ((android.app.NotificationManager) a.getSystemService(Context.NOTIFICATION_SERVICE)).canPostPromotedNotifications(); } catch (Throwable t) { return false; }
    }
    private static boolean installDone(MainActivity a) { try { return Build.VERSION.SDK_INT < 26 || a.getPackageManager().canRequestPackageInstalls(); } catch (Throwable t) { return false; } }
    private static void openSettings(MainActivity a, String action, boolean withPackage) {
        try {
            android.content.Intent i = new android.content.Intent(action); if (withPackage) i.setData(android.net.Uri.parse("package:" + a.getPackageName()));
            i.putExtra(android.provider.Settings.EXTRA_APP_PACKAGE, a.getPackageName()); a.startActivity(i);
        } catch (Throwable t) {
            try { a.startActivity(new android.content.Intent(android.provider.Settings.ACTION_APP_NOTIFICATION_SETTINGS).putExtra(android.provider.Settings.EXTRA_APP_PACKAGE, a.getPackageName())); } catch (Throwable ignored) { }
        }
    }
    private static boolean batteryDone(MainActivity a) {
        try { PowerManager pm = (PowerManager) a.getSystemService(Context.POWER_SERVICE); return pm != null && pm.isIgnoringBatteryOptimizations(a.getPackageName()); }
        catch (Throwable t) { return false; }
    }

    /** True while the overlay is on screen (MainActivity consumes back to close it). */
    static boolean visible() { return overlay != null && overlay.getParent() != null; }

    /**
     * Shows the card when the user has not been through it. Returns true when it was shown.
     * Replaces the bare notification request that used to run in onCreate.
     */
    static boolean maybeShow(final MainActivity a, FrameLayout root) {
        overlay = null; rowsBox = null; closeBtn = null;   // drop anything left from a destroyed activity
        if (Prefs.onboarded(a)) return false;
        if (filesDone() && notifDone(a) && batteryDone(a) && liveDone(a) && installDone(a)) { Prefs.setOnboarded(a, true); return false; }
        overlay = build(a);
        root.addView(overlay, new FrameLayout.LayoutParams(-1, -1));
        overlay.setAlpha(0f);
        overlay.animate().alpha(1f).setInterpolator(UiMotion.EMPH_DECEL).setDuration(UiMotion.dur(a, 260)).start();
        refresh(a);
        return true;
    }

    /** Re-reads the permission state (call from MainActivity.onResume and after a permission result). */
    static void onResume(MainActivity a) { if (visible()) refresh(a); }

    /** Closes the card for good. */
    static void dismiss(final MainActivity a) {
        Prefs.setOnboarded(a, true);
        final View v = overlay; overlay = null; rowsBox = null; closeBtn = null;
        if (v == null) return;
        long dur = UiMotion.dur(a, 200);
        final Runnable gone = new Runnable() { public void run() { if (v.getParent() instanceof FrameLayout) ((FrameLayout) v.getParent()).removeView(v); a.onboardClosed(); } };
        if (dur == 0) gone.run(); else v.animate().alpha(0f).translationY(Ui.dp(a, 24)).setInterpolator(UiMotion.EMPH_ACCEL).setDuration(dur).withEndAction(gone).start();
    }

    private static View build(final MainActivity a) {
        FrameLayout box = new FrameLayout(a); box.setBackgroundColor(MainActivity.BG); box.setClickable(true);
        ScrollView sv = new ScrollView(a); sv.setFillViewport(true); sv.setOverScrollMode(View.OVER_SCROLL_NEVER);
        LinearLayout col = Ui.vbox(a); col.setPadding(Ui.dp(a, 24), Ui.dp(a, 32), Ui.dp(a, 24), Ui.dp(a, 24));
        FrameLayout.LayoutParams cp = new FrameLayout.LayoutParams(Math.min(Ui.dp(a, 520), a.getResources().getDisplayMetrics().widthPixels), -2);
        cp.gravity = Gravity.CENTER_HORIZONTAL;
        UiIconView logo = new UiIconView(a, Ui.LOGO, 0, "BITTI", 56, 44).plain();
        col.addView(logo, Ui.lp(a, -2, -2, 0, 0, 0, 0, 16));
        TextView title = Ui.tv(a, "Set up BITTI", 28, MainActivity.TXT, true); title.setAccessibilityHeading(true);
        col.addView(title, Ui.lp(a, -1, -2, 0, 0, 0, 0, 8));
        col.addView(Ui.tv(a, "A few quick steps, once, so downloads save properly, keep running, show live progress and can update. You can change all of this later in Settings.", 14, MainActivity.MUT, false), Ui.lp(a, -1, -2, 0, 0, 0, 0, 24));
        rowsBox = Ui.vbox(a);
        col.addView(rowsBox, new LinearLayout.LayoutParams(-1, -2));
        View spacer = new View(a); col.addView(spacer, new LinearLayout.LayoutParams(1, 0, 1));
        closeBtn = Ui.tv(a, "Not now", 15, MainActivity.TXT, true); closeBtn.setGravity(Gravity.CENTER); closeBtn.setMinHeight(Ui.dp(a, 56));
        closeBtn.setClickable(true); closeBtn.setContentDescription("Not now");
        closeBtn.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { dismiss(a); } });
        col.addView(closeBtn, Ui.lp(a, -1, -2, 0, 0, 24, 0, 0));
        sv.addView(col, cp);
        box.addView(sv, new FrameLayout.LayoutParams(-1, -1));
        return box;
    }

    private static void refresh(final MainActivity a) {
        if (rowsBox == null) return;
        rowsBox.removeAllViews();
        boolean f = filesDone(), n = notifDone(a), b = batteryDone(a), lv = liveDone(a), ins = installDone(a);
        rowsBox.addView(step(a, Ui.FOLDER, "Downloads access", "Lets BITTI save into your Downloads folder. Android calls it All files access.", f, "Allow",
            new View.OnClickListener() { public void onClick(View v) { a.openAllFiles(); } }));
        if (notifNeeded()) rowsBox.addView(step(a, Ui.BOLT, "Notifications", "Shows progress while you download and tells you when a torrent finishes.", n, "Allow",
            new View.OnClickListener() { public void onClick(View v) { a.requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, MainActivity.REQ_NOTIF); } }));
        rowsBox.addView(step(a, Ui.BATTERY, "Keep running", "Stops Android from freezing BITTI while you use other apps, so long downloads finish.", b, "Allow",
            new View.OnClickListener() { public void onClick(View v) { a.openBattery(); } }));
        if (liveNeeded()) rowsBox.addView(step(a, Ui.BOLT, "Live notification", "Shows download progress live in the status bar chip and on the lock screen (Android 16 Live Updates).", lv, "Allow",
            new View.OnClickListener() { public void onClick(View v) { openSettings(a, "android.settings.MANAGE_APP_PROMOTED_NOTIFICATIONS", true); } }));
        if (Build.VERSION.SDK_INT >= 26) rowsBox.addView(step(a, Ui.FOLDER, "Install updates", "Lets BITTI hand a verified new version to the Android installer when you choose to update.", ins, "Allow",
            new View.OnClickListener() { public void onClick(View v) { openSettings(a, android.provider.Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, true); } }));
        boolean all = f && n && b && lv && ins;
        closeBtn.setText(all ? "Done" : "Not now"); closeBtn.setContentDescription(all ? "Done" : "Not now");
        if (all) { closeBtn.setTextColor(Theme.ON_ACC); closeBtn.setBackground(Ui.ripple(Ui.rounded(a, MainActivity.ACC, 16), Theme.RIPPLE)); }
        else { closeBtn.setTextColor(MainActivity.MUT); closeBtn.setBackground(Ui.ripple(null, Theme.RIPPLE)); }
    }

    private static View step(MainActivity a, int icon, String title, String why, boolean done, String action, View.OnClickListener l) {
        LinearLayout r = Ui.hbox(a); r.setPadding(Ui.dp(a, 14), Ui.dp(a, 14), Ui.dp(a, 10), Ui.dp(a, 14)); r.setMinimumHeight(Ui.dp(a, 72));
        r.setBackground(Ui.rounded(a, MainActivity.SURF, 16));
        r.addView(new UiIconView(a, icon, done ? MainActivity.GRN : MainActivity.ACC, null, 44, 22).decor(Ui.alpha(done ? MainActivity.GRN : MainActivity.ACC, 0x26)), Ui.lp(a, 44, 44, 0, 0, 0, 14, 0));
        LinearLayout t = Ui.vbox(a);
        t.addView(Ui.tv(a, title, 16, MainActivity.TXT, true));
        TextView w = Ui.tv(a, why, 12.5f, MainActivity.MUT, false); w.setPadding(0, Ui.dp(a, 2), 0, 0); t.addView(w);
        r.addView(t, Ui.lp(a, 0, -2, 1, 0, 0, 10, 0));
        if (done) {
            r.addView(new UiIconView(a, Ui.CHECK, MainActivity.GRN, title + " is set", 40, 24).plain());
            r.setContentDescription(title + ", done. " + why);
        } else {
            TextView b = Ui.tv(a, action, 14, Theme.ON_ACC, true); b.setGravity(Gravity.CENTER); b.setMinHeight(Ui.dp(a, 48)); b.setMinWidth(Ui.dp(a, 72)); b.setPadding(Ui.dp(a, 16), 0, Ui.dp(a, 16), 0);
            b.setBackground(Ui.ripple(Ui.rounded(a, MainActivity.ACC, 14), Theme.RIPPLE)); b.setClickable(true); b.setContentDescription(action + " " + title);
            b.setOnClickListener(l);
            r.addView(b);
        }
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2); lp.bottomMargin = Ui.dp(a, 10); r.setLayoutParams(lp);
        return r;
    }
}
