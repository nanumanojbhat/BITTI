// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.content.SharedPreferences;
import android.os.Environment;
import java.io.File;
import java.util.Random;

final class Prefs {
    static SharedPreferences p(Context c) { return c.getSharedPreferences("bitti", Context.MODE_PRIVATE); }

    static boolean hasAllFiles() { try { return Environment.isExternalStorageManager(); } catch (Throwable t) { return false; } }

    /** Public Downloads when "All files access" is granted, otherwise the app's own folder so nothing fails silently. */
    static String defaultSaveDir(Context c) {
        if (hasAllFiles()) return Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS).getPath();
        File f = c.getExternalFilesDir(Environment.DIRECTORY_DOWNLOADS);
        return f != null ? f.getPath() : c.getFilesDir().getPath();
    }
    static String saveDir(Context c) {
        String s = p(c).getString("saveDir", "");
        if (s.length() == 0) return defaultSaveDir(c);
        return s;
    }
    static void setSaveDir(Context c, String s) { p(c).edit().putString("saveDir", s == null ? "" : s.trim()).apply(); }
    static int btPort(Context c) {
        int v = p(c).getInt("btPort", 0);
        if (v < 1024) { v = 49200 + new Random().nextInt(15000); p(c).edit().putInt("btPort", v).apply(); }
        return v;
    }
    static boolean wifiOnly(Context c) { return p(c).getBoolean("wifiOnly", true); }
    static void setWifiOnly(Context c, boolean v) { p(c).edit().putBoolean("wifiOnly", v).apply(); }
    static int dl(Context c) { return p(c).getInt("dlLimit", 0); }
    static int ul(Context c) { return p(c).getInt("ulLimit", 0); }
    static int maxActive(Context c) { return p(c).getInt("maxActive", 3); }
    static boolean dht(Context c) { return p(c).getBoolean("dht", true); }
    static boolean encrypt(Context c) { return p(c).getBoolean("encrypt", true); }
    static boolean notifyDone(Context c) { return p(c).getBoolean("notifyDone", true); }

    // ---- turtle mode (alternative low speed limits, KB/s) and power policies
    static boolean turtle(Context c) { return p(c).getBoolean("turtle", false); }
    static void setTurtle(Context c, boolean v) {
        p(c).edit().putBoolean("turtle", v).apply();
        BittiService.applyAsync(c);
    }
    static int turtleDl(Context c) { return Math.max(1, p(c).getInt("turtleDl", 100)); }
    static int turtleUl(Context c) { return Math.max(1, p(c).getInt("turtleUl", 50)); }
    static void setTurtleDl(Context c, int kbps) { p(c).edit().putInt("turtleDl", Math.max(1, kbps)).apply(); BittiService.applyAsync(c); }
    static void setTurtleUl(Context c, int kbps) { p(c).edit().putInt("turtleUl", Math.max(1, kbps)).apply(); BittiService.applyAsync(c); }
    static boolean chargingOnly(Context c) { return p(c).getBoolean("chargingOnly", false); }
    static void setChargingOnly(Context c, boolean v) { p(c).edit().putBoolean("chargingOnly", v).apply(); BittiService.kick(); }
    static boolean autoQuit(Context c) { return p(c).getBoolean("autoQuit", true); }
    static void setAutoQuit(Context c, boolean v) { p(c).edit().putBoolean("autoQuit", v).apply(); }
    /** Minutes of idleness (nothing downloading or seeding, app not on screen) before BITTI shuts itself down. */
    static int autoQuitMin(Context c) { return Math.max(1, p(c).getInt("autoQuitMin", 5)); }
    static void setAutoQuitMin(Context c, int v) { p(c).edit().putInt("autoQuitMin", Math.max(1, Math.min(120, v))).apply(); }
    /** Battery percent below which "Pause on low battery" holds downloads (default 15); they resume 5 points above it or on a charger. */
    static int batteryFloor(Context c) { return Math.max(5, Math.min(60, p(c).getInt("batteryFloor", 15))); }
    static void setBatteryFloor(Context c, int v) { p(c).edit().putInt("batteryFloor", Math.max(5, Math.min(60, v))).apply(); BittiService.kick(); }
    /** Restore the queue after the phone reboots (BOOT_COMPLETED). Default off. */
    static boolean autostart(Context c) { return p(c).getBoolean("autostart", false); }
    static void setAutostart(Context c, boolean v) { p(c).edit().putBoolean("autostart", v).apply(); }
    /** Torrent hashes allowed to download on mobile data although "Wi-Fi only" is on (per-torrent override). */
    static java.util.Set<String> wifiOverride(Context c) { return new java.util.HashSet<String>(p(c).getStringSet("wifiOverride", new java.util.HashSet<String>())); }
    static void setWifiOverride(Context c, java.util.Set<String> s) { p(c).edit().putStringSet("wifiOverride", new java.util.HashSet<String>(s)).apply(); BittiService.kick(); }
    static boolean pauseLowBattery(Context c) { return p(c).getBoolean("pauseLowBattery", false); }
    static void setPauseLowBattery(Context c, boolean v) { p(c).edit().putBoolean("pauseLowBattery", v).apply(); BittiService.kick(); }

    // ---- persisted set of torrent hashes the service paused for a policy (so a restart can still resume them, never user-paused ones)
    static java.util.Set<String> policySet(Context c) {
        return new java.util.HashSet<String>(p(c).getStringSet("policySet", new java.util.HashSet<String>()));
    }
    static void setPolicySet(Context c, java.util.Set<String> s) { p(c).edit().putStringSet("policySet", new java.util.HashSet<String>(s)).apply(); }

    // ---- VPN guard: when on, nothing downloads unless a VPN network is active (policyReason "VPN disconnected")
    static boolean vpnGuard(Context c) { return p(c).getBoolean("vpnGuard", false); }
    static void setVpnGuard(Context c, boolean v) { p(c).edit().putBoolean("vpnGuard", v).apply(); BittiService.kick(); }

    // ---- VPN lock: every connection is tied to the VPN's own address (the system refuses it once the VPN is gone). Includes the pause of VPN guard.
    static boolean vpnBind(Context c) { return p(c).getBoolean("vpnBind", false); }
    static void setVpnBind(Context c, boolean v) { p(c).edit().putBoolean("vpnBind", v).apply(); BittiService.applyAsync(c); }
    static boolean vpnNeeded(Context c) { return vpnGuard(c) || vpnBind(c); }

    // ---- proxy: 0 off, 1 SOCKS5, 2 HTTP. The password key ends in "Pass" so a backup never contains it.
    static int proxyType(Context c) { return proxyHost(c).length() == 0 ? 0 : p(c).getInt("proxyType", 0); }
    static int proxyTypeChosen(Context c) { return p(c).getInt("proxyType", 0); }
    static String proxyHost(Context c) { return p(c).getString("proxyHost", ""); }
    static int proxyPort(Context c) { return p(c).getInt("proxyPort", 1080); }
    static String proxyUser(Context c) { return p(c).getString("proxyUser", ""); }
    static String proxyPass(Context c) { return p(c).getString("proxyPass", ""); }
    static void setProxy(Context c, String key, Object v) {
        SharedPreferences.Editor e = p(c).edit(); if (v instanceof Integer) e.putInt(key, (Integer) v); else e.putString(key, String.valueOf(v).trim()); e.apply(); BittiService.applyAsync(c);
    }

    // ---- BITTI's own requests. Offline mode: no update check, no tracker list, no public DNS, no metadata cache. Torrents are not affected.
    static boolean offline(Context c) { return p(c).getBoolean("offline", false); }
    static void setOffline(Context c, boolean v) { p(c).edit().putBoolean("offline", v).apply(); BittiService.applyAsync(c); }
    static boolean dnsFallback(Context c) { return p(c).getBoolean("dnsFallback", true); }
    static void setDnsFallback(Context c, boolean v) { p(c).edit().putBoolean("dnsFallback", v).apply(); BittiService.applyAsync(c); }

    // ---- scheduler: a daily window (minutes since midnight, local time) on chosen days during which downloads are allowed.
    // Days bitmask: bit0 = Monday ... bit6 = Sunday (127 = every day); a day belongs to the window that STARTS on it, so an
    // overnight window (start > end, e.g. 23:00-07:00) that starts on Friday runs until Saturday 07:00. start == end means all day.
    // Outside the window downloads are paused (policyReason "Outside schedule"), or, if scheduleTurtleOutside is on, they
    // keep running with the turtle limits instead.
    static boolean scheduleEnabled(Context c) { return p(c).getBoolean("schedOn", false); }
    static void setScheduleEnabled(Context c, boolean v) { p(c).edit().putBoolean("schedOn", v).apply(); BittiService.applyAsync(c); }
    static int scheduleStartMin(Context c) { return p(c).getInt("schedStart", 23 * 60); }
    static int scheduleEndMin(Context c) { return p(c).getInt("schedEnd", 7 * 60); }
    static void setScheduleWindow(Context c, int startMin, int endMin) {
        p(c).edit().putInt("schedStart", Math.max(0, Math.min(1439, startMin))).putInt("schedEnd", Math.max(0, Math.min(1439, endMin))).apply();
        BittiService.applyAsync(c);
    }
    static int scheduleDays(Context c) { return p(c).getInt("schedDays", 127); }
    static void setScheduleDays(Context c, int mask) { p(c).edit().putInt("schedDays", mask & 127).apply(); BittiService.applyAsync(c); }
    static boolean scheduleTurtleOutside(Context c) { return p(c).getBoolean("schedTurtle", false); }
    static void setScheduleTurtleOutside(Context c, boolean v) { p(c).edit().putBoolean("schedTurtle", v).apply(); BittiService.applyAsync(c); }

    // ---- seeding rules (0 = off). Reaching either limit pauses the torrent (never deletes) and posts "Finished seeding".
    static float seedRatioLimit(Context c) { return p(c).getFloat("seedRatioLimit", 0f); }
    static void setSeedRatioLimit(Context c, float v) { p(c).edit().putFloat("seedRatioLimit", Math.max(0f, v)).apply(); }
    /** Minutes to seed after completion. */
    static int seedMinutes(Context c) { return p(c).getInt("seedMinutes", 0); }
    static void setSeedMinutes(Context c, int v) { p(c).edit().putInt("seedMinutes", Math.max(0, v)).apply(); }
    static java.util.Set<String> seedDoneSet(Context c) { return new java.util.HashSet<String>(p(c).getStringSet("seedDone", new java.util.HashSet<String>())); }
    static void setSeedDoneSet(Context c, java.util.Set<String> s) { p(c).edit().putStringSet("seedDone", new java.util.HashSet<String>(s)).apply(); }

    // ---- low-storage guard: downloads pause while free space on the save volume is below this many MB (0 = off)
    static int minFreeMb(Context c) { return p(c).getInt("minFreeMb", 500); }
    static void setMinFreeMb(Context c, int mb) { p(c).edit().putInt("minFreeMb", Math.max(0, mb)).apply(); BittiService.kick(); }

    // ---- local peer discovery / port mapping. lsd also controls the Wi-Fi MulticastLock. All three are passed to the engine as launch
    // flags (--lsd, --no-upnp) and also sent with settings.set; the launch flags only change on BittiService.restartEngine().
    // UPnP / NAT-PMP are always off while the active network is mobile data, whatever these say.
    static boolean lsd(Context c) { return p(c).getBoolean("lsd", true); }
    static void setLsd(Context c, boolean v) { p(c).edit().putBoolean("lsd", v).apply(); BittiService.applyAsync(c); }
    static boolean upnp(Context c) { return p(c).getBoolean("upnp", true); }
    static void setUpnp(Context c, boolean v) { p(c).edit().putBoolean("upnp", v).apply(); BittiService.applyAsync(c); }
    static boolean webrtc(Context c) { return p(c).getBoolean("webrtc", true); }
    static void setWebrtc(Context c, boolean v) { p(c).edit().putBoolean("webrtc", v).apply(); BittiService.applyAsync(c); }
    static boolean natpmp(Context c) { return p(c).getBoolean("natpmp", true); }
    static void setNatpmp(Context c, boolean v) { p(c).edit().putBoolean("natpmp", v).apply(); BittiService.applyAsync(c); }

    // ======================================================================================================================
    // UI-side preferences. They live in the "bitti_ui" SharedPreferences (the same file Theme and MainActivity already read),
    // under exactly the key names below, so code that read them directly before these getters existed keeps working.
    // ======================================================================================================================
    static SharedPreferences ui(Context c) { return c.getApplicationContext().getSharedPreferences("bitti_ui", Context.MODE_PRIVATE); }

    /** Theme mode: 0 Dark (default), 1 AMOLED, 2 Light, 3 System. Theme.set(Activity, int) is the one that also recreates the screen. */
    static int themeMode(Context c) { int m = ui(c).getInt("themeMode", 0); return m < 0 || m > 3 ? 0 : m; }
    static void setThemeMode(Context c, int mode) { ui(c).edit().putInt("themeMode", Math.max(0, Math.min(3, mode))).apply(); }
    /** Use the wallpaper accent colours (API 31+). Default off. */
    static boolean dynamicAccent(Context c) { return ui(c).getBoolean("dynamicAccent", false); }
    static void setDynamicAccent(Context c, boolean v) { ui(c).edit().putBoolean("dynamicAccent", v).apply(); }
    /** First-run set-up card finished or dismissed. */
    static boolean onboarded(Context c) { return ui(c).getBoolean("onboarded", false); }
    static void setOnboarded(Context c, boolean v) { ui(c).edit().putBoolean("onboarded", v).apply(); }

    /** "Live progress": while something downloads, ask the system to promote the ongoing notification (Android 16+). Default on. */
    static boolean livePromote(Context c) { return ui(c).getBoolean("livePromote", true); }
    static void setLivePromote(Context c, boolean v) { ui(c).edit().putBoolean("livePromote", v).apply(); BittiService.kick(); }
    /** Status-bar chip text of a promoted notification: 0 Auto (percent for one download, speed for several), 1 Percent, 2 Speed, 3 Off. */
    static int chipMode(Context c) { int m = ui(c).getInt("chipMode", 0); return m < 0 || m > 3 ? 0 : m; }
    static void setChipMode(Context c, int mode) { ui(c).edit().putInt("chipMode", Math.max(0, Math.min(3, mode))).apply(); BittiService.kick(); }
    /** "Show torrent names on lock screen". Default off: the lock screen shows only "BITTI · N active". */
    static boolean lockNames(Context c) { return ui(c).getBoolean("lockNames", false); }
    static void setLockNames(Context c, boolean v) { ui(c).edit().putBoolean("lockNames", v).apply(); BittiService.kick(); }

    /**
     * Categories: a JSONArray of {"name":String, "color":int (ARGB, 0 = none), "folder":String (default save folder, "" = none)}.
     * Stored as one JSON string. Never null; entries without a name are dropped on read.
     */
    static org.json.JSONArray categories(Context c) {
        org.json.JSONArray out = new org.json.JSONArray();
        try {
            org.json.JSONArray a = new org.json.JSONArray(ui(c).getString("categories", "[]"));
            for (int i = 0; i < a.length(); i++) {
                org.json.JSONObject o = a.optJSONObject(i);
                if (o != null && o.optString("name").trim().length() > 0) out.put(o);
            }
        } catch (Throwable ignored) { }
        return out;
    }
    static void setCategories(Context c, org.json.JSONArray cats) {
        ui(c).edit().putString("categories", cats == null ? "[]" : cats.toString()).apply();
    }
    /** Just the names, in stored order. */
    static java.util.List<String> categoryNames(Context c) {
        java.util.ArrayList<String> r = new java.util.ArrayList<String>();
        org.json.JSONArray a = categories(c);
        for (int i = 0; i < a.length(); i++) r.add(a.optJSONObject(i).optString("name").trim());
        return r;
    }

    /** Watch folder for .torrent files ("" = off). The scanner itself is a later package (SvcWatch). */
    static String watchFolder(Context c) { return ui(c).getString("watchFolder", ""); }
    static void setWatchFolder(Context c, String path) { ui(c).edit().putString("watchFolder", path == null ? "" : path.trim()).apply(); }

    // ---- sources (SOURCES_PLAN WP1)
    /** Fetch magnet metadata from a public cache when peers are slow (data is SHA-1 verified by the engine). Default on. */
    static boolean metadataCache(Context c) { return p(c).getBoolean("metadataCache", true); }
    static void setMetadataCache(Context c, boolean v) { p(c).edit().putBoolean("metadataCache", v).apply(); BittiService.applyAsync(c); }
    /** 0 = engine default (200 per torrent). */
    static int maxPeers(Context c) { return p(c).getInt("maxPeers", 0); }
    static void setMaxPeers(Context c, int v) { p(c).edit().putInt("maxPeers", Math.max(0, v)).apply(); BittiService.applyAsync(c); }
    /** 0 = engine default (600 global on Android). */
    static int maxPeersGlobal(Context c) { return p(c).getInt("maxPeersGlobal", 0); }
    static void setMaxPeersGlobal(Context c, int v) { p(c).edit().putInt("maxPeersGlobal", Math.max(0, v)).apply(); BittiService.applyAsync(c); }
}
