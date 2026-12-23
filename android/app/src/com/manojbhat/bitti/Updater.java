// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.DownloadManager;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.DialogInterface;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.widget.EditText;
import android.widget.Toast;

import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.security.MessageDigest;

/** Checks an HTTPS JSON manifest for a newer BITTI, downloads the APK, verifies SHA-256 and hands it to the system installer.
 *  Manifest: {"version":"1.2.0","notes":"...","android":{"url":"https://...apk","sha256":"64 hex"}} */
final class Updater {
    private static final String PREFS = "bitti_update";
    private static final String DEFAULT_URL = "https://github.com/nanumanojbhat/BITTI/releases/latest/download/update.json";
    private static final String KEY_URL = "manifest_url";
    private static final Handler UI = new Handler(Looper.getMainLooper());

    private Updater() { }

    static String manifestUrl(Context c) { return c.getSharedPreferences(PREFS, 0).getString(KEY_URL, DEFAULT_URL); }

    static void setManifestUrl(Context c, String u) { c.getSharedPreferences(PREFS, 0).edit().putString(KEY_URL, u == null || u.trim().length() == 0 ? DEFAULT_URL : u.trim()).apply(); }

    /** Row action: asks for the update source if none is set, otherwise checks. */
    static void run(final Activity a) {
        if (manifestUrl(a).length() == 0) { askSource(a, true); return; }
        check(a);
    }

    static void askSource(final Activity a, final boolean thenCheck) {
        final EditText e = new EditText(a);
        e.setSingleLine(true); e.setHint("https://…/update.json"); e.setText(manifestUrl(a));
        new AlertDialog.Builder(a).setTitle("Update source").setMessage("HTTPS address of the update manifest (update.json) published with each release.")
            .setView(e).setNegativeButton("Cancel", null)
            .setPositiveButton("Save", new DialogInterface.OnClickListener() {
                public void onClick(DialogInterface d, int w) {
                    String u = e.getText().toString().trim();
                    if (u.length() > 0 && !u.startsWith("https://")) { Toast.makeText(a, "Must start with https://", Toast.LENGTH_LONG).show(); return; }
                    setManifestUrl(a, u); if (thenCheck && u.length() > 0) check(a);
                }
            }).show();
    }

    static boolean auto(Context c) { return c.getSharedPreferences(PREFS, 0).getBoolean("auto", true); }

    static void setAuto(Context c, boolean on) { c.getSharedPreferences(PREFS, 0).edit().putBoolean("auto", on).apply(); }

    /** Quiet look, at most once a day: only speaks up when there is a newer version. */
    static void daily(Activity a) {
        SharedPreferences p = a.getSharedPreferences(PREFS, 0); long day = System.currentTimeMillis() / 86400000L;
        if (!auto(a) || p.getLong("day", 0) == day) return;
        p.edit().putLong("day", day).apply(); check(a, true);
    }

    static void check(final Activity a) { check(a, false); }

    private static void check(final Activity a, final boolean quiet) {
        final String url = manifestUrl(a);
        if (!quiet) Toast.makeText(a, "Checking for updates…", Toast.LENGTH_SHORT).show();
        new Thread(new Runnable() { public void run() {
            String json = null, err = null;
            try { json = fetch(url); } catch (Throwable t) { err = t.getClass().getSimpleName() + (t.getMessage() == null ? "" : ": " + t.getMessage()); }
            final String fj = json, fe = err;
            UI.post(new Runnable() { public void run() { if (!a.isFinishing()) onManifest(a, fj, fe, quiet); } });
        } }, "bitti-update-check").start();
    }

    private static String fetch(String u) throws Exception {
        HttpURLConnection h = (HttpURLConnection) new URL(u).openConnection();
        h.setConnectTimeout(10000); h.setReadTimeout(15000); h.setInstanceFollowRedirects(true);
        try {
            if (h.getResponseCode() != 200) throw new Exception("HTTP " + h.getResponseCode());
            InputStream in = h.getInputStream(); java.io.ByteArrayOutputStream o = new java.io.ByteArrayOutputStream(); byte[] b = new byte[4096]; int n;
            while ((n = in.read(b)) > 0) { o.write(b, 0, n); if (o.size() > 65536) throw new Exception("manifest too large"); }
            return o.toString("UTF-8");
        } finally { h.disconnect(); }
    }

    private static void onManifest(final Activity a, String json, String err, boolean quiet) {
        try {
            if (quiet && (json == null || !newer(new org.json.JSONObject(json).optString("version", ""), HomeSettings.versionName(a)))) return;
            if (json == null) { info(a, "Update check failed", err == null ? "No answer." : err); return; }
            org.json.JSONObject o = new org.json.JSONObject(json);
            String ver = o.optString("version", ""); org.json.JSONObject and = o.optJSONObject("android");
            if (ver.length() == 0 || and == null) { info(a, "Update check failed", "The manifest has no Android entry."); return; }
            final String apk = and.optString("url", ""), sha = and.optString("sha256", "").toLowerCase();
            if (!apk.startsWith("https://") || sha.length() != 64) { info(a, "Update check failed", "The manifest entry is incomplete (needs an https url and a 64-character sha256)."); return; }
            String cur = HomeSettings.versionName(a);
            if (!newer(ver, cur)) { info(a, "BITTI is up to date", "Installed " + cur + ", latest " + ver + "."); return; }
            final String notes = o.optString("notes", "");
            new AlertDialog.Builder(a).setTitle("Update " + ver + " available").setMessage("Installed " + cur + (notes.length() > 0 ? "\n\n" + notes : ""))
                .setNegativeButton("Later", null)
                .setPositiveButton("Download", new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) { download(a, apk, sha); } }).show();
        } catch (Throwable t) { if (!quiet) info(a, "Update check failed", "Unreadable manifest: " + t.getMessage()); }
    }

    static boolean newer(String a, String b) {
        int[] x = parts(a), y = parts(b);
        for (int i = 0; i < 3; i++) { if (x[i] != y[i]) return x[i] > y[i]; }
        return false;
    }

    private static int[] parts(String v) {
        int[] r = new int[3]; int idx = 0, cur = 0; boolean any = false;
        for (int i = 0; i < v.length() && idx < 3; i++) {
            char ch = v.charAt(i);
            if (ch >= '0' && ch <= '9') { cur = cur * 10 + (ch - '0'); any = true; }
            else if (ch == '.') { r[idx++] = cur; cur = 0; any = false; }
            else break;
        }
        if (any && idx < 3) r[idx] = cur;
        return r;
    }

    private static void download(final Activity a, String url, final String sha) {
        try {
            if (Build.VERSION.SDK_INT >= 26 && !a.getPackageManager().canRequestPackageInstalls()) {
                Toast.makeText(a, "Allow BITTI to install updates, then tap Check again", Toast.LENGTH_LONG).show();
                a.startActivity(new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:" + a.getPackageName())));
                return;
            }
            final DownloadManager dm = (DownloadManager) a.getSystemService(Context.DOWNLOAD_SERVICE);
            DownloadManager.Request rq = new DownloadManager.Request(Uri.parse(url));
            rq.setTitle("BITTI update"); rq.setNotificationVisibility(DownloadManager.Request.VISIBILITY_VISIBLE_NOTIFY_COMPLETED);
            rq.setMimeType("application/vnd.android.package-archive");
            final long id = dm.enqueue(rq);
            final Context app = a.getApplicationContext();
            BroadcastReceiver br = new BroadcastReceiver() {
                public void onReceive(Context c, Intent i) {
                    if (id != i.getLongExtra(DownloadManager.EXTRA_DOWNLOAD_ID, -1)) return;
                    try { c.unregisterReceiver(this); } catch (Throwable ignored) { }
                    verifyAndInstall(c, dm, id, sha);
                }
            };
            if (Build.VERSION.SDK_INT >= 33) app.registerReceiver(br, new IntentFilter(DownloadManager.ACTION_DOWNLOAD_COMPLETE), Context.RECEIVER_EXPORTED);
            else app.registerReceiver(br, new IntentFilter(DownloadManager.ACTION_DOWNLOAD_COMPLETE));
            Toast.makeText(a, "Downloading update…", Toast.LENGTH_SHORT).show();
        } catch (Throwable t) { info(a, "Download failed", String.valueOf(t.getMessage())); }
    }

    private static void verifyAndInstall(Context c, DownloadManager dm, long id, String sha) {
        try {
            Uri u = dm.getUriForDownloadedFile(id);
            if (u == null) { Toast.makeText(c, "Update download failed", Toast.LENGTH_LONG).show(); return; }
            MessageDigest md = MessageDigest.getInstance("SHA-256");
            InputStream in = c.getContentResolver().openInputStream(u); byte[] b = new byte[65536]; int n;
            while ((n = in.read(b)) > 0) md.update(b, 0, n);
            in.close();
            StringBuilder sb = new StringBuilder(); for (byte x : md.digest()) sb.append(String.format("%02x", x));
            if (!sb.toString().equals(sha)) { dm.remove(id); Toast.makeText(c, "Update rejected: checksum mismatch. File deleted.", Toast.LENGTH_LONG).show(); return; }
            Intent i = new Intent(Intent.ACTION_VIEW).setDataAndType(u, "application/vnd.android.package-archive").addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_ACTIVITY_NEW_TASK);
            c.startActivity(i);
        } catch (Throwable t) { Toast.makeText(c, "Update failed: " + t.getMessage(), Toast.LENGTH_LONG).show(); }
    }

    private static void info(final Activity a, String title, String msg) {
        new AlertDialog.Builder(a).setTitle(title).setMessage(msg)
            .setNeutralButton("Update source", new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) { askSource(a, true); }})
            .setPositiveButton("OK", null).show();
    }
}
