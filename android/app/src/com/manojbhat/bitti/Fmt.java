// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import java.util.Locale;

final class Fmt {
    static String size(double b) {
        if (b < 0) b = 0;
        String[] u = {"B", "KB", "MB", "GB", "TB"}; int i = 0;
        while (b >= 1024 && i < u.length - 1) { b /= 1024; i++; }
        if (i == 0) return (long) b + " B";
        return String.format(Locale.US, b >= 100 ? "%.0f %s" : b >= 10 ? "%.1f %s" : "%.2f %s", b, u[i]);
    }
    static String speed(double b) { return size(b) + "/s"; }
    static String eta(long s) {
        if (s < 0 || s > 86400L * 99) return "";
        if (s < 60) return s + "s";
        if (s < 3600) return (s / 60) + "m " + (s % 60) + "s";
        if (s < 86400) return (s / 3600) + "h " + ((s % 3600) / 60) + "m";
        return (s / 86400) + "d " + ((s % 86400) / 3600) + "h";
    }
    static String state(String s) {
        if (s == null) return "";
        switch (s) {
            case "downloading": return "Downloading";
            case "seeding": return "Seeding";
            case "paused": return "Paused";
            case "queued": return "Queued";
            case "checking": return "Checking files";
            case "metadata": return "Fetching metadata";
            case "error": return "Error";
            case "finished": return "Finished";
            default: return s.length() == 0 ? "" : Character.toUpperCase(s.charAt(0)) + s.substring(1);
        }
    }

    // ---- additions used by the redesigned UI
    /** Size without a space, "1.2 GB" style kept compact for tight rows ("0.0 KB/2.8 GB" pairs). */
    static String sizeCompact(double b) {
        if (b < 0) b = 0;
        String[] u = {"B", "KB", "MB", "GB", "TB"}; int i = 0;
        while (b >= 1024 && i < u.length - 1) { b /= 1024; i++; }
        if (i == 0) return (long) b + " B";
        return String.format(Locale.US, b >= 100 ? "%.0f %s" : b >= 10 ? "%.1f %s" : "%.2f %s", b, u[i]);
    }
    static String pct(double p) {
        if (p < 0) p = 0; if (p > 1) p = 1;
        if (p >= 0.9995) return "100%";
        return String.format(Locale.US, p >= 0.1 ? "%.1f%%" : "%.2f%%", p * 100);
    }
    static String ratio(double r) { return String.format(Locale.US, "%.2f", r < 0 ? 0 : r); }
    static String count(int n) {
        if (n < 10000) return String.valueOf(n);
        if (n < 1000000) return String.format(Locale.US, n < 100000 ? "%.1fk" : "%.0fk", n / 1000.0);
        return String.format(Locale.US, "%.1fM", n / 1000000.0);
    }
    /** "S 12 (230)": connected seeds and, when the tracker scrape is known, the swarm total. */
    static String seeds(int connected, int swarm) { return swarm >= 0 ? "S " + count(connected) + " (" + count(swarm) + ")" : "S " + count(connected); }
    static String leechers(int connected, int swarm) { return swarm >= 0 ? "L " + count(connected) + " (" + count(swarm) + ")" : "L " + count(connected); }
    static String ago(long unix) {
        if (unix <= 0) return "";
        long s = System.currentTimeMillis() / 1000 - unix;
        if (s < 60) return "just now";
        if (s < 3600) return (s / 60) + " min ago";
        if (s < 86400) return (s / 3600) + " h ago";
        return (s / 86400) + " d ago";
    }
    static String shortName(String s, int n) { return s == null ? "" : s.length() <= n ? s : s.substring(0, Math.max(1, n - 1)) + "…"; }

    // ---- spoken forms for TalkBack (R8): words instead of symbols, singular and plural handled
    private static String num(double v) {
        if (v >= 100) return String.valueOf(Math.round(v));
        if (v >= 10) return String.format(Locale.US, "%.0f", v);
        String t = String.format(Locale.US, "%.1f", v);
        return t.endsWith(".0") ? t.substring(0, t.length() - 2) : t;
    }
    /** "3.2 megabytes"; bytes under 1 KB are spoken as bytes. */
    static String sayBytes(double b) {
        if (b < 0) b = 0;
        String[] u = {"byte", "kilobyte", "megabyte", "gigabyte", "terabyte"}; int i = 0;
        while (b >= 1024 && i < u.length - 1) { b /= 1024; i++; }
        String n = i == 0 ? String.valueOf((long) b) : num(b);
        return n + " " + u[i] + (n.equals("1") ? "" : "s");
    }
    static String saySpeed(double bps) { return sayBytes(bps) + " per second"; }
    static String sayPct(double p) {
        if (p < 0) p = 0; if (p > 1) p = 1;
        return Math.round(p * 100) + " percent";
    }
    /** "45 seconds left", "12 minutes left", "2 hours 5 minutes left"; empty when unknown. */
    static String sayEta(long s) {
        if (s < 0 || s > 86400L * 99) return "";
        if (s < 60) return plural(s, "second") + " left";
        if (s < 3600) return plural(s / 60, "minute") + " left";
        if (s < 86400) { long h = s / 3600, m = (s % 3600) / 60; return plural(h, "hour") + (m > 0 ? " " + plural(m, "minute") : "") + " left"; }
        long dd = s / 86400, h = (s % 86400) / 3600; return plural(dd, "day") + (h > 0 ? " " + plural(h, "hour") : "") + " left";
    }
    static String plural(long n, String w) { return n + " " + w + (n == 1 ? "" : "s"); }
    /** Lower-case state for a spoken sentence. */
    static String sayState(String s) { return state(s).toLowerCase(Locale.US); }
}
