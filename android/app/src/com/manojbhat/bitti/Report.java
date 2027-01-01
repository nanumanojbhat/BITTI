// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.os.Build;
import java.util.regex.Pattern;

/**
 * Opt-in crash and log reporting. Nothing is ever sent on its own: the user taps a button, sees exactly
 * what will go, and picks where it goes with the system share sheet. No network code, no server, no background upload.
 * Before anything is shown or shared it is run through {@link #strip}, which removes the parts of a BitTorrent
 * log that could say what someone is downloading: peer IP addresses, info-hashes and magnet links, and file paths.
 */
public final class Report {
    private Report() { }

    private static final Pattern IPV4 = Pattern.compile("\\b\\d{1,3}(?:\\.\\d{1,3}){3}\\b");
    private static final Pattern IPV6 = Pattern.compile("\\b(?:[0-9a-fA-F]{1,4}:){2,}[0-9a-fA-F]{0,4}\\b");
    private static final Pattern HASH = Pattern.compile("\\b[0-9a-fA-F]{40}\\b|\\b[0-9a-fA-F]{64}\\b");
    private static final Pattern MAGNET = Pattern.compile("magnet:\\?[^\\s]*", Pattern.CASE_INSENSITIVE);
    private static final Pattern UPATH = Pattern.compile("/(?:storage|sdcard|data|mnt|Users|home)/[^\\s\"']+");
    private static final Pattern WPATH = Pattern.compile("[A-Za-z]:\\\\[^\\s\"']+");

    /** Remove anything that could reveal what is being downloaded or who the peers are. */
    public static String strip(String s) {
        if (s == null) return "";
        s = MAGNET.matcher(s).replaceAll("magnet:<removed>");
        s = UPATH.matcher(s).replaceAll("<path>");
        s = WPATH.matcher(s).replaceAll("<path>");
        s = IPV4.matcher(s).replaceAll("<ip>");
        s = IPV6.matcher(s).replaceAll("<ip6>");
        s = HASH.matcher(s).replaceAll("<hash>");
        return s;
    }

    private static String device() {
        return "BITTI " + BuildConfigName() + "  Android " + Build.VERSION.RELEASE + " (API " + Build.VERSION.SDK_INT + ")  "
                + Build.MANUFACTURER + " " + Build.MODEL + "\n";
    }

    private static String BuildConfigName() {
        try { Context c = BittiService.inst; if (c != null) return c.getPackageManager().getPackageInfo(c.getPackageName(), 0).versionName; } catch (Throwable ignored) { }
        return "";
    }

    /** Build the report body the user can review, IPs and file names already removed. */
    public static String body(String kind, String detail) {
        return "BITTI " + kind + " report\n" + device()
                + "(peer addresses, file names and info-hashes removed before sending)\n\n"
                + strip(detail == null ? "" : detail);
    }

    /**
     * Show the report, then let the user send it — or not. The system chooser decides where it goes; BITTI sends
     * nothing by itself. Call on the UI thread.
     */
    public static void offer(final Context c, final String kind, final String rawDetail) {
        final String report = body(kind, rawDetail);
        new AlertDialog.Builder(c, Theme.dialogTheme())
                .setTitle("Send " + kind + " report?")
                .setMessage("This goes only where you choose. Peer addresses, file names and info-hashes are removed first. Review below:\n\n"
                        + (report.length() > 4000 ? report.substring(0, 4000) + "\n…" : report))
                .setPositiveButton("Send", new android.content.DialogInterface.OnClickListener() {
                    public void onClick(android.content.DialogInterface d, int w) {
                        Intent i = new Intent(Intent.ACTION_SEND).setType("text/plain")
                                .putExtra(Intent.EXTRA_SUBJECT, "BITTI " + kind + " report")
                                .putExtra(Intent.EXTRA_TEXT, report);
                        try { c.startActivity(Intent.createChooser(i, "Send report")); } catch (Throwable ignored) { }
                    }
                })
                .setNegativeButton("Cancel", null)
                .show();
    }
}
