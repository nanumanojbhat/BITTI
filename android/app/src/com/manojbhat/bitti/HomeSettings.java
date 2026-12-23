// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.pm.PackageInfo;
import android.graphics.Typeface;
import android.os.Build;
import android.text.InputType;
import android.view.Gravity;
import android.view.View;
import android.widget.CompoundButton;
import android.widget.LinearLayout;
import android.widget.TextView;
import org.json.JSONArray;
import org.json.JSONObject;
import java.io.File;
import java.io.RandomAccessFile;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

/**
 * Settings: a category list with round icon badges, each opening a sub-page of rows that really work.
 * Appearance, Notifications and Backup pages live in HomeAppearance / HomeBackup; row builders and dialogs are HomeAppearance.Rows / .Dlg.
 */
final class HomeSettings {
    static final int ST_STORAGE = 0, ST_BANDWIDTH = 1, ST_TORRENT = 2, ST_INTERFACE = 3, ST_NETWORK = 4, ST_PRIVACY = 5, ST_POWER = 6, ST_ADVANCED = 7, ST_ABOUT = 8, ST_SCHEDULE = 9,
        ST_APPEARANCE = 10, ST_NOTIFY = 11, ST_BACKUP = 12;
    /** "What's new" text for About. Edit when a release ships. */
    private static final String WHATS_NEW =
        "New in 2.1: BITTI talks to WebTorrent, so people inside web browsers can join your swarm.\n\n"
        + "Can it finish? Every download shows which pieces nobody connected has.\n"
        + "Why not faster? Measured reasons, in words.\n"
        + "Piece parcels: get missing pieces from a friend as a small file.\n"
        + "Swarm diary, last copy warning and fake file stop.\n"
        + "Downloads survive a removed SD card and a full disk.\n"
        + "More than 3,100 public trackers, tried in a sensible order.\n"
        + "Updates: BITTI looks for a new version once a day.";
    /** Third-party code the engine links. Only entries verified in the build scripts belong here. */
    private static final String LICENCES =
        "BITTI\nPick any one of ten open-source licences. The list is at github.com/nanumanojbhat/BITTI.\n\nMbed TLS 3.6\nHTTPS connections made by the engine. Apache-2.0 or GPL-2.0-or-later, at your choice.\n\nlibdatachannel, libjuice, usrsctp, plog, nlohmann json\nWebRTC for browser peers. MPL-2.0, MPL-2.0, BSD-3-Clause, MIT, MIT.\n\nGNU C library\nRuntime of the engine. LGPL-2.1-or-later.\n\nGNU libstdc++\nRuntime of the engine. GPL-3.0-or-later with the GCC Runtime Library Exception.";

    private final MainActivity a;
    private final Context c;
    private final HomeAppearance.Rows r;
    private final LinearLayout catBody;
    private final LinearLayout subBody;
    private int current = -1;
    private TextView vLog;

    HomeSettings(MainActivity host, LinearLayout catBody, LinearLayout subBody) { a = host; c = host; r = new HomeAppearance.Rows(host); this.catBody = catBody; this.subBody = subBody; }

    // ------------------------------------------------------------------ small builders (delegates)
    private int dp(float v) { return Ui.dp(c, v); }
    private TextView section(String t) { return r.section(t); }
    private TextView note(String t) { return r.note(t); }
    private LinearLayout row(String title, String sub, View right, View.OnClickListener l) { return r.row(title, sub, right, l); }
    private LinearLayout group(View... rows) { return r.group(rows); }
    private TextView val() { return r.val(); }
    private LinearLayout switchRow(String title, String sub, boolean on, CompoundButton.OnCheckedChangeListener l) { return r.switchRow(title, sub, on, l); }
    private static String limit(int kb) { return HomeAppearance.Dlg.speed(kb); }

    interface Num { void set(int v); }
    private void askNumber(String title, int cur, int min, int max, int step, String unit, String zeroNote, final Num sink) {
        HomeAppearance.Dlg.number(a, title, cur, min, max, step, unit, zeroNote, new HomeAppearance.Dlg.IntCb() { public void on(int v) { sink.set(v); reopen(); } });
    }
    private void askSpeed(String title, int cur, boolean unlimitedOk, final Num sink) {
        HomeAppearance.Dlg.speed(a, title, cur, unlimitedOk, new HomeAppearance.Dlg.IntCb() { public void on(int v) { sink.set(v); reopen(); } });
    }
    private void reopen() { if (current >= 0) open(current); }

    static String versionName(Context c) {
        try { String v = c.getPackageManager().getPackageInfo(c.getPackageName(), 0).versionName; return v == null ? "1.0.0" : v; } catch (Throwable t) { return "1.0.0"; }
    }
    @SuppressWarnings("deprecation")
    private static long versionCode(Context c) {
        try { PackageInfo pi = c.getPackageManager().getPackageInfo(c.getPackageName(), 0); return Build.VERSION.SDK_INT >= 28 ? pi.getLongVersionCode() : pi.versionCode; } catch (Throwable t) { return 0; }
    }

    // ------------------------------------------------------------------ category list
    private View catRow(int icon, String title, String sub, final int key) {
        LinearLayout row = Ui.hbox(c); row.setPadding(dp(20), dp(10), dp(20), dp(10)); row.setMinimumHeight(dp(64));
        row.addView(new UiIconView(c, icon, MainActivity.ACC, null, 44, 22).decor(Ui.alpha(MainActivity.ACC, 0x26)), Ui.lp(c, 44, 44, 0, 0, 0, 18, 0));
        LinearLayout t = Ui.vbox(c); t.addView(Ui.line(c, title, 16, MainActivity.TXT, false));
        if (sub != null && sub.length() > 0) { TextView s = Ui.line(c, sub, 12, MainActivity.MUT, false); s.setPadding(0, dp(2), 0, 0); t.addView(s); }
        row.addView(t, Ui.lp(c, 0, -2, 1, 0, 0, 0, 0));
        row.setBackground(Ui.ripple(null, Theme.RIPPLE)); row.setClickable(true); row.setContentDescription(sub != null && sub.length() > 0 ? title + ", " + sub : title);
        row.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { UiHaptic.tap(v); a.openSettingsSub(key); } });
        return row;
    }
    void buildCategories() {
        catBody.removeAllViews();
        String[] themeNames = {"Dark", "AMOLED", "Light", "System"};
        catBody.addView(catRow(Ui.FOLDER, "Storage", Prefs.saveDir(c).replace("/storage/emulated/0", "Internal storage"), ST_STORAGE));
        catBody.addView(catRow(Ui.BANDWIDTH, "Bandwidth", "↓ " + limit(Prefs.dl(c)) + "   ↑ " + limit(Prefs.ul(c)) + (Prefs.turtle(c) ? "   · Turtle on" : ""), ST_BANDWIDTH));
        catBody.addView(catRow(Ui.DROP, "Torrent", "DHT " + (Prefs.dht(c) ? "on" : "off"), ST_TORRENT));
        catBody.addView(catRow(Ui.SCREEN, "Appearance", themeNames[Theme.mode()] + (Theme.dynamicAccent() && Theme.dynamicSupported() ? " · system accent" : ""), ST_APPEARANCE));
        catBody.addView(catRow(Ui.BOLT, "Notifications", Prefs.livePromote(c) ? "Live progress on" : "Live progress off", ST_NOTIFY));
        catBody.addView(catRow(Ui.WIFI, "Network", Prefs.wifiOnly(c) ? "Wi-Fi only" : "Any network", ST_NETWORK));
        catBody.addView(catRow(Ui.SHIELD, "Privacy & Security", Prefs.encrypt(c) ? "Prefer encryption" : "Require encryption", ST_PRIVACY));
        catBody.addView(catRow(Ui.BATTERY, "Power management", Prefs.chargingOnly(c) ? "Charging only" : Prefs.pauseLowBattery(c) ? "Pause on low battery" : "Off", ST_POWER));
        catBody.addView(catRow(Ui.CLOCK, "Scheduling", Prefs.scheduleEnabled(c) ? fmtMin(Prefs.scheduleStartMin(c)) + " to " + fmtMin(Prefs.scheduleEndMin(c)) : "Off", ST_SCHEDULE));
        catBody.addView(catRow(Ui.FILE, "Backup", "Export and import settings", ST_BACKUP));
        catBody.addView(catRow(Ui.TUNE, "Advanced", "Engine status and log", ST_ADVANCED));
        catBody.addView(catRow(Ui.INFO, "About", "BITTI for Android " + versionName(c), ST_ABOUT));
    }

    // ------------------------------------------------------------------ sub pages
    String titleOf(int key) {
        switch (key) { case ST_STORAGE: return "Storage"; case ST_BANDWIDTH: return "Bandwidth"; case ST_TORRENT: return "Torrent"; case ST_INTERFACE: case ST_APPEARANCE: return "Appearance";
            case ST_NOTIFY: return "Notifications"; case ST_BACKUP: return "Backup";
            case ST_NETWORK: return "Network"; case ST_PRIVACY: return "Privacy & Security"; case ST_POWER: return "Power management"; case ST_ADVANCED: return "Advanced"; case ST_SCHEDULE: return "Scheduling"; default: return "About"; }
    }
    void open(int key) {
        current = key; subBody.removeAllViews(); vLog = null;
        switch (key) {
            case ST_STORAGE: storage(); break;
            case ST_BANDWIDTH: bandwidth(); break;
            case ST_TORRENT: torrent(); break;
            case ST_INTERFACE: case ST_APPEARANCE: HomeAppearance.build(a, subBody); break;
            case ST_NOTIFY: HomeAppearance.notifications(a, subBody); break;
            case ST_BACKUP: HomeBackup.build(a, subBody); break;
            case ST_NETWORK: network(); break;
            case ST_PRIVACY: privacy(); break;
            case ST_POWER: power(); break;
            case ST_ADVANCED: advanced(); break;
            case ST_SCHEDULE: schedule(); break;
            default: about(); break;
        }
    }
    void close() { current = -1; }

    private void storage() {
        final TextView vFolder = val(), vPerm = val();
        vFolder.setText(Prefs.saveDir(c).replace("/storage/emulated/0", "Internal storage"));
        vPerm.setText(Prefs.hasAllFiles() ? "Allowed" : "Not allowed"); vPerm.setTextColor(Prefs.hasAllFiles() ? MainActivity.GRN : MainActivity.AMB);
        subBody.addView(section("Download location"));
        subBody.addView(group(
            row("Save folder", "Where finished and partial files go", vFolder, new View.OnClickListener() { public void onClick(View v) { editFolder(); } }),
            row("All files access", "Needed to save into Downloads", vPerm, new View.OnClickListener() { public void onClick(View v) { a.openAllFiles(); } })));
        final TextView vFree = val(), vMin = val();
        long free = -1; try { free = BittiService.freeMb(c); } catch (Throwable ignored) { }
        vFree.setText(free >= 0 ? Fmt.size(free * 1048576.0) : "—");
        vMin.setText(Prefs.minFreeMb(c) <= 0 ? "Off" : Prefs.minFreeMb(c) + " MB");
        subBody.addView(section("Free space"));
        subBody.addView(group(
            row("Free space", "In the save folder", vFree, null),
            row("Keep free", "Hold downloads when free space drops below this (MB, 0 = off)", vMin, new View.OnClickListener() { public void onClick(View v) {
                askNumber("Keep this much free", Prefs.minFreeMb(c), 0, 200000, 100, "MB", "0 = off", new Num() { public void set(int n) { Prefs.setMinFreeMb(c, n); } }); } })));
        subBody.addView(note("Files are saved to your phone's Downloads folder by default. Changing the folder affects new torrents; existing ones stay where they are."));
    }
    private void editFolder() {
        HomeAppearance.Dlg.text(a, "Save folder", "Folder", Prefs.saveDir(c), InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS | InputType.TYPE_TEXT_VARIATION_URI,
            "Default", new Runnable() { public void run() { Prefs.setSaveDir(c, ""); afterFolder(); } },
            new HomeAppearance.Dlg.TextCb() { public void on(String t) { Prefs.setSaveDir(c, t.equals(Prefs.defaultSaveDir(c)) ? "" : t); afterFolder(); } });
    }
    private void afterFolder() {
        a.bg(new Runnable() { public void run() { new File(Prefs.saveDir(c)).mkdirs(); } }); a.pushPrefs(); reopen();
    }

    private void bandwidth() {
        TextView vDl = val(), vUl = val(), vAct = val(), vTd = val(), vTu = val();
        vDl.setText(limit(Prefs.dl(c))); vUl.setText(limit(Prefs.ul(c))); vAct.setText(String.valueOf(Prefs.maxActive(c)));
        vTd.setText(limit(Prefs.turtleDl(c))); vTu.setText(limit(Prefs.turtleUl(c)));
        subBody.addView(section("Speed limits"));
        subBody.addView(group(
            row("Download limit", "Unlimited, or cap the speed", vDl, new View.OnClickListener() { public void onClick(View v) { askSpeed("Download limit", Prefs.dl(c), true, new Num() { public void set(int n) { Prefs.p(c).edit().putInt("dlLimit", n).apply(); a.pushPrefs(); } }); } }),
            row("Upload limit", "Unlimited, or cap the speed", vUl, new View.OnClickListener() { public void onClick(View v) { askSpeed("Upload limit", Prefs.ul(c), true, new Num() { public void set(int n) { Prefs.p(c).edit().putInt("ulLimit", n).apply(); a.pushPrefs(); } }); } })));
        subBody.addView(section("Turtle mode"));
        subBody.addView(group(
            switchRow("Turtle mode", "Use the slower limits below instead", Prefs.turtle(c), new CompoundButton.OnCheckedChangeListener() { public void onCheckedChanged(CompoundButton b, boolean on) { if (on != Prefs.turtle(c)) a.setTurtle(on); } }),
            row("Turtle download limit", null, vTd, new View.OnClickListener() { public void onClick(View v) { askSpeed("Turtle download limit", Prefs.turtleDl(c), false, new Num() { public void set(int n) { Prefs.setTurtleDl(c, n); } }); } }),
            row("Turtle upload limit", null, vTu, new View.OnClickListener() { public void onClick(View v) { askSpeed("Turtle upload limit", Prefs.turtleUl(c), false, new Num() { public void set(int n) { Prefs.setTurtleUl(c, n); } }); } })));
        subBody.addView(section("Queue"));
        subBody.addView(group(row("Active downloads", "Run this many at once; the rest wait in the queue", vAct, new View.OnClickListener() { public void onClick(View v) {
            askNumber("Downloads running at once", Prefs.maxActive(c), 1, 20, 1, "at once", null, new Num() { public void set(int n) { Prefs.p(c).edit().putInt("maxActive", n).apply(); a.pushPrefs(); } }); } })));
    }

    private void torrent() {
        TextView vRatio = val(), vMins = val();
        float rl = Prefs.seedRatioLimit(c); int sm = Prefs.seedMinutes(c);
        vRatio.setText(rl <= 0 ? "Off" : String.format(Locale.US, "%.2f", rl)); vMins.setText(sm <= 0 ? "Off" : sm + " min");
        subBody.addView(section("Peers"));
        subBody.addView(group(switchRow("DHT", "Find peers without a tracker", Prefs.dht(c), new CompoundButton.OnCheckedChangeListener() {
            public void onCheckedChanged(CompoundButton b, boolean on) { Prefs.p(c).edit().putBoolean("dht", on).apply(); a.pushPrefs(); } })));
        subBody.addView(section("Seeding"));
        subBody.addView(group(
            row("Stop at ratio", "Pause a finished torrent once it has shared this much. 0 = keep seeding.", vRatio, new View.OnClickListener() { public void onClick(View v) { editSeedRatio(); } }),
            row("Stop after", "Pause a finished torrent after seeding this many minutes. 0 = keep seeding.", vMins, new View.OnClickListener() { public void onClick(View v) {
                askNumber("Stop seeding after", Prefs.seedMinutes(c), 0, 100000, 10, "minutes", "0 = keep seeding", new Num() { public void set(int n) { Prefs.setSeedMinutes(c, n); } }); } })));
        subBody.addView(note("Seeding limits pause the torrent; they never delete files."));
        subBody.addView(section("New torrents"));
        subBody.addView(group(switchRow("Download sequentially", "Fetch pieces in order, handy for streaming", a.uiPrefs().getBoolean("seqDefault", false), new CompoundButton.OnCheckedChangeListener() {
            public void onCheckedChanged(CompoundButton b, boolean on) { a.uiPrefs().edit().putBoolean("seqDefault", on).apply(); } })));
    }
    private void editSeedRatio() {
        float cur = Prefs.seedRatioLimit(c);
        HomeAppearance.Dlg.text(a, "Stop seeding at ratio (0 = off)", "0", cur <= 0 ? "0" : String.format(Locale.US, "%.2f", cur), InputType.TYPE_CLASS_NUMBER | InputType.TYPE_NUMBER_FLAG_DECIMAL, null, null,
            new HomeAppearance.Dlg.TextCb() { public void on(String s) {
                float v = 0; try { v = Math.max(0f, Float.parseFloat(s)); } catch (Exception x) { }
                Prefs.setSeedRatioLimit(c, v); reopen(); } });
    }

    private void network() {
        final TextView vPort = val(), vMpt = val(), vMpg = val(), vRate = val();
        vPort.setText(String.valueOf(Prefs.btPort(c)));
        netLimitTexts(vMpt, vMpg, vRate);
        subBody.addView(section("Connection"));
        subBody.addView(group(
            switchRow("Wi-Fi only", "Hold downloads on mobile data", Prefs.wifiOnly(c), new CompoundButton.OnCheckedChangeListener() {
                public void onCheckedChanged(CompoundButton b, boolean on) { Prefs.setWifiOnly(c, on); a.pushPrefs(); BittiService.kick(); } }),
            switchRow("Local peer discovery", "Find peers on your Wi-Fi network", Prefs.lsd(c), new CompoundButton.OnCheckedChangeListener() { public void onCheckedChanged(CompoundButton b, boolean on) { Prefs.setLsd(c, on); } }),
            row("Listening port", "Used for incoming peers. Applies after BITTI restarts.", vPort, new View.OnClickListener() { public void onClick(View v) {
                askNumber("Listening port", Prefs.btPort(c), 1024, 65535, 1, "1024 to 65535", null, new Num() { public void set(int n) { Prefs.p(c).edit().putInt("btPort", Math.min(65535, n)).apply(); a.snack("Port saved. Restart BITTI to use it."); } }); } })));

        subBody.addView(section("Peer sources"));
        subBody.addView(group(
            switchRow("Add public trackers", "Adds a built-in, auto-updated tracker list to torrents that are not private. Helps old torrents find peers.", HomeAppearance.Store.engBool(c, "addPublicTrackers", true), new CompoundButton.OnCheckedChangeListener() {
                public void onCheckedChanged(CompoundButton b, boolean on) { HomeAppearance.Store.setEngBool(c, "addPublicTrackers", on); } }),
            row("Refresh tracker list now", "Re-adds the public list to every torrent and asks them for peers", null, new View.OnClickListener() { public void onClick(View v) { refreshTrackers(); } })));

        subBody.addView(section("Discovery"));
        subBody.addView(group(
            switchRow("Fetch magnet info from a public cache", "When peers are slow. Sends the info hash to a third-party cache; the data is verified before use.", Prefs.metadataCache(c), new CompoundButton.OnCheckedChangeListener() {
                public void onCheckedChanged(CompoundButton b, boolean on) { Prefs.setMetadataCache(c, on); } }),
            switchRow("Browser peers (WebTorrent)", "Trade pieces with people who download inside a web browser. Off by itself while a proxy is on.", Prefs.webrtc(c), new CompoundButton.OnCheckedChangeListener() { public void onCheckedChanged(CompoundButton b, boolean on) { Prefs.setWebrtc(c, on); } }),
            switchRow("UPnP port mapping", "Lets peers reach you on Wi-Fi. Off on mobile data.", Prefs.upnp(c), new CompoundButton.OnCheckedChangeListener() {
                public void onCheckedChanged(CompoundButton b, boolean on) { Prefs.setUpnp(c, on); BittiService.applyAsync(c); } }),
            switchRow("NAT-PMP port mapping", "Same, for routers that use NAT-PMP.", Prefs.natpmp(c), new CompoundButton.OnCheckedChangeListener() {
                public void onCheckedChanged(CompoundButton b, boolean on) { Prefs.setNatpmp(c, on); BittiService.applyAsync(c); } }),
            row("Restart engine", "Applies a new port and mapping changes now", null, new View.OnClickListener() { public void onClick(View v) {
                UiHaptic.tap(v); BittiService.restartEngine(c); a.snack("Restarting engine"); } })));

        subBody.addView(section("Connection limits"));
        subBody.addView(group(
            row("Peers per torrent", "Most peers one torrent keeps connected", vMpt, new View.OnClickListener() { public void onClick(View v) {
                askNumber("Peers per torrent", Prefs.maxPeers(c) > 0 ? Prefs.maxPeers(c) : 200, 5, 400, 5, "peers", null, new Num() { public void set(int n) { Prefs.setMaxPeers(c, n); } }); } }),
            row("Peers overall", "Most peers kept connected across all torrents", vMpg, new View.OnClickListener() { public void onClick(View v) {
                askNumber("Peers overall", Prefs.maxPeersGlobal(c) > 0 ? Prefs.maxPeersGlobal(c) : 600, 20, 600, 10, "peers", null, new Num() { public void set(int n) { Prefs.setMaxPeersGlobal(c, n); } }); } }),
            row("New connections per second", "How fast BITTI tries new peers", vRate, new View.OnClickListener() { public void onClick(View v) {
                askNumber("New connections per second", HomeAppearance.Store.engInt(c, "connRate", 40), 5, 300, 5, "per second", null, new Num() { public void set(int n) { HomeAppearance.Store.setEngInt(c, "connRate", n); } }); } }),
            row("Reset limits", "Back to the defaults: 200, 600 and 40", null, new View.OnClickListener() { public void onClick(View v) {
                Prefs.setMaxPeers(c, 0); Prefs.setMaxPeersGlobal(c, 0); HomeAppearance.Store.setEngInt(c, "connRate", 40);
                UiHaptic.confirm(v); a.snack("Limits reset"); reopen(); } })));
        subBody.addView(note("More peers can raise speed but use more battery and data. Changes apply at once and the engine remembers them."));

        // show the engine's own values once they arrive (also re-sends changes made while the engine was down)
        a.bg(new Runnable() { public void run() {
            HomeAppearance.Store.syncEngine(c);
            a.post(new Runnable() { public void run() { if (current == ST_NETWORK) netLimitTexts(vMpt, vMpg, vRate); } });
        } });
    }
    private void netLimitTexts(TextView mpt, TextView mpg, TextView rate) {
        mpt.setText(Prefs.maxPeers(c) > 0 ? String.valueOf(Prefs.maxPeers(c)) : "Default (200)");
        mpg.setText(Prefs.maxPeersGlobal(c) > 0 ? String.valueOf(Prefs.maxPeersGlobal(c)) : "Default (600)");
        rate.setText(String.valueOf(HomeAppearance.Store.engInt(c, "connRate", 40)));
    }
    /**
     * No engine call downloads the tracker list on demand (RPC_API.md has none), so this tries "trackers.refresh" first (a future engine method)
     * and otherwise re-applies the in-memory public list: addPublicTrackers off then on re-adds it to every torrent, then eligible torrents re-announce.
     */
    private void refreshTrackers() {
        if (!Rpc.ready()) { UiHaptic.reject(subBody); a.snackErr("Engine is not running yet"); return; }
        if (!HomeAppearance.Store.engBool(c, "addPublicTrackers", true)) { UiHaptic.reject(subBody); a.snack("Turn on Add public trackers first"); return; }
        a.snack("Refreshing tracker list");
        a.bg(new Runnable() { public void run() {
            boolean viaEngine = Rpc.tryCall("trackers.refresh", new JSONObject());
            if (!viaEngine) {
                HomeAppearance.Store.ui(c).edit().putBoolean(HomeAppearance.Store.ENG + "addPublicTrackers", true).putBoolean(HomeAppearance.Store.DIRTY, true).apply();   // mirror says "on": re-sent below, and later if a call fails
                try { Rpc.tryCall("settings.set", new JSONObject().put("addPublicTrackers", false)); } catch (Throwable ignored) { }
                boolean back = false;
                for (int i = 0; i < 3 && !back; i++) back = HomeAppearance.Store.pushEngine(c);
            }
            int n = 0; JSONArray ls = BittiService.list;
            if (ls != null) for (int i = 0; i < ls.length() && n < 60; i++) {
                JSONObject t = ls.optJSONObject(i); if (t == null || t.optBoolean("isPrivate", false)) continue;
                String st = t.optString("state", "");
                if (!(st.equals("downloading") || st.equals("metadata") || st.equals("seeding"))) continue;
                if (Rpc.tryCall("torrents.reannounce", idOf(t))) n++;
            }
            final int fn = n;
            a.post(new Runnable() { public void run() { UiHaptic.confirm(subBody); } });
            a.snack(fn > 0 ? "Tracker list refreshed, " + fn + (fn == 1 ? " torrent" : " torrents") + " re-announced" : "Tracker list refreshed");
        } });
    }
    private static JSONObject idOf(JSONObject t) { try { return new JSONObject().put("id", t.optInt("id", -1)); } catch (Throwable e) { return new JSONObject(); } }

    private void privacy() {
        final TextView vEnc = val(); vEnc.setText(Prefs.encrypt(c) ? "Prefer" : "Require");
        subBody.addView(section("Encryption"));
        subBody.addView(group(row("Encryption policy", "Prefer: use it when the peer supports it. Require: refuse plain connections.", vEnc, new View.OnClickListener() { public void onClick(View v) {
            final String[] opts = {"Prefer encrypted connections", "Require encrypted connections"};
            HomeAppearance.Dlg.choice(a, "Encryption policy", opts, Prefs.encrypt(c) ? 0 : 1, new HomeAppearance.Dlg.IntCb() { public void on(int w) {
                Prefs.p(c).edit().putBoolean("encrypt", w == 0).apply(); a.pushPrefs(); reopen(); } }); } })));
        subBody.addView(note("Requiring encryption can reduce the number of peers you can reach."));
        subBody.addView(section("VPN"));
        final TextView vVpn = val(); boolean up = BittiService.vpnActive(); vVpn.setText(up ? "Connected" : "Not connected"); vVpn.setTextColor(up ? MainActivity.GRN : MainActivity.MUT);
        subBody.addView(group(
            switchRow("VPN guard", "Pause everything while no VPN is connected. It pauses transfers; it is not a firewall", Prefs.vpnGuard(c), new CompoundButton.OnCheckedChangeListener() { public void onCheckedChanged(CompoundButton b, boolean on) { Prefs.setVpnGuard(c, on); } }),
            switchRow("VPN lock (new)", "Ties every connection to your VPN. If it drops, the system refuses them, and BITTI pauses too. Name lookups go through the VPN.", Prefs.vpnBind(c), new CompoundButton.OnCheckedChangeListener() { public void onCheckedChanged(CompoundButton b, boolean on) { Prefs.setVpnBind(c, on); } }),
            row("VPN right now", null, vVpn, null)));
        subBody.addView(note("Not a firewall for the whole phone. For that, also turn on Always-on VPN and Block connections without VPN in Android's own VPN settings."));

        subBody.addView(section("Proxy"));
        final int pt = Prefs.proxyTypeChosen(c); final String[] kinds = {"Off", "SOCKS5", "HTTP"};
        TextView vP = val(); vP.setText(kinds[pt < 0 || pt > 2 ? 0 : pt]);
        View type = row("Proxy", "Peers, trackers and updates go through it", vP, new View.OnClickListener() { public void onClick(View v) {
            HomeAppearance.Dlg.choice(a, "Proxy", kinds, pt, new HomeAppearance.Dlg.IntCb() { public void on(int w) { Prefs.setProxy(c, "proxyType", w); reopen(); } }); } });
        if (pt <= 0) subBody.addView(group(type));
        else {
            TextView vH = val(), vO = val(), vU = val(), vW = val(); boolean none = Prefs.proxyHost(c).length() == 0;
            vH.setText(none ? "Not set" : Prefs.proxyHost(c)); if (none) vH.setTextColor(MainActivity.AMB); vO.setText(String.valueOf(Prefs.proxyPort(c)));
            vU.setText(Prefs.proxyUser(c).length() == 0 ? "None" : Prefs.proxyUser(c)); vW.setText(Prefs.proxyPass(c).length() == 0 ? "None" : "Saved");
            subBody.addView(group(type,
                row("Server", "Name or address. The proxy starts once this is set.", vH, proxyText("Proxy server", "proxyHost", "proxy.example or 192.168.1.5", android.text.InputType.TYPE_TEXT_VARIATION_URI)),
                row("Port", null, vO, new View.OnClickListener() { public void onClick(View v) { askNumber("Proxy port", Prefs.proxyPort(c), 1, 65535, 1, "1 to 65535", null, new Num() { public void set(int n) { Prefs.setProxy(c, "proxyPort", n); } }); } }),
                row("User name", "Only if the proxy asks for one", vU, proxyText("User name", "proxyUser", "Optional", android.text.InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS)),
                row("Password", "Stays on this phone. Not part of a backup.", vW, proxyText("Password", "proxyPass", "Optional", android.text.InputType.TYPE_TEXT_VARIATION_PASSWORD))));
        }
        subBody.addView(note("With a proxy on, BITTI uses only the proxy: no DHT, no UDP trackers, no browser peers and no incoming connections. Expect fewer peers."));

        subBody.addView(section("BITTI's own requests"));
        subBody.addView(group(
            switchRow("Offline mode", "BITTI itself asks nobody anything: no update check, tracker lists, public DNS or magnet cache. Torrents still work.", Prefs.offline(c), new CompoundButton.OnCheckedChangeListener() { public void onCheckedChanged(CompoundButton b, boolean on) { Prefs.setOffline(c, on); } }),
            switchRow("Public DNS as a backup", "When your phone cannot look up a tracker, ask Cloudflare, Google or Quad9. Never used with a VPN lock or proxy.", Prefs.dnsFallback(c), new CompoundButton.OnCheckedChangeListener() { public void onCheckedChanged(CompoundButton b, boolean on) { Prefs.setDnsFallback(c, on); } })));
    }
    private View.OnClickListener proxyText(final String title, final String key, final String hint, final int type) {
        return new View.OnClickListener() { public void onClick(View v) {
            HomeAppearance.Dlg.text(a, title, hint, key.equals("proxyPass") ? "" : Prefs.p(c).getString(key, ""), android.text.InputType.TYPE_CLASS_TEXT | type, "Clear", new Runnable() { public void run() { Prefs.setProxy(c, key, ""); reopen(); } },
                new HomeAppearance.Dlg.TextCb() { public void on(String s) { Prefs.setProxy(c, key, s == null ? "" : s); reopen(); } }); } };
    }

    private void power() {
        final TextView vBatt = val();
        android.os.PowerManager pm = (android.os.PowerManager) c.getSystemService(Context.POWER_SERVICE);
        boolean ok = pm.isIgnoringBatteryOptimizations(c.getPackageName()); vBatt.setText(ok ? "Allowed" : "Not allowed"); vBatt.setTextColor(ok ? MainActivity.GRN : MainActivity.AMB);
        final TextView vFloor = val(); vFloor.setText(Prefs.batteryFloor(c) + "%");
        subBody.addView(section("Policies"));
        subBody.addView(group(
            switchRow("Charging only", "Hold downloads until the phone is charging", Prefs.chargingOnly(c), new CompoundButton.OnCheckedChangeListener() { public void onCheckedChanged(CompoundButton b, boolean on) { Prefs.setChargingOnly(c, on); } }),
            switchRow("Pause on low battery", "Hold downloads when the battery is below the level set here", Prefs.pauseLowBattery(c), new CompoundButton.OnCheckedChangeListener() { public void onCheckedChanged(CompoundButton b, boolean on) { Prefs.setPauseLowBattery(c, on); } }),
            row("Battery level", "Hold below this level, resume 5 points above it", vFloor, new View.OnClickListener() { public void onClick(View v) {
                askNumber("Battery level", Prefs.batteryFloor(c), 5, 60, 5, "%", "Downloads wait below this level", new Num() { public void set(int n) { Prefs.setBatteryFloor(c, n); } }); } })));
        subBody.addView(section("Startup"));
        subBody.addView(group(
            switchRow("Start after restart", "Restore your downloads and seeding when the phone starts. Off by default.", Prefs.autostart(c), new CompoundButton.OnCheckedChangeListener() { public void onCheckedChanged(CompoundButton b, boolean on) { Prefs.setAutostart(c, on); } })));
        subBody.addView(section("Background"));
        subBody.addView(group(row("Keep running", "Ignore battery optimisation so downloads continue", vBatt, new View.OnClickListener() { public void onClick(View v) { a.openBattery(); } })));
        subBody.addView(section("Auto-quit"));
        final TextView vIdle = val(); vIdle.setText(Prefs.autoQuitMin(c) + " min");
        subBody.addView(group(
            switchRow("Quit when idle", "Shut BITTI down when nothing is downloading or seeding and the app is closed", Prefs.autoQuit(c), new CompoundButton.OnCheckedChangeListener() { public void onCheckedChanged(CompoundButton b, boolean on) { Prefs.setAutoQuit(c, on); } }),
            row("Idle time", "Tap to change", vIdle, new View.OnClickListener() { public void onClick(View v) {
                int[] opts = {1, 2, 5, 10, 30, 60}; int cur = Prefs.autoQuitMin(c), n = opts[0];
                for (int i = 0; i < opts.length; i++) if (opts[i] > cur) { n = opts[i]; break; }
                Prefs.setAutoQuitMin(c, n); vIdle.setText(n + " min"); } })));
    }

    private void advanced() {
        JSONObject st = BittiService.stats;
        String app = st == null ? "" : st.optString("app", ""), net = st == null ? "" : st.optString("network", "");
        int port = st == null ? 0 : st.optInt("port", 0), dht = st == null ? -1 : st.optInt("dhtNodes", -1);
        TextView vS = val(); vS.setText(BittiService.ready ? "Running" : "Not ready"); vS.setTextColor(BittiService.ready ? MainActivity.GRN : MainActivity.AMB);
        TextView vP = val(); vP.setText(port > 0 ? String.valueOf(port) : "—");
        TextView vD = val(); vD.setText(dht >= 0 ? String.valueOf(dht) : "—");
        TextView vN = val(); vN.setText(net.length() > 0 ? net : "—");
        TextView vV = val(); vV.setText(app.length() > 0 ? app : "—");
        subBody.addView(section("Engine"));
        subBody.addView(group(row("Status", BittiService.status, vS, null), row("Version", null, vV, null), row("Listening port", null, vP, null), row("DHT nodes", null, vD, null), row("Network", null, vN, null)));
        subBody.addView(section("Log"));
        LinearLayout box = Ui.vbox(c); box.setBackground(Ui.rounded(c, MainActivity.SURF, 14)); box.setPadding(dp(12), dp(10), dp(12), dp(10));
        vLog = Ui.tv(c, "Loading…", 10.5f, MainActivity.MUT, false); vLog.setTypeface(Typeface.MONOSPACE); vLog.setTextIsSelectable(true);
        box.addView(vLog);
        LinearLayout.LayoutParams bp = new LinearLayout.LayoutParams(-1, -2); bp.setMargins(dp(12), 0, dp(12), 0); subBody.addView(box, bp);
        LinearLayout bar = Ui.hbox(c); bar.setPadding(dp(12), dp(10), dp(12), 0);
        bar.addView(r.button("Refresh", false, new View.OnClickListener() { public void onClick(View v) { loadLog(); } }), Ui.lp(c, -2, -2, 0, 0, 0, 8, 0));
        bar.addView(r.button("Copy log", false, new View.OnClickListener() { public void onClick(View v) {
            if (vLog != null) { copy("BITTI log", vLog.getText().toString()); UiHaptic.confirm(v); a.snack("Log copied"); } } }));
        subBody.addView(bar);
        loadLog();
    }
    private void copy(String label, String text) { ((ClipboardManager) c.getSystemService(Context.CLIPBOARD_SERVICE)).setPrimaryClip(ClipData.newPlainText(label, text)); }

    /** The last `lines` lines of engine.log (reads at most the last 12000 bytes). Blocking: call off the UI thread. */
    private static String readLogTail(Context c, int lines) {
        try {
            File d = c.getExternalFilesDir(null); File f = d == null ? null : new File(d, "engine.log");
            if (f == null || !f.exists()) return "No log yet.";
            RandomAccessFile r = new RandomAccessFile(f, "r"); long len = r.length(), from = Math.max(0, len - 12000); r.seek(from);
            byte[] b = new byte[(int) (len - from)]; r.readFully(b); r.close();
            String s = new String(b, "UTF-8"); String[] ls = s.split("\n"); StringBuilder sb = new StringBuilder();
            for (int i = Math.max(from > 0 ? 1 : 0, ls.length - lines); i < ls.length; i++) sb.append(ls[i]).append('\n');
            return sb.length() == 0 ? "No log yet." : sb.toString().trim();
        } catch (Throwable t) { return "Could not read the log: " + t.getMessage(); }
    }
    private void loadLog() {
        a.bg(new Runnable() { public void run() {
            final String fo = readLogTail(c, 80);
            a.post(new Runnable() { public void run() { if (vLog != null) vLog.setText(fo); } });
        } });
    }

    private static String fmtMin(int m) { return String.format(Locale.US, "%02d:%02d", (m / 60) % 24, m % 60); }
    private void schedule() {
        final TextView vS = val(), vE = val(), vNow = val();
        vS.setText(fmtMin(Prefs.scheduleStartMin(c))); vE.setText(fmtMin(Prefs.scheduleEndMin(c)));
        boolean on = Prefs.scheduleEnabled(c), inside = BittiService.inScheduleWindow(c);
        vNow.setText(!on ? "Schedule off" : inside ? "Downloads allowed" : "Held"); vNow.setTextColor(!on ? MainActivity.MUT : inside ? MainActivity.GRN : MainActivity.AMB);
        subBody.addView(section("Download window"));
        subBody.addView(group(
            switchRow("Use a schedule", "Download only inside the window below", on, new CompoundButton.OnCheckedChangeListener() { public void onCheckedChanged(CompoundButton b, boolean v) { Prefs.setScheduleEnabled(c, v); reopen(); } }),
            row("From", null, vS, new View.OnClickListener() { public void onClick(View v) { pickTime(true); } }),
            row("To", "An earlier end time means the window runs overnight", vE, new View.OnClickListener() { public void onClick(View v) { pickTime(false); } }),
            row("Right now", null, vNow, null)));
        subBody.addView(section("Days"));
        LinearLayout days = Ui.hbox(c); days.setPadding(dp(12), dp(4), dp(12), dp(4)); days.setWeightSum(7);
        String[] dn = {"M", "T", "W", "T", "F", "S", "S"}, full = {"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"};
        int mask = Prefs.scheduleDays(c);
        for (int i = 0; i < 7; i++) {
            final int bit = i; boolean sel = (mask & (1 << i)) != 0;
            TextView t = Ui.tv(c, dn[i], 14, sel ? Theme.ON_ACC : MainActivity.MUT, true); t.setGravity(Gravity.CENTER); t.setMinHeight(dp(44));
            t.setBackground(Ui.ripple(Ui.oval(sel ? MainActivity.ACC : MainActivity.SURF2), Theme.RIPPLE)); t.setClickable(true); t.setContentDescription(full[i] + (sel ? ", on" : ", off"));
            t.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { UiHaptic.toggle(v, (Prefs.scheduleDays(c) & (1 << bit)) == 0); Prefs.setScheduleDays(c, Prefs.scheduleDays(c) ^ (1 << bit)); reopen(); } });
            days.addView(t, new LinearLayout.LayoutParams(0, dp(44), 1f));
        }
        subBody.addView(days);
        subBody.addView(section("Outside the window"));
        subBody.addView(group(switchRow("Slow down instead of pausing", "Use the Turtle limits outside the window", Prefs.scheduleTurtleOutside(c), new CompoundButton.OnCheckedChangeListener() {
            public void onCheckedChanged(CompoundButton b, boolean v) { Prefs.setScheduleTurtleOutside(c, v); } })));
        subBody.addView(note("Torrents paused by the schedule resume by themselves when the window opens. Ones you paused yourself stay paused."));
    }
    private void pickTime(final boolean start) {
        int cur = start ? Prefs.scheduleStartMin(c) : Prefs.scheduleEndMin(c);
        android.app.TimePickerDialog d = new android.app.TimePickerDialog(c, Theme.dialogTheme(), new android.app.TimePickerDialog.OnTimeSetListener() {
            public void onTimeSet(android.widget.TimePicker tp, int h, int m) {
                int v = h * 60 + m;
                if (start) Prefs.setScheduleWindow(c, v, Prefs.scheduleEndMin(c)); else Prefs.setScheduleWindow(c, Prefs.scheduleStartMin(c), v);
                reopen();
            } }, cur / 60, cur % 60, android.text.format.DateFormat.is24HourFormat(c));
        d.show();
    }

    // ------------------------------------------------------------------ About (R15)
    private static String dateOf(long ms) { return ms <= 0 ? "—" : new SimpleDateFormat("d MMM yyyy, HH:mm", Locale.US).format(new Date(ms)); }
    private String engineVersion() {
        JSONObject st = BittiService.stats; String app = st == null ? "" : st.optString("app", "");
        return app.length() > 0 ? app : (BittiService.ready ? "Unknown" : "Not running");
    }
    private void about() {
        String ver = versionName(c); long code = versionCode(c);
        long installed = 0; try { installed = c.getPackageManager().getPackageInfo(c.getPackageName(), 0).lastUpdateTime; } catch (Throwable ignored) { }
        subBody.addView(section("BITTI"));
        subBody.addView(group(row("BITTI for Android", "Version " + ver + (code > 0 ? " (build " + code + ")" : ""), null, null), row("Crafted by", null, Ui.tv(c, "Manoj Bhat", 14, MainActivity.TXT, true), null),
            row("BITTI page", "nanumanojbhat.github.io/BITTI", null, new View.OnClickListener() { public void onClick(View v) { try { a.startActivity(new android.content.Intent(android.content.Intent.ACTION_VIEW, android.net.Uri.parse("https://nanumanojbhat.github.io/BITTI/"))); } catch (Throwable t) { a.snack("No browser found"); } } })));
        subBody.addView(section("This device"));
        TextView vEng = val(); vEng.setText(engineVersion());
        TextView vInst = val(); vInst.setText(dateOf(installed));
        TextView vAnd = val(); vAnd.setText(Build.VERSION.RELEASE + " (API " + Build.VERSION.SDK_INT + ")");
        TextView vDev = val(); vDev.setText((Build.MANUFACTURER + " " + Build.MODEL).trim());
        TextView vAbi = val(); vAbi.setText(Build.SUPPORTED_ABIS != null && Build.SUPPORTED_ABIS.length > 0 ? Build.SUPPORTED_ABIS[0] : "—");
        subBody.addView(group(row("Engine", null, vEng, null), row("Installed", null, vInst, null), row("Android", null, vAnd, null), row("Device", null, vDev, null), row("Architecture", null, vAbi, null)));
        subBody.addView(section("Support"));
        subBody.addView(group(
            row("Check for updates", "Installed " + ver, null, new View.OnClickListener() { public void onClick(View v) { Updater.run(a); } }),
            switchRow("Look for updates daily", "Asks GitHub for the newest version number, nothing else", Updater.auto(c), new CompoundButton.OnCheckedChangeListener() { public void onCheckedChanged(CompoundButton b, boolean on) { Updater.setAuto(c, on); } }),
            row("Update source", null, null, new View.OnClickListener() { public void onClick(View v) { Updater.askSource(a, false); } }),
            row("Copy diagnostics", "Version, device, settings summary and the last 80 log lines", null, new View.OnClickListener() { public void onClick(View v) { copyDiagnostics(v); } }),
            row("What's new", null, null, new View.OnClickListener() { public void onClick(View v) { textDialog("What's new", WHATS_NEW); } }),
            row("Open-source licences", null, null, new View.OnClickListener() { public void onClick(View v) { textDialog("Open-source licences", LICENCES); } })));
    }
    private void textDialog(String title, String body) {
        TextView t = Ui.tv(c, body, 14, MainActivity.TXT, false); t.setLineSpacing(0, 1.2f); t.setTextIsSelectable(true);
        HomeAppearance.Dlg.show(a, title, t, null, null, null, null);
    }

    private void copyDiagnostics(final View anchor) {
        final StringBuilder sb = new StringBuilder();
        long installed = 0; try { installed = c.getPackageManager().getPackageInfo(c.getPackageName(), 0).lastUpdateTime; } catch (Throwable ignored) { }
        sb.append("BITTI ").append(versionName(c)).append(" (build ").append(versionCode(c)).append(")\n");
        sb.append("Installed: ").append(dateOf(installed)).append('\n');
        sb.append("Device: ").append((Build.MANUFACTURER + " " + Build.MODEL).trim()).append(", Android ").append(Build.VERSION.RELEASE).append(" (API ").append(Build.VERSION.SDK_INT).append("), ")
          .append(Build.SUPPORTED_ABIS != null && Build.SUPPORTED_ABIS.length > 0 ? Build.SUPPORTED_ABIS[0] : "?").append('\n');
        JSONObject st = BittiService.stats;
        sb.append("Engine: ").append(engineVersion()).append(", ").append(BittiService.ready ? "running" : "not ready").append(", status: ").append(BittiService.status).append('\n');
        if (st != null) sb.append("Port ").append(st.optInt("port", 0)).append(", DHT nodes ").append(st.optInt("dhtNodes", -1)).append(", network ").append(st.optString("network", "")).append('\n');
        if (BittiService.policyReason != null && BittiService.policyReason.length() > 0) sb.append("Held: ").append(BittiService.policyReason).append('\n');
        try { int[] n = BittiService.counts(); sb.append("Torrents: ").append(n[0]).append(" total, ").append(n[1]).append(" downloading, ").append(n[2]).append(" seeding, ").append(n[3]).append(" paused, ").append(n[4]).append(" errors; connected seeds ").append(n[5]).append(", peers ").append(n[6]).append('\n'); } catch (Throwable ignored) { }
        sb.append("Settings: dl ").append(limit(Prefs.dl(c))).append(", ul ").append(limit(Prefs.ul(c))).append(", active ").append(Prefs.maxActive(c))
          .append(", wifiOnly ").append(Prefs.wifiOnly(c)).append(", dht ").append(Prefs.dht(c)).append(", encryptPrefer ").append(Prefs.encrypt(c)).append(", lsd ").append(Prefs.lsd(c))
          .append(", turtle ").append(Prefs.turtle(c)).append(", vpnGuard ").append(Prefs.vpnGuard(c)).append(", vpnLock ").append(Prefs.vpnBind(c)).append(", proxy ").append(Prefs.proxyType(c)).append(", offline ").append(Prefs.offline(c)).append(", chargingOnly ").append(Prefs.chargingOnly(c))
          .append(", lowBattery ").append(Prefs.pauseLowBattery(c)).append(", schedule ").append(Prefs.scheduleEnabled(c)).append(", minFreeMb ").append(Prefs.minFreeMb(c)).append('\n');
        sb.append("Network: publicTrackers ").append(HomeAppearance.Store.engBool(c, "addPublicTrackers", true)).append(", peersPerTorrent ").append(Prefs.maxPeers(c) > 0 ? String.valueOf(Prefs.maxPeers(c)) : "default")
          .append(", peersOverall ").append(Prefs.maxPeersGlobal(c) > 0 ? String.valueOf(Prefs.maxPeersGlobal(c)) : "default")
          .append(", metadataCache ").append(Prefs.metadataCache(c)).append(", upnp ").append(Prefs.upnp(c)).append(", natpmp ").append(Prefs.natpmp(c)).append(", connRate ").append(HomeAppearance.Store.engInt(c, "connRate", 40)).append('\n');
        sb.append("Interface: theme ").append(Theme.mode()).append(", systemAccent ").append(Theme.dynamicAccent()).append(", livePromote ").append(Prefs.livePromote(c))
          .append(", chipMode ").append(Prefs.chipMode(c)).append(", lockNames ").append(Prefs.lockNames(c)).append('\n');
        boolean batt = false; try { batt = ((android.os.PowerManager) c.getSystemService(Context.POWER_SERVICE)).isIgnoringBatteryOptimizations(c.getPackageName()); } catch (Throwable ignored) { }
        boolean notif = Build.VERSION.SDK_INT < 33 || c.checkSelfPermission("android.permission.POST_NOTIFICATIONS") == android.content.pm.PackageManager.PERMISSION_GRANTED;
        sb.append("Permissions: allFiles ").append(Prefs.hasAllFiles()).append(", batteryUnrestricted ").append(batt).append(", notifications ").append(notif).append('\n');
        sb.append("--- log (last 80 lines) ---\n");
        a.bg(new Runnable() { public void run() {
            final String text = sb.toString() + readLogTail(c, 80);
            a.post(new Runnable() { public void run() { copy("BITTI diagnostics", text); UiHaptic.confirm(anchor); a.snack("Diagnostics copied"); } });
        } });
    }
}
