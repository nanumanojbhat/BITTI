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
        if (!auto(a) || Prefs.offline(a) || p.getLong("day", 0) == day) return;
        p.edit().putLong("day", day).apply(); check(a, true);
    }

    static void check(final Activity a) { check(a, false); }

    private static void check(final Activity a, final boolean quiet) {
        final String url = manifestUrl(a);
        if (!quiet) Toast.makeText(a, "Checking for updates…", Toast.LENGTH_SHORT).show();
        new Thread(new Runnable() { public void run() {
            String json = null, err = null;
            try { json = fetch(a, url); } catch (Throwable t) { err = t.getClass().getSimpleName() + (t.getMessage() == null ? "" : ": " + t.getMessage()); }
            final String fj = json, fe = err;
            UI.post(new Runnable() { public void run() { if (!a.isFinishing()) onManifest(a, fj, fe, quiet); } });
        } }, "bitti-update-check").start();
    }

    /** Same route as the torrents: through the VPN when the VPN lock is on, through the proxy when one is set, and not at all in offline mode. */
    static HttpURLConnection open(final Context c, String u) throws Exception {
        if (Prefs.offline(c)) throw new Exception("Offline mode is on");
        java.net.Proxy px = java.net.Proxy.NO_PROXY; int t = Prefs.proxyType(c);
        if (t > 0) {
            px = new java.net.Proxy(t == 1 ? java.net.Proxy.Type.SOCKS : java.net.Proxy.Type.HTTP, t == 1 ? java.net.InetSocketAddress.createUnresolved(Prefs.proxyHost(c), Prefs.proxyPort(c)) : new java.net.InetSocketAddress(Prefs.proxyHost(c), Prefs.proxyPort(c)));
            final Context app = c.getApplicationContext();
            java.net.Authenticator.setDefault(new java.net.Authenticator() { protected java.net.PasswordAuthentication getPasswordAuthentication() {   // only ever answers the proxy itself
                return Prefs.proxyUser(app).length() > 0 && Prefs.proxyHost(app).equalsIgnoreCase(getRequestingHost()) && Prefs.proxyPort(app) == getRequestingPort() ? new java.net.PasswordAuthentication(Prefs.proxyUser(app), Prefs.proxyPass(app).toCharArray()) : null; } });
        }
        if (Prefs.vpnBind(c)) {
            android.net.Network n = BittiService.vpnNetwork(c); if (n == null) throw new Exception("The VPN is not connected");
            return (HttpURLConnection) (t > 0 ? n.openConnection(new URL(u), px) : n.openConnection(new URL(u)));
        }
        return (HttpURLConnection) (t > 0 ? new URL(u).openConnection(px) : new URL(u).openConnection());
    }

    private static String fetch(Context c, String u) throws Exception {
        HttpURLConnection h = open(c, u);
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
            final String apk = and.optString("url", ""), sha = and.optString("sha256", "").toLowerCase(java.util.Locale.ROOT);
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
            if (Prefs.offline(a)) { info(a, "Download failed", "Offline mode is on"); return; }
            if (Prefs.vpnBind(a) || Prefs.proxyType(a) > 0) { downloadSelf(a, url, sha); return; }   // the system's download manager knows neither the VPN lock nor the proxy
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

    private static void downloadSelf(final Activity a, final String url, final String sha) {
        Toast.makeText(a, "Downloading update…", Toast.LENGTH_SHORT).show(); final Context app = a.getApplicationContext();
        new Thread(new Runnable() { public void run() {
            java.io.File f = new java.io.File(app.getCacheDir(), "update.apk"); String err = null;
            try {
                HttpURLConnection h = open(app, url); h.setConnectTimeout(15000); h.setReadTimeout(30000); MessageDigest md = MessageDigest.getInstance("SHA-256"); long got = 0;
                try {
                    if (h.getResponseCode() != 200) throw new Exception("HTTP " + h.getResponseCode());
                    InputStream in = h.getInputStream(); java.io.FileOutputStream o = new java.io.FileOutputStream(f); byte[] b = new byte[65536]; int n;
                    try { while ((n = in.read(b)) > 0) { o.write(b, 0, n); md.update(b, 0, n); if ((got += n) > (64L << 20)) throw new Exception("file too large"); } } finally { o.close(); }
                } finally { h.disconnect(); }
                StringBuilder sb = new StringBuilder(); for (byte x : md.digest()) sb.append(String.format("%02x", x));
                if (!sb.toString().equals(sha)) throw new Exception("checksum mismatch, file deleted");
                installSession(app, f);
            } catch (Throwable t) { err = String.valueOf(t.getMessage()); }
            f.delete(); final String e = err;
            if (e != null) UI.post(new Runnable() { public void run() { Toast.makeText(app, "Update failed: " + e, Toast.LENGTH_LONG).show(); } });
        } }, "bitti-update-get").start();
    }
    /** Hands the verified file to Android's installer, which asks the person before it changes anything. */
    private static void installSession(final Context app, java.io.File f) throws Exception {
        android.content.pm.PackageInstaller pi = app.getPackageManager().getPackageInstaller(); final String act = "com.manojbhat.bitti.UPDATE_RESULT";
        android.content.pm.PackageInstaller.SessionParams sp = new android.content.pm.PackageInstaller.SessionParams(android.content.pm.PackageInstaller.SessionParams.MODE_FULL_INSTALL); sp.setAppPackageName(app.getPackageName());
        BroadcastReceiver br = new BroadcastReceiver() { public void onReceive(Context c, Intent i) {
            int st = i.getIntExtra(android.content.pm.PackageInstaller.EXTRA_STATUS, -999); Intent ask = i.getParcelableExtra(Intent.EXTRA_INTENT);
            if (st == android.content.pm.PackageInstaller.STATUS_PENDING_USER_ACTION && ask != null) { c.startActivity(ask.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)); return; }
            try { app.unregisterReceiver(this); } catch (Throwable ignored) { }
            if (st > 0) Toast.makeText(c, "Update was not installed", Toast.LENGTH_LONG).show();
        } };
        if (Build.VERSION.SDK_INT >= 33) app.registerReceiver(br, new IntentFilter(act), Context.RECEIVER_NOT_EXPORTED); else app.registerReceiver(br, new IntentFilter(act));
        int id = pi.createSession(sp); android.content.pm.PackageInstaller.Session s = pi.openSession(id);
        try {
            java.io.OutputStream o = s.openWrite("bitti.apk", 0, f.length()); InputStream in = new java.io.FileInputStream(f); byte[] b = new byte[65536]; int n;
            try { while ((n = in.read(b)) > 0) o.write(b, 0, n); s.fsync(o); } finally { in.close(); o.close(); }
            s.commit(android.app.PendingIntent.getBroadcast(app, id, new Intent(act).setPackage(app.getPackageName()), android.app.PendingIntent.FLAG_UPDATE_CURRENT | (Build.VERSION.SDK_INT >= 31 ? android.app.PendingIntent.FLAG_MUTABLE : 0)).getIntentSender());
        } finally { s.close(); }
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
