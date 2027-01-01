// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.ServiceInfo;
import android.content.pm.ShortcutInfo;
import android.content.pm.ShortcutManager;
import android.graphics.drawable.Icon;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.NetworkRequest;
import android.net.wifi.WifiManager;
import android.os.StatFs;
import android.os.BatteryManager;
import android.os.Build;
import android.os.IBinder;
import android.os.PowerManager;
import android.os.SystemClock;
import org.json.JSONArray;
import org.json.JSONObject;
import java.io.BufferedReader;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.InputStreamReader;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.Inet4Address;
import java.net.Inet6Address;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.util.ArrayList;
import java.util.Calendar;
import java.util.Collections;
import java.util.Comparator;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.ThreadFactory;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicLong;

/**
 * Foreground service that owns the BITTI engine: it launches the native daemon (libbitti.so, a static arm64 build of the same
 * engine as BITTI for Windows), feeds it name resolution through the phone's own resolver, keeps it alive, enforces the
 * network / charger / battery policies and mirrors the engine's state into the notification, shortcuts and the quick-settings tile.
 */
public class BittiService extends Service {
    static final String ACTION_STOP = "com.manojbhat.bitti.STOP";
    static final String ACTION_PAUSE_ALL = "com.manojbhat.bitti.PAUSE_ALL";
    static final String ACTION_RESUME_ALL = "com.manojbhat.bitti.RESUME_ALL";
    static final String ACTION_TURTLE = "com.manojbhat.bitti.TURTLE";
    static final String ACTION_FOLDER = "com.manojbhat.bitti.FOLDER";
    /** Engine notification channel, and the two event channels (S6): "Finished" and "Problems" can be muted separately. CH_EVT is the retired shared channel; it is deleted at start. */
    static final String CH_SVC = "bitti_service", CH_DONE = "bitti_done", CH_ERR = "bitti_error", CH_EVT = "bitti_events";
    static final String GROUP_DONE = "bitti_done_group", GROUP_ERR = "bitti_error_group";
    static final String OPEN_EXTRA = "com.manojbhat.bitti.OPEN";
    static final int NID = 1, NID_SUMMARY = 2, NID_SUMMARY_ERR = 3;
    static final int HIST_MAX = 120;
    static final int LOW_BATTERY_ON = 15, LOW_BATTERY_OFF = 20;

    static volatile boolean running = false, ready = false;
    static volatile String status = "Starting engine…";
    static volatile String lastLog = "";
    static volatile JSONObject stats = null;
    static volatile JSONArray list = null;
    /** True while downloads are held by a policy (Wi-Fi only, charger only, low battery). */
    static volatile boolean policyPaused = false;
    /** Why downloads are held: "Waiting for Wi-Fi", "Waiting for charger", "Battery low", or "". */
    static volatile String policyReason = "";

    static volatile BittiService inst; // package-private: Report reads the version name
    private static volatile boolean bulkRpc = true;       // engine offers torrents.pauseAll / resumeAll
    private static volatile int pendingBulk = 0;          // 1 = pause all, 2 = resume all, applied when the engine is up
    private static final Object pollLock = new Object();
    private static final Object histLock = new Object();
    private static final float[] histDl = new float[HIST_MAX], histUl = new float[HIST_MAX];
    private static int histN = 0;
    private static final Set<String> errSeen = Collections.synchronizedSet(new HashSet<String>());
    private static final ExecutorService IO = Executors.newSingleThreadExecutor(new ThreadFactory() {
        public Thread newThread(Runnable r) { Thread t = new Thread(r, "bitti-svc-io"); t.setDaemon(true); return t; }
    });

    private volatile boolean stopping = false;
    private volatile Process proc;
    private Thread supervisor;
    private DnsProxy dns;
    private PowerManager.WakeLock wl;
    private volatile boolean fgStarted = false;
    private volatile boolean fgSuspended = false;     // foreground deliberately dropped because nothing is running
    private long fgIdleSince = 0; private boolean fgDeniedLogged = false;
    private BroadcastReceiver powerRcv;
    private boolean lowLatched = false;
    private int pollCount = 0;
    private String lastFgKey = "";
    private long lastFgAt = 0;
    private int lastShortcut = 0;
    private static final Set<String> pausedByPolicy = Collections.synchronizedSet(new HashSet<String>());
    private static final Set<String> seedDone = Collections.synchronizedSet(new HashSet<String>());
    private static volatile boolean vpnUp = false;
    private static volatile boolean lastEffTurtle = false;
    private volatile boolean lowStorageLatched = false;
    private volatile boolean reannouncePending = false;
    private volatile long lastReannounceAt = -100000;
    private String lastNetSig = null;
    private boolean netBaselined = false;
    private ConnectivityManager.NetworkCallback defCb, vpnCb;
    private WifiManager.MulticastLock mcast;

    @Override public IBinder onBind(Intent i) { return null; }

    @Override public void onCreate() {
        super.onCreate();
        inst = this;
        NotificationManager nm = (NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE);
        NotificationChannel c1 = new NotificationChannel(CH_SVC, "BITTI engine", NotificationManager.IMPORTANCE_LOW);
        c1.setDescription("Shows that BITTI is running, with live speeds and progress");
        c1.setShowBadge(false);
        c1.setSound(null, null);
        c1.enableVibration(false);
        nm.createNotificationChannel(c1);
        NotificationChannel c2 = new NotificationChannel(CH_DONE, "Finished", NotificationManager.IMPORTANCE_DEFAULT);
        c2.setDescription("A download finished, or seeding reached its limit");
        nm.createNotificationChannel(c2);
        NotificationChannel c3 = new NotificationChannel(CH_ERR, "Problems", NotificationManager.IMPORTANCE_DEFAULT);
        c3.setDescription("A download failed or needs attention");
        nm.createNotificationChannel(c3);
        // Channel settings cannot be changed once created, so the split needed new ids; drop the old shared one.
        try { nm.deleteNotificationChannel(CH_EVT); } catch (Throwable ignored) { }
        PowerManager pm = (PowerManager) getSystemService(Context.POWER_SERVICE);
        wl = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "bitti:engine");
        wl.setReferenceCounted(false);
        pausedByPolicy.addAll(Prefs.policySet(this));
        seedDone.addAll(Prefs.seedDoneSet(this));
        try { WifiManager wm = (WifiManager) getApplicationContext().getSystemService(Context.WIFI_SERVICE); mcast = wm.createMulticastLock("bitti:lsd"); mcast.setReferenceCounted(false); }
        catch (Throwable t) { dlog(this, "multicast lock unavailable: " + t); }
        registerNetworkWatchers();
        registerPowerWatcher();
        running = true; Prefs.p(this).edit().putBoolean("wasRunning", true).apply();
    }

    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        String act = intent == null ? null : intent.getAction();
        dlog(this, "onStartCommand action=" + act + " restart=" + (intent == null));
        // A service started with startForegroundService() must call startForeground() promptly, whatever the action is.
        if (!fgStarted) {
            fgSuspended = false;
            try {
                Notification n = baseNotification("Starting engine…");
                if (Build.VERSION.SDK_INT >= 34) startForeground(NID, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE);
                else startForeground(NID, n);
                fgStarted = true;
            } catch (Throwable t) {
                // e.g. a system restart that Android 12+ does not allow to go foreground; keep the engine running anyway.
                dlog(this, "startForeground refused: " + t);
            }
        }
        if (ACTION_STOP.equals(act)) {
            stopping = true;
            stopDaemon();
            stopForeground(true);
            closeScreens();
            stopSelf();
            return START_NOT_STICKY;
        }
        if (supervisor == null || !supervisor.isAlive()) {
            supervisor = new Thread(new Runnable() { public void run() { supervise(); } }, "bitti-supervisor");
            supervisor.start();
        }
        if (ACTION_PAUSE_ALL.equals(act)) bulkAsync(true);
        else if (ACTION_RESUME_ALL.equals(act)) bulkAsync(false);
        else if (ACTION_TURTLE.equals(act)) {
            final Context app = getApplicationContext();
            IO.execute(new Runnable() { public void run() { Prefs.setTurtle(app, !Prefs.turtle(app)); } });
        }
        return START_STICKY;
    }

    /** Quit from the notification while BITTI is open or in Recents: its screens go too, so nothing is left without an engine. */
    private void closeScreens() {
        try { for (android.app.ActivityManager.AppTask t : ((android.app.ActivityManager) getSystemService(Context.ACTIVITY_SERVICE)).getAppTasks()) t.finishAndRemoveTask(); } catch (Throwable ignored) { }
    }

    @Override public void onDestroy() {
        stopping = true;
        stopDaemon();
        running = false; ready = false; Prefs.p(this).edit().putBoolean("wasRunning", false).apply();
        try { ((NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE)).cancel(NID); } catch (Throwable ignored) { }   // an update that was already on its way
        Rpc.port = 0; Rpc.key = "";
        if (inst == this) inst = null;
        unregisterNetworkWatchers();
        try { if (powerRcv != null) unregisterReceiver(powerRcv); } catch (Throwable ignored) { }
        powerRcv = null;
        try { if (mcast != null && mcast.isHeld()) mcast.release(); } catch (Throwable ignored) { }
        if (dns != null) { dns.stop(); dns = null; }
        if (wl != null && wl.isHeld()) wl.release();
        try { SvcTile.poke(getApplicationContext()); SvcWidget.update(getApplicationContext(), true); } catch (Throwable ignored) { }   // tile and widget show "Stopped"
        super.onDestroy();
    }

    private void stopDaemon() {
        Process p = proc;
        if (p != null) {
            try { p.getOutputStream().close(); } catch (Exception ignored) { }   // engine exits when its stdin closes
            try { p.destroy(); } catch (Exception ignored) { }
        }
        ready = false;
    }

    /** True from restartEngine() until the new engine process answers; the UI may show "Restarting engine". */
    static volatile boolean restarting = false;
    private static volatile boolean restartRequested = false;

    /**
     * Stops the native engine process and lets the supervisor start a fresh one at once (no crash back-off), then re-applies the
     * preferences. Torrents are kept: the engine saves its state and reloads it. Async and safe on the UI thread; starts the
     * service first if it is not running. Use it after changing things that are only read at launch (port, LSD, UPnP, peer caps, save folder).
     */
    static void restartEngine(Context c) {
        final Context app = c.getApplicationContext();
        if (!running || inst == null) {
            try { app.startForegroundService(new Intent(app, BittiService.class)); } catch (Throwable t) { dlog(app, "restartEngine: cannot start service: " + t); }
            return;
        }
        final BittiService s = inst;
        restarting = true; restartRequested = true; status = "Restarting engine…";
        IO.execute(new Runnable() { public void run() { s.stopDaemon(); } });
    }

    // ------------------------------------------------------------------ static API for the UI, the tile and shortcuts
    /** Pauses every torrent. Async, safe on the UI thread. Starts the service first if it is not running. */
    static void pauseAll(Context c) { bulkFrom(c, true); }
    /** Resumes every paused torrent. Async, safe on the UI thread. Starts the service first if it is not running. */
    static void resumeAll(Context c) { bulkFrom(c, false); }

    private static void bulkFrom(Context c, boolean pause) {
        final Context app = c.getApplicationContext();
        if (!running) {
            pendingBulk = pause ? 1 : 2;
            try { app.startForegroundService(new Intent(app, BittiService.class).setAction(pause ? ACTION_PAUSE_ALL : ACTION_RESUME_ALL)); }
            catch (Throwable t) { dlog(app, "cannot start service: " + t); }
            return;
        }
        bulkAsync(pause);
    }

    private static void bulkAsync(final boolean pause) {
        IO.execute(new Runnable() { public void run() { try { bulkNow(pause); } catch (Throwable t) { lastLog = "bulk: " + t.getMessage(); } } });
    }

    private static void bulkNow(boolean pause) throws Exception {
        if (!Rpc.ready()) { pendingBulk = pause ? 1 : 2; return; }
        pendingBulk = 0;
        boolean done = false;
        if (bulkRpc) {
            try { Rpc.call(pause ? "torrents.pauseAll" : "torrents.resumeAll", null, 20000); done = true; }
            catch (Throwable t) { if (Rpc.isUnknownMethod(t)) bulkRpc = false; }
        }
        if (!done) {
            JSONArray ls = Rpc.array("torrents.list", null);
            for (int i = 0; i < ls.length(); i++) {
                JSONObject t = ls.getJSONObject(i); String s = t.optString("state");
                if (pause ? isRunningState(s) : s.equals("paused")) {
                    try { Rpc.call(pause ? "torrents.pause" : "torrents.resume", Rpc.id(t.getInt("id"))); } catch (Throwable ignored) { }
                }
            }
        }
        BittiService s = inst;
        if (s != null) s.pollOnce(false);
    }

    /** Re-reads engine state right now (list cache + notification) without waiting for the next tick. */
    static void kick() {
        final BittiService s = inst;
        if (s == null || !Rpc.ready()) return;
        IO.execute(new Runnable() { public void run() { s.pollOnce(false); } });
    }

    /** Pushes the current preferences (limits, turtle mode, ...) to the engine in the background. */
    static void applyAsync(final Context c) {
        final Context app = c.getApplicationContext();
        IO.execute(new Runnable() { public void run() {
            if (Rpc.ready()) { try { applyPrefsTo(app); } catch (Throwable t) { lastLog = "settings: " + t.getMessage(); } }
            BittiService s = inst; if (s != null && Rpc.ready()) s.pollOnce(false);
        } });
    }

    /** One torrent from the cached list, or null. */
    static JSONObject find(int id) {
        JSONArray ls = list;
        if (ls == null) return null;
        for (int i = 0; i < ls.length(); i++) {
            JSONObject t = ls.optJSONObject(i);
            if (t != null && t.optInt("id", Integer.MIN_VALUE) == id) return t;
        }
        return null;
    }

    /** Last up to 120 speed samples (one per ~1.5 s), oldest first: {dl[], ul[]} in bytes/s. */
    static float[][] history() {
        synchronized (histLock) {
            float[] d = new float[histN], u = new float[histN];
            System.arraycopy(histDl, 0, d, 0, histN);
            System.arraycopy(histUl, 0, u, 0, histN);
            return new float[][] { d, u };
        }
    }
    private static void pushHistory(double dl, double ul) {
        synchronized (histLock) {
            if (histN == HIST_MAX) {
                System.arraycopy(histDl, 1, histDl, 0, HIST_MAX - 1);
                System.arraycopy(histUl, 1, histUl, 0, HIST_MAX - 1);
                histN--;
            }
            histDl[histN] = (float) Math.max(0, dl); histUl[histN] = (float) Math.max(0, ul); histN++;
        }
    }

    /** {total, downloading, seeding, paused, errored, connectedSeeds, connectedPeers} from the cached list. */
    static int[] counts() { return countsOf(list); }
    static int[] countsOf(JSONArray ls) {
        int[] r = new int[7];
        if (ls == null) return r;
        r[0] = ls.length();
        for (int i = 0; i < ls.length(); i++) {
            JSONObject t = ls.optJSONObject(i); if (t == null) continue;
            String s = t.optString("state");
            if (s.equals("downloading") || s.equals("metadata")) r[1]++;
            else if (s.equals("seeding")) r[2]++;
            else if (s.equals("paused")) r[3]++;
            else if (s.equals("error") || t.optString("error").length() > 0) r[4]++;
            r[5] += Math.max(0, t.optInt("seeds"));
            r[6] += Math.max(0, t.optInt("peers"));
        }
        return r;
    }

    private static boolean isRunningState(String s) {
        return s.equals("downloading") || s.equals("metadata") || s.equals("seeding") || s.equals("queued") || s.equals("checking");
    }

    /** True when at least one torrent is running (downloading, seeding, queued, ...). */
    static boolean anyRunning() {
        JSONArray ls = list;
        if (!running || ls == null) return false;
        for (int i = 0; i < ls.length(); i++) { JSONObject t = ls.optJSONObject(i); if (t != null && isRunningState(t.optString("state"))) return true; }
        return false;
    }

    static String speed(double b) {
        if (b < 0) b = 0;
        String[] u = {"B", "KB", "MB", "GB", "TB"}; int i = 0;
        while (b >= 1024 && i < u.length - 1) { b /= 1024; i++; }
        if (i == 0) return (long) b + " B/s";
        return String.format(Locale.US, b >= 100 ? "%.0f %s/s" : b >= 10 ? "%.1f %s/s" : "%.2f %s/s", b, u[i]);
    }
    static String size(double b) {
        if (b < 0) b = 0;
        String[] u = {"B", "KB", "MB", "GB", "TB"}; int i = 0;
        while (b >= 1024 && i < u.length - 1) { b /= 1024; i++; }
        if (i == 0) return (long) b + " B";
        return String.format(Locale.US, b >= 100 ? "%.0f %s" : b >= 10 ? "%.1f %s" : "%.2f %s", b, u[i]);
    }
    private static String cut(String s, int n) { return s == null ? "" : s.length() <= n ? s : s.substring(0, n - 1) + "…"; }

    // ------------------------------------------------------------------ supervisor loop
    private void supervise() {
        int crashes = 0;
        while (!stopping) {
            long t0 = System.currentTimeMillis();
            try { runDaemon(); } catch (Throwable t) { status = "Engine error: " + t.getMessage(); lastLog = String.valueOf(t); dlog(this, "error " + t); }
            ready = false; Rpc.port = 0; Rpc.key = "";
            if (stopping) break;
            if (restartRequested) {                                   // deliberate restart: no crash counting, short pause so the port is free
                restartRequested = false; crashes = 0;
                status = "Restarting engine…";
                update(status);
                try { Thread.sleep(600); } catch (InterruptedException e) { break; }
                continue;
            }
            if (System.currentTimeMillis() - t0 < 15000) crashes++; else crashes = 0;
            status = "Engine stopped, restarting…";
            update(status);
            try { Thread.sleep(Math.min(30000, 2000 + crashes * 3000)); } catch (InterruptedException e) { break; }
        }
    }

    private static int freePort() throws Exception {
        ServerSocket s = new ServerSocket(0, 1, InetAddress.getByName("127.0.0.1"));
        int p = s.getLocalPort(); s.close(); return p;
    }

    static void dlog(Context c, String m) {
        android.util.Log.e("BITTIDBG", m);
        try {
            File d = c.getExternalFilesDir(null); if (d == null) return;
            File f = new File(d, "engine.log"); boolean more = f.length() < 1 << 20; // starts over at 1 MB instead of growing for ever
            try (java.io.Writer w = new java.io.OutputStreamWriter(new java.io.FileOutputStream(f, more), "UTF-8")) { w.write(new java.text.SimpleDateFormat("HH:mm:ss", java.util.Locale.ROOT).format(new java.util.Date()) + " " + m + "\n"); }
        } catch (Throwable ignored) { }
    }

    private void runDaemon() throws Exception {
        restartRequested = false;
        File lib = new File(getApplicationInfo().nativeLibraryDir, "libbitti.so");
        dlog(this, "lib=" + lib + " exists=" + lib.exists() + " exec=" + lib.canExecute());
        if (!lib.exists()) { status = "Engine file missing"; lastLog = lib.getPath(); update(status); Thread.sleep(10000); return; }
        File data = new File(getFilesDir(), "engine"); data.mkdirs();
        int rpc = freePort();
        String save = Prefs.saveDir(this);
        new File(save).mkdirs();
        if (dns == null) { dns = new DnsProxy(getApplicationContext()); dns.start(); }
        ProcessBuilder pb = new ProcessBuilder(lib.getPath(), "--data", data.getPath(), "--save", save, "--rpc", String.valueOf(rpc),
                "--port", String.valueOf(Prefs.btPort(this)), "--dns", "127.0.0.1:" + dns.port);
        if (Prefs.lsd(this)) pb.command().add("--lsd");
        // UPnP / NAT-PMP only make sense on Wi-Fi: skip them when the user switched them off or the active network is mobile data
        if (!(Prefs.upnp(this) || Prefs.natpmp(this)) || onMobileOnly(this)) pb.command().add("--no-upnp");
        if (Prefs.maxPeers(this) > 0) { pb.command().add("--max-peers"); pb.command().add(String.valueOf(Prefs.maxPeers(this))); }
        if (Prefs.maxPeersGlobal(this) > 0) { pb.command().add("--max-global"); pb.command().add(String.valueOf(Prefs.maxPeersGlobal(this))); }
        seedDhtFile(data);
        if (Prefs.vpnBind(this) || Prefs.proxyType(this) > 0) pb.environment().put("BITTI_HOLD", "1");   // nothing leaves until applyPrefs() has named the VPN / proxy
        if (Prefs.offline(this)) pb.environment().put("BITTI_OFFLINE", "1");
        pb.environment().put("GLIBC_TUNABLES", "glibc.pthread.rseq=0");
        pb.directory(data);
        pb.redirectErrorStream(true);
        dlog(this, "start " + pb.command());
        final Process p = pb.start();
        proc = p;
        final int rpcPort = rpc; final File keyFile = new File(data, "rpc.key");
        Thread rd = new Thread(new Runnable() {
            public void run() {
                try {
                    BufferedReader br = new BufferedReader(new InputStreamReader(p.getInputStream(), "UTF-8"));
                    String line;
                    while ((line = br.readLine()) != null) {
                        if (line.startsWith("READY")) {
                            Rpc.key = readFile(keyFile).trim(); Rpc.port = rpcPort; ready = true; restarting = false;
                            status = "Running";
                            applyPrefs();
                            int pb2 = pendingBulk;
                            if (pb2 != 0) bulkAsync(pb2 == 1);
                        } else if (line.startsWith("EVENT\t")) {
                            String[] f = line.split("\t", 3);
                            if (f.length >= 3) onEvent(f[1], f[2]);
                        } else if (line.length() > 0) {
                            lastLog = line; dlog(BittiService.this, "out: " + line);
                        }
                    }
                } catch (Throwable ignored) { }
            }
        }, "bitti-engine-out");
        rd.setDaemon(true); rd.start();

        int tick = 0;
        while (!stopping) {
            try { dlog(this, "exit " + p.exitValue()); break; } catch (IllegalThreadStateException alive) { /* still running */ }
            try { Thread.sleep(1500); } catch (InterruptedException e) { break; }
            if (!ready) { if (++tick > 40) { status = "Engine did not start"; update(status); p.destroy(); } continue; }
            pollOnce(true);
        }
        try { p.destroy(); } catch (Exception ignored) { }
    }

    /** True when the active network is cellular without Wi-Fi underneath (so port mapping is pointless). */
    static boolean onMobileOnly(Context c) {
        try {
            ConnectivityManager cm = (ConnectivityManager) c.getSystemService(Context.CONNECTIVITY_SERVICE);
            Network n = cm.getActiveNetwork();
            NetworkCapabilities nc = n == null ? null : cm.getNetworkCapabilities(n);
            return nc != null && nc.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR) && !nc.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)
                    && !nc.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET);
        } catch (Throwable t) { return false; }
    }

    /**
     * SOURCES_PLAN WP1: if the APK ships a bootstrap routing table as the asset "dht.dat" and the engine has none yet, copy it so the
     * first launch does not start from zero DHT nodes. Does nothing (and costs nothing) when there is no such asset; build.sh does not
     * package assets today, so the lead must add `-A <assets dir>` to the aapt line to use this.
     */
    private void seedDhtFile(File data) {
        try {
            File dst = new File(data, "dht.dat");
            if (dst.exists() && dst.length() > 0) return;
            try (java.io.InputStream in = getAssets().open("dht.dat"); java.io.FileOutputStream out = new java.io.FileOutputStream(dst)) {
                byte[] b = new byte[8192]; int n;
                while ((n = in.read(b)) > 0) out.write(b, 0, n);
            }
            dlog(this, "seeded dht.dat from assets");
        } catch (java.io.FileNotFoundException ignored) {                   // no asset: normal
        } catch (Throwable t) { dlog(this, "dht seed: " + t); }
    }

    private static String readFile(File f) {
        try (FileInputStream in = new FileInputStream(f)) {
            ByteArrayOutputStream bo = new ByteArrayOutputStream(); byte[] b = new byte[512]; int n;
            while ((n = in.read(b)) > 0) bo.write(b, 0, n);
            return bo.toString("UTF-8");
        } catch (Exception e) { return ""; }
    }

    static void applyPrefsTo(Context c) throws Exception {
        boolean turtle = effectiveTurtle(c);
        lastEffTurtle = turtle;
        JSONObject s = new JSONObject();
        s.put("downloadDir", Prefs.saveDir(c)).put("dlLimit", turtle ? Prefs.turtleDl(c) : Prefs.dl(c)).put("ulLimit", turtle ? Prefs.turtleUl(c) : Prefs.ul(c))
         .put("maxActiveDownloads", Prefs.maxActive(c))
         .put("dht", Prefs.dht(c)).put("pex", true).put("utp", true).put("encryption", Prefs.encrypt(c) ? 1 : 2);
        // SOURCES_PLAN WP1: peer discovery switches. Port mapping is off on mobile data and re-sent when the network changes
        // (onNetworkEvent -> applyAsync). The engine ignores keys it does not know, so the newer ones are safe to send on an older engine.
        boolean mobile = onMobileOnly(c);
        s.put("webrtc", Prefs.webrtc(c)); s.put("lsd", Prefs.lsd(c)).put("upnp", Prefs.upnp(c) && !mobile).put("natpmp", Prefs.natpmp(c) && !mobile);
        s.put("bindAdapter", vpnSpec(c)).put("killSwitch", true).put("offline", Prefs.offline(c)).put("dnsFallback", Prefs.dnsFallback(c));
        s.put("proxyType", Prefs.proxyType(c)).put("proxyHost", Prefs.proxyHost(c)).put("proxyPort", Prefs.proxyPort(c)).put("proxyUser", Prefs.proxyUser(c)).put("proxyPass", Prefs.proxyPass(c))
         .put("proxyPeers", true).put("proxyTrackers", true).put("proxyStrict", true);
        if (Prefs.maxPeers(c) > 0) s.put("maxPeersPerTorrent", Prefs.maxPeers(c));
        if (Prefs.maxPeersGlobal(c) > 0) s.put("maxPeersGlobal", Prefs.maxPeersGlobal(c));
        Rpc.call("settings.set", s);
    }
    private void applyPrefs() { try { applyPrefsTo(this); } catch (Throwable t) { lastLog = "settings: " + t.getMessage(); } }

    // ------------------------------------------------------------------ idle auto-quit
    private static volatile int uiStarted = 0;
    private long idleSince = 0; private int idleDbg = 0;
    /** Called by the activities' onStart/onStop so the service knows whether BITTI is on screen. */
    static void uiVisible(boolean visible) { uiStarted = Math.max(0, uiStarted + (visible ? 1 : -1)); }

    /** Shuts BITTI down when nothing is downloading, seeding or waiting and the app has been off screen for the configured time. */
    private void checkIdleQuit(JSONArray ls, int active) {
        try {
            boolean queued = false;
            for (int i = 0; i < ls.length(); i++) if ("queued".equals(ls.getJSONObject(i).optString("state"))) { queued = true; break; }
            boolean busy = active > 0 || queued || policyPaused || restarting || !ready;
            if (busy || uiStarted > 0 || !Prefs.autoQuit(this)) {
                if (idleSince != 0 || ++idleDbg % 20 == 0) dlog(this, "idle reset: active=" + active + " queued=" + queued + " policy=" + policyPaused + "(" + policyReason + ") restarting=" + restarting + " ready=" + ready + " ui=" + uiStarted + " auto=" + Prefs.autoQuit(this));
                idleSince = 0; return;
            }
            long now = SystemClock.elapsedRealtime();
            if (idleSince == 0) { idleSince = now; return; }
            if (now - idleSince < Prefs.autoQuitMin(this) * 60000L) return;
            dlog(this, "idle auto-quit after " + ((now - idleSince) / 1000) + "s");
            stopping = true;
            stopDaemon();
            stopForeground(true);
            stopSelf();
        } catch (Throwable t) { dlog(this, "idleQuit: " + t); }
    }

    // ------------------------------------------------------------------ polling, policy, notification
    private void pollOnce(boolean sample) {
        synchronized (pollLock) {
            try {
                JSONObject st = (JSONObject) Rpc.call("stats", null, 6000);
                JSONArray ls = Rpc.array("torrents.list", null);
                stats = st; list = ls;
                if (sample) pushHistory(st.optDouble("dlRate"), st.optDouble("ulRate"));
                boolean ch = enforcePolicy(ls);
                if (enforceSeeding(ls)) ch = true;
                if (ch) { ls = Rpc.array("torrents.list", null); list = ls; }
                if (effectiveTurtle(this) != lastEffTurtle) applyPrefs();      // schedule window opened/closed
                maybeReannounce(ls);
                syncMulticast();
                int active = 0;
                for (int i = 0; i < ls.length(); i++) {
                    String s = ls.getJSONObject(i).optString("state");
                    if (s.equals("downloading") || s.equals("metadata") || s.equals("checking") || s.equals("seeding")) active++;
                }
                boolean hold = active > 0;
                checkIdleQuit(ls, active);
                syncForeground(ls, active);
                if (hold && !wl.isHeld()) wl.acquire();
                if (!hold && wl.isHeld()) wl.release();
                notifyErrors(ls);
                if (sample && ++pollCount % 10 == 0) cleanSummary();
                refreshNotification(st, ls);
                syncSurfaces();
                status = policyPaused ? policyReason : "↓ " + speed(st.optDouble("dlRate")) + "   ↑ " + speed(st.optDouble("ulRate")) + "   · " + active + " active, " + ls.length() + " total";
            } catch (Throwable t) { lastLog = "poll: " + t.getMessage(); }
        }
    }

    // ---- policies: VPN guard, Wi-Fi only, schedule, low storage, charger only, low battery.
    // Only torrents this service paused are ever resumed by it, so user-paused torrents stay paused.
    private String computePolicy(JSONArray ls) {
        if (Prefs.vpnGuard(this) && !vpnUp || Prefs.vpnBind(this) && vpnNetwork(this) == null) return "VPN disconnected";   // the lock always keeps this pause as its second layer
        try {
            if (Prefs.wifiOnly(this) && !unmeteredAvailable()) return "Waiting for Wi-Fi";
        } catch (Throwable ignored) { }
        if (Prefs.scheduleEnabled(this) && !Prefs.scheduleTurtleOutside(this) && !inScheduleWindow(this)) return "Outside schedule";
        if (lowStorage(ls)) return "Low storage";
        boolean needCharge = Prefs.chargingOnly(this), needBat = Prefs.pauseLowBattery(this);
        if (!needCharge && !needBat) { lowLatched = false; return ""; }
        boolean charging = false; int pct = 100;
        try {
            Intent b = registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
            if (b != null) {
                int plugged = b.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0);
                int bs = b.getIntExtra(BatteryManager.EXTRA_STATUS, -1);
                charging = plugged != 0 || bs == BatteryManager.BATTERY_STATUS_CHARGING || bs == BatteryManager.BATTERY_STATUS_FULL;
                int lv = b.getIntExtra(BatteryManager.EXTRA_LEVEL, -1), sc = b.getIntExtra(BatteryManager.EXTRA_SCALE, 100);
                if (lv >= 0 && sc > 0) pct = lv * 100 / sc;
            }
        } catch (Throwable ignored) { }
        if (needCharge && !charging) return "Waiting for charger";
        if (needBat) {
            int floor = Prefs.batteryFloor(this);
            if (charging || pct >= floor + 5) lowLatched = false;
            else if (pct < floor) lowLatched = true;      // hysteresis: resume 5 points above the floor, so it does not flap
            if (lowLatched) return "Battery low";
        } else lowLatched = false;
        return "";
    }

    /** Which torrents a given hold reason pauses. Low storage only stops things that write; seeding keeps going. */
    private static boolean holdsState(String reason, String state) {
        if (reason.equals("Low storage")) return state.equals("downloading") || state.equals("metadata") || state.equals("queued");
        return isRunningState(state);
    }

    /** True while there is a torrent that still needs disk space. */
    private static boolean anyDownloading(JSONArray ls) {
        if (ls == null) return false;
        for (int i = 0; i < ls.length(); i++) {
            JSONObject t = ls.optJSONObject(i); if (t == null) continue;
            String s = t.optString("state");
            if (s.equals("downloading") || s.equals("metadata") || s.equals("queued")) return true;
        }
        return false;
    }

    /** Free megabytes on the save volume, or -1 when unknown. */
    static long freeMb(Context c) {
        try {
            File d = new File(Prefs.saveDir(c));
            while (d != null && !d.exists()) d = d.getParentFile();
            if (d == null) return -1;
            return new StatFs(d.getPath()).getAvailableBytes() / (1024 * 1024);
        } catch (Throwable t) { return -1; }
    }

    private boolean lowStorage(JSONArray ls) {
        int min = Prefs.minFreeMb(this);
        if (min <= 0) { lowStorageLatched = false; return false; }
        long free = freeMb(this);
        if (free < 0) return lowStorageLatched;
        if (lowStorageLatched) {
            if (free >= min + Math.max(50, min / 10)) lowStorageLatched = false;      // hysteresis so it does not flap at the threshold
        } else if (free < min && (anyDownloading(ls) || !pausedByPolicy.isEmpty())) lowStorageLatched = true;
        return lowStorageLatched;
    }

    /** Returns true when it changed any torrent's state. */
    private boolean enforcePolicy(JSONArray ls) {
        String reason = computePolicy(ls);
        policyReason = reason; policyPaused = reason.length() > 0;
        boolean changed = false;
        Set<String> wifiOver = Prefs.wifiOverride(this);
        try {
            if (reason.length() > 0) {
                for (int i = 0; i < ls.length(); i++) {
                    JSONObject t = ls.getJSONObject(i);
                    if (reason.equals("Waiting for Wi-Fi") && wifiOver.contains(keyOf(t))) {      // per-torrent "allow on mobile data"
                        if (pausedByPolicy.remove(keyOf(t)) && t.optString("state").equals("paused")) { try { Rpc.call("torrents.resume", Rpc.id(t.getInt("id"))); changed = true; } catch (Throwable ignored) { } Prefs.setPolicySet(this, pausedByPolicy); }
                        continue;
                    }
                    if (!holdsState(reason, t.optString("state"))) continue;      // already paused (maybe by the user): leave it alone and do not own it
                    try {
                        Rpc.call("torrents.pause", Rpc.id(t.getInt("id")));
                        pausedByPolicy.add(keyOf(t)); changed = true;
                    } catch (Throwable ignored) { }
                }
                if (changed) Prefs.setPolicySet(this, pausedByPolicy);
            } else if (!pausedByPolicy.isEmpty()) {
                for (int i = 0; i < ls.length(); i++) {
                    JSONObject t = ls.getJSONObject(i);
                    if (pausedByPolicy.contains(keyOf(t)) && t.optString("state").equals("paused")) {
                        try { Rpc.call("torrents.resume", Rpc.id(t.getInt("id"))); changed = true; } catch (Throwable ignored) { }
                    }
                }
                pausedByPolicy.clear();
                Prefs.setPolicySet(this, pausedByPolicy);
            }
        } catch (Throwable t) { lastLog = "policy: " + t.getMessage(); }
        return changed;
    }

    // ---- schedule
    /** True when "now" is inside the allowed window (or the schedule is off). */
    static boolean inScheduleWindow(Context c) {
        if (!Prefs.scheduleEnabled(c)) return true;
        int start = Prefs.scheduleStartMin(c), end = Prefs.scheduleEndMin(c), days = Prefs.scheduleDays(c);
        Calendar cal = Calendar.getInstance();
        int now = cal.get(Calendar.HOUR_OF_DAY) * 60 + cal.get(Calendar.MINUTE);
        int today = (cal.get(Calendar.DAY_OF_WEEK) + 5) % 7;              // Monday = 0 ... Sunday = 6
        int yesterday = (today + 6) % 7;
        if (start == end) return (days & (1 << today)) != 0;              // all day, on the chosen days
        if (start < end) return now >= start && now < end && (days & (1 << today)) != 0;
        if (now >= start) return (days & (1 << today)) != 0;              // evening part of an overnight window
        if (now < end) return (days & (1 << yesterday)) != 0;             // morning part belongs to the day it started on
        return false;
    }
    /** Turtle limits apply when the user switched turtle on, or when the schedule says "turtle outside the window". */
    static boolean effectiveTurtle(Context c) {
        if (Prefs.turtle(c)) return true;
        return Prefs.scheduleEnabled(c) && Prefs.scheduleTurtleOutside(c) && !inScheduleWindow(c);
    }

    // ---- seeding rules: pause (never delete) a seeding torrent that reached the ratio or time limit; once per torrent
    private boolean enforceSeeding(JSONArray ls) {
        float ratioLim = Prefs.seedRatioLimit(this); int minLim = Prefs.seedMinutes(this);
        boolean changed = false;
        try {
            // forget torrents that no longer exist
            if (ls.length() > 0 && !seedDone.isEmpty()) {
                Set<String> present = new HashSet<String>();
                for (int i = 0; i < ls.length(); i++) present.add(keyOf(ls.getJSONObject(i)));
                if (seedDone.retainAll(present)) Prefs.setSeedDoneSet(this, seedDone);
            }
            if (ratioLim <= 0 && minLim <= 0) return false;
            long nowSec = System.currentTimeMillis() / 1000;
            for (int i = 0; i < ls.length(); i++) {
                JSONObject t = ls.getJSONObject(i);
                if (!t.optString("state").equals("seeding")) continue;
                String k = keyOf(t);
                if (seedDone.contains(k)) continue;
                double ratio = t.optDouble("ratio", 0);
                long done = t.optLong("completedTime", 0);
                boolean byRatio = ratioLim > 0 && ratio >= ratioLim;
                boolean byTime = minLim > 0 && done > 0 && (nowSec - done) / 60 >= minLim;
                if (!byRatio && !byTime) continue;
                try {
                    Rpc.call("torrents.pause", Rpc.id(t.getInt("id")));
                    seedDone.add(k); changed = true;
                    Prefs.setSeedDoneSet(this, seedDone);
                    if (Prefs.notifyDone(this))
                        postEvent(12000 + Math.abs(k.hashCode() % 3000), false, "Finished seeding", t.optString("name"),
                                "Ratio " + String.format(Locale.US, "%.2f", ratio) + " · uploaded " + size(t.optDouble("uploaded", 0)) + (byRatio ? "" : " · time limit reached"), t.optInt("id", -1), false);
                } catch (Throwable ignored) { }
            }
        } catch (Throwable t) { lastLog = "seed rules: " + t.getMessage(); }
        return changed;
    }

    /** Charger plugged/unplugged and battery low/okay re-run the policy at once instead of waiting for the next poll. */
    private void registerPowerWatcher() {
        try {
            powerRcv = new BroadcastReceiver() { @Override public void onReceive(Context c, Intent i) { kick(); } };
            IntentFilter f = new IntentFilter();
            f.addAction(Intent.ACTION_POWER_CONNECTED); f.addAction(Intent.ACTION_POWER_DISCONNECTED);
            f.addAction(Intent.ACTION_BATTERY_LOW); f.addAction(Intent.ACTION_BATTERY_OKAY);
            if (Build.VERSION.SDK_INT >= 33) registerReceiver(powerRcv, f, Context.RECEIVER_NOT_EXPORTED); else registerReceiver(powerRcv, f);
        } catch (Throwable t) { dlog(this, "power watcher: " + t); }
    }

    /**
     * Android 15 (API 35) calls this when a foreground service type with a time limit (dataSync, mediaProcessing) runs out. BITTI's type is
     * specialUse, which has no limit, so this should never fire; it is here as a safety net: leave foreground and start a fresh foreground
     * service a moment later (the engine and its torrents are kept; only the foreground session is renewed).
     */
    @Override public void onTimeout(int startId, int fgsType) {
        dlog(this, "onTimeout startId=" + startId + " type=" + fgsType);
        try { stopForeground(Service.STOP_FOREGROUND_REMOVE); } catch (Throwable ignored) { }
        fgStarted = false; fgSuspended = false;
        final Context app = getApplicationContext();
        new android.os.Handler(android.os.Looper.getMainLooper()).postDelayed(new Runnable() { public void run() {
            try { app.startForegroundService(new Intent(app, BittiService.class)); } catch (Throwable t) { dlog(app, "onTimeout restart refused: " + t); }
        } }, 1500);
    }

    /**
     * Foreground only while something downloads, seeds, is queued or is held by a rule (so a rule can resume it). After 20 s of nothing
     * the foreground state and its notification are dropped; the next activity brings them back (may be refused in the background
     * on Android 12+; it is retried on every poll).
     */
    private void syncForeground(JSONArray ls, int active) {
        try {
            boolean queued = false;
            for (int i = 0; i < ls.length(); i++) if ("queued".equals(ls.getJSONObject(i).optString("state"))) { queued = true; break; }
            boolean need = active > 0 || queued || (policyPaused && !pausedByPolicy.isEmpty()) || restarting || !ready || stopping;
            long now = SystemClock.elapsedRealtime();
            if (need) {
                fgIdleSince = 0;
                if (fgSuspended) {
                    try {
                        Notification n = baseNotification("BITTI");
                        if (Build.VERSION.SDK_INT >= 34) startForeground(NID, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE); else startForeground(NID, n);
                        fgStarted = true; fgSuspended = false; fgDeniedLogged = false; lastFgKey = "";
                    } catch (Throwable t) { if (!fgDeniedLogged) { fgDeniedLogged = true; dlog(this, "foreground restore refused: " + t); } }
                }
            } else if (fgStarted && !fgSuspended) {
                if (fgIdleSince == 0) fgIdleSince = now;
                else if (now - fgIdleSince > 20000) {
                    fgSuspended = true; fgStarted = false; fgIdleSince = 0;
                    stopForeground(Service.STOP_FOREGROUND_REMOVE);
                    dlog(this, "idle: foreground dropped");
                }
            }
        } catch (Throwable t) { dlog(this, "syncForeground: " + t); }
    }

    // ---- network awareness: VPN state, Wi-Fi/mobile changes, multicast lock, re-announce
    private void registerNetworkWatchers() {
        try {
            final ConnectivityManager cm = (ConnectivityManager) getSystemService(Context.CONNECTIVITY_SERVICE);
            vpnUp = scanVpn(cm);
            vpnCb = new ConnectivityManager.NetworkCallback() {
                @Override public void onAvailable(Network n) { onNetworkEvent(true); }
                @Override public void onLost(Network n) { onNetworkEvent(true); }
                @Override public void onLinkPropertiesChanged(Network n, android.net.LinkProperties lp) { onNetworkEvent(true); }   // same VPN, new address
                @Override public void onCapabilitiesChanged(Network n, NetworkCapabilities nc) { onNetworkEvent(false); }
            };
            cm.registerNetworkCallback(new NetworkRequest.Builder().addTransportType(NetworkCapabilities.TRANSPORT_VPN)
                    .removeCapability(NetworkCapabilities.NET_CAPABILITY_NOT_VPN).build(), vpnCb);
            defCb = new ConnectivityManager.NetworkCallback() {
                @Override public void onAvailable(Network n) { onNetworkEvent(false); }
                @Override public void onLost(Network n) { onNetworkEvent(false); }
                @Override public void onCapabilitiesChanged(Network n, NetworkCapabilities nc) { onNetworkEvent(false); }
            };
            cm.registerDefaultNetworkCallback(defCb);
        } catch (Throwable t) { dlog(this, "network watchers: " + t); }
    }
    private void unregisterNetworkWatchers() {
        try {
            ConnectivityManager cm = (ConnectivityManager) getSystemService(Context.CONNECTIVITY_SERVICE);
            if (vpnCb != null) cm.unregisterNetworkCallback(vpnCb);
            if (defCb != null) cm.unregisterNetworkCallback(defCb);
        } catch (Throwable ignored) { }
        vpnCb = null; defCb = null;
    }

    private String lastVpnSpec = "";
    /** The VPN this app really uses, or null. A VPN that leaves BITTI out (split tunnelling) does not count. */
    static Network vpnNetwork(Context c) {
        try {
            ConnectivityManager cm = (ConnectivityManager) c.getSystemService(Context.CONNECTIVITY_SERVICE);
            Network n = cm.getActiveNetwork(); NetworkCapabilities nc = n == null ? null : cm.getNetworkCapabilities(n);
            return nc != null && nc.hasTransport(NetworkCapabilities.TRANSPORT_VPN) ? n : null;
        } catch (Throwable t) { return null; }
    }
    /** What the engine binds to: "" = lock off, "vpn=" = lock on but no VPN (blocked), else interface#connection=addresses. The connection number changes on every reconnect. */
    static String vpnSpec(Context c) {
        if (!Prefs.vpnBind(c)) return "";
        try {
            Network n = vpnNetwork(c); if (n == null) return "vpn=";
            android.net.LinkProperties lp = ((ConnectivityManager) c.getSystemService(Context.CONNECTIVITY_SERVICE)).getLinkProperties(n); if (lp == null) return "vpn=";
            StringBuilder sb = new StringBuilder();
            for (android.net.LinkAddress la : lp.getLinkAddresses()) {
                InetAddress a = la.getAddress(); if (a == null || a.isLinkLocalAddress() || a.isLoopbackAddress()) continue;
                String h = a.getHostAddress(); int z = h.indexOf('%'); sb.append(sb.length() > 0 ? "," : "").append(z > 0 ? h.substring(0, z) : h);
            }
            return (lp.getInterfaceName() == null ? "vpn" : lp.getInterfaceName()) + "#" + n.getNetworkHandle() + "=" + sb;
        } catch (Throwable t) { return "vpn="; }
    }

    private static boolean scanVpn(ConnectivityManager cm) {
        try {
            for (Network n : cm.getAllNetworks()) {
                NetworkCapabilities nc = cm.getNetworkCapabilities(n);
                if (nc != null && nc.hasTransport(NetworkCapabilities.TRANSPORT_VPN)) return true;
            }
        } catch (Throwable ignored) { }
        return false;
    }

    /** Signature of the default network, so only a real Wi-Fi/mobile/VPN switch (not every capability tweak) counts as a change. */
    private String netSignature(ConnectivityManager cm) {
        try {
            Network n = cm.getActiveNetwork();
            if (n == null) return "none";
            NetworkCapabilities nc = cm.getNetworkCapabilities(n);
            StringBuilder sb = new StringBuilder(n.toString());
            if (nc != null) {
                if (nc.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)) sb.append("W");
                if (nc.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR)) sb.append("C");
                if (nc.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)) sb.append("E");
                if (nc.hasTransport(NetworkCapabilities.TRANSPORT_VPN)) sb.append("V");
            }
            return sb.toString();
        } catch (Throwable t) { return "?"; }
    }

    private void onNetworkEvent(boolean vpnEvent) {
        try {
            ConnectivityManager cm = (ConnectivityManager) getSystemService(Context.CONNECTIVITY_SERVICE);
            boolean wasVpn = vpnUp;
            vpnUp = scanVpn(cm);
            String sig = netSignature(cm) + (vpnUp ? "+vpn" : "");
            boolean changed = netBaselined && !sig.equals(lastNetSig);
            lastNetSig = sig; netBaselined = true;
            if (wasVpn != vpnUp) dlog(this, "vpn " + (vpnUp ? "up" : "down"));
            if (Prefs.vpnBind(this)) {                                     // first of all: the engine drops every old socket and binds to the new address
                final String spec = vpnSpec(this);
                if (!spec.equals(lastVpnSpec)) {
                    lastVpnSpec = spec; changed = true; dlog(this, "vpn lock: " + spec);
                    if (ready) IO.execute(new Runnable() { public void run() { try { Rpc.call("settings.set", new JSONObject().put("bindAdapter", spec).put("killSwitch", true), 5000); } catch (Throwable t) { dlog(BittiService.this, "vpn lock: " + t); } } });
                }
            }
            if (changed || wasVpn != vpnUp) {
                dlog(this, "network changed: " + sig);
                if (dns != null) dns.flush();
                reannouncePending = true;
                if (ready) IO.execute(new Runnable() { public void run() { try { Rpc.call("network_changed", null, 3000); } catch (Throwable ignored) { /* older engines do not have it */ } } });
                if (ready) applyAsync(this);                          // upnp/natpmp depend on mobile vs Wi-Fi; also runs a poll so the VPN guard etc. react at once
                else kick();
            }
        } catch (Throwable t) { dlog(this, "net event: " + t); }
    }

    /** True while a VPN network is up (kept current by a NetworkCallback while the service runs). */
    static boolean vpnActive() { return vpnUp; }

    /** Is there a network that is not metered (Wi-Fi/ethernet)? Looks through a VPN to the networks underneath it. */
    private boolean unmeteredAvailable() {
        ConnectivityManager cm = (ConnectivityManager) getSystemService(Context.CONNECTIVITY_SERVICE);
        if (!cm.isActiveNetworkMetered()) return true;
        Network act = cm.getActiveNetwork();
        NetworkCapabilities ac = act == null ? null : cm.getNetworkCapabilities(act);
        if (ac == null || !ac.hasTransport(NetworkCapabilities.TRANSPORT_VPN)) return false;
        for (Network n : cm.getAllNetworks()) {                           // active network is a VPN that may just report "metered"
            NetworkCapabilities nc = cm.getNetworkCapabilities(n);
            if (nc != null && !nc.hasTransport(NetworkCapabilities.TRANSPORT_VPN) && nc.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_METERED)
                    && nc.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET) && nc.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED)) return true;
        }
        return false;
    }

    private boolean wifiPresent() {
        try {
            ConnectivityManager cm = (ConnectivityManager) getSystemService(Context.CONNECTIVITY_SERVICE);
            for (Network n : cm.getAllNetworks()) {
                NetworkCapabilities nc = cm.getNetworkCapabilities(n);
                if (nc != null && nc.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) && !nc.hasTransport(NetworkCapabilities.TRANSPORT_VPN)
                        && nc.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)) return true;
            }
        } catch (Throwable ignored) { }
        return false;
    }

    /** MulticastLock is held while the engine runs, Wi-Fi is up and LSD is on (some Wi-Fi chips drop multicast otherwise). */
    private void syncMulticast() {
        try {
            if (mcast == null) return;
            boolean want = ready && Prefs.lsd(this) && wifiPresent();
            if (want && !mcast.isHeld()) mcast.acquire();
            else if (!want && mcast.isHeld()) mcast.release();
        } catch (Throwable t) { dlog(this, "multicast: " + t); }
    }

    /** After a network change, ask every incomplete torrent to re-announce (at most once per 20 s). */
    private void maybeReannounce(JSONArray ls) {
        if (!reannouncePending) return;
        long now = SystemClock.elapsedRealtime();
        if (now - lastReannounceAt < 20000) return;
        reannouncePending = false; lastReannounceAt = now;
        int n = 0;
        for (int i = 0; i < ls.length(); i++) {
            JSONObject t = ls.optJSONObject(i); if (t == null) continue;
            String s = t.optString("state");
            if (t.optDouble("progress", 1) >= 1 || s.equals("paused") || s.equals("error") || s.equals("finished")) continue;
            if (Rpc.tryCall("torrents.reannounce", idJson(t.optInt("id")))) n++;
        }
        dlog(this, "reannounce after network change: " + n + " torrents");
    }

    // ---- Stall doctor
    /**
     * Plain-language reason a torrent is not moving, plus a suggested fix: {text, actionCode}.
     * actionCode is one of "reannounce", "allowMobile", "checkVpn", "recheck", "none". text is "" when the torrent looks healthy.
     */
    static String[] explain(JSONObject t) {
        if (t == null) return new String[] { "", "none" };
        String state = t.optString("state");
        String reason = policyReason == null ? "" : policyReason;
        int peers = t.optInt("peers", 0), seeds = t.optInt("seeds", 0);
        int swarmSeeds = t.optInt("swarmSeeds", -1), swarmPeers = t.optInt("swarmPeers", -1);
        int trkWork = t.optInt("trackersWorking", -1), trkTotal = t.optInt("trackersTotal", -1);
        int known = t.optInt("knownPeers", -1), tried = t.optInt("triedPeers", -1);
        boolean connectable = !t.has("connectable") || t.optBoolean("connectable", true);
        boolean hasMeta = !t.has("hasMeta") || t.optBoolean("hasMeta", true);
        double prog = t.optDouble("progress", 0), avail = t.has("availability") ? t.optDouble("availability", -1) : -1;
        double dl = t.optDouble("dlRate", 0);
        String err = t.optString("error");

        if (state.equals("error") || err.length() > 0) {
            String e = err.toLowerCase(Locale.US);
            if (e.contains("space") || e.contains("enospc") || e.contains("quota")) return new String[] { "The storage is full: free some space, then resume", "none" };
            if (e.contains("permission") || e.contains("eacces") || e.contains("denied") || e.contains("read-only") || e.contains("erofs")) return new String[] { "BITTI cannot write to the save folder: check storage access in Settings", "none" };
            if (e.contains("no such file") || e.contains("enoent") || e.contains("missing") || e.contains("not found") || e.contains("hash") || e.contains("corrupt"))
                return new String[] { "Some files are missing or damaged: re-check the torrent to repair it", "recheck" };
            return new String[] { err.length() > 0 ? err : "The engine reported an error for this torrent", "recheck" };
        }
        if (state.equals("paused")) {
            if (reason.length() > 0 && pausedByPolicy.contains(keyOf(t))) {
                String code = reason.equals("Waiting for Wi-Fi") ? "allowMobile" : reason.equals("VPN disconnected") ? "checkVpn" : "none";
                String text = reason.equals("Waiting for Wi-Fi") ? "Waiting for Wi-Fi: mobile data is blocked by your Wi-Fi-only setting"
                        : reason.equals("VPN disconnected") ? "VPN disconnected: downloads resume when the VPN is back"
                        : reason.equals("Low storage") ? "Low storage: free some space and downloads resume by themselves"
                        : reason.equals("Outside schedule") ? "Outside the scheduled download hours"
                        : reason;
                return new String[] { text, code };
            }
            return new String[] { "", "none" };
        }
        if (state.equals("queued")) return new String[] { "Queued: waiting for a free download slot", "none" };
        if (state.equals("checking")) return new String[] { "Checking existing files", "none" };
        if (state.equals("moving") || t.optBoolean("moving", false)) return new String[] { "Moving files to the new folder", "none" };
        if (state.equals("metadata") || !hasMeta) {
            if (peers == 0 && trkTotal > 0 && trkWork == 0) return new String[] { "No trackers are answering: check your network or VPN", "checkVpn" };
            if (peers == 0) return new String[] { "Finding peers via DHT to fetch the file list", "reannounce" };
            return new String[] { "Fetching the file list from " + peers + (peers == 1 ? " peer" : " peers"), "reannounce" };
        }
        if (prog >= 1 || state.equals("seeding") || state.equals("finished")) {
            if (state.equals("seeding") && t.optDouble("ulRate", 0) == 0 && peers == 0) return new String[] { "Seeding: nobody is asking for data right now", "none" };
            return new String[] { "", "none" };
        }
        if (state.equals("downloading")) {
            if (dl > 0) return new String[] { "", "none" };
            if (trkTotal > 0 && trkWork == 0 && peers == 0)
                return new String[] { "No trackers are answering: check your network or VPN", "checkVpn" };
            if (peers > 0 && avail >= 0 && avail < 1) {
                String pct = String.format(Locale.US, "%.1f%%", prog * 100);
                return new String[] { "Stalled at " + pct + ": " + (prog >= 0.9 ? "only a few pieces are missing, but " : "") + "no connected peer has the missing pieces (availability " + String.format(Locale.US, "%.2f", avail) + ")", "reannounce" };
            }
            if (peers == 0) {
                if (swarmSeeds > 0 || swarmPeers > 0 || (known > 0 && tried >= known))
                    return new String[] { "Seeds exist but connections fail: the port may be blocked", "checkVpn" };
                if (known > 0) return new String[] { "Trying " + known + " known " + (known == 1 ? "peer" : "peers"), "reannounce" };
                if (!connectable) return new String[] { "Nobody can reach you and no peers are known yet", "reannounce" };
                return new String[] { "Finding peers via DHT", "reannounce" };
            }
            if (seeds == 0 && swarmSeeds == 0) return new String[] { "Connected to " + peers + (peers == 1 ? " peer" : " peers") + " but none of them is a seed", "reannounce" };
            return new String[] { "Connected to " + peers + (peers == 1 ? " peer" : " peers") + " but none is sending data yet", "reannounce" };
        }
        return new String[] { "", "none" };
    }

    private static JSONObject idJson(int id) { try { return Rpc.id(id); } catch (Throwable e) { return new JSONObject(); } }
    private static String keyOf(JSONObject t) {
        String h = t.optString("hash");
        return h.length() > 0 ? h : "id" + t.optInt("id");
    }

    // ---- foreground notification (UX_PLAN 4A S1-S9, R7)
    private static final int BRAND = 0xFF5B7CFA;       // notification accent stays the brand colour; the service never reads Theme

    private PendingIntent openPi(int req) {
        Intent open = new Intent(this, MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP | Intent.FLAG_ACTIVITY_CLEAR_TOP);
        return PendingIntent.getActivity(this, req, open, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
    }

    /**
     * PendingIntent that opens one torrent's Details with Home underneath (so Back returns to the list). openFolder adds the extra
     * "open_folder" = true, which DetailsActivity answers with its folder opener. req must differ per torrent and per use: PendingIntents
     * are matched without their extras. Used by notifications and by the widget.
     */
    static PendingIntent detailsPi(Context c, int torrentId, boolean openFolder, int req) {
        Intent home = new Intent(c, MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_SINGLE_TOP | Intent.FLAG_ACTIVITY_CLEAR_TOP);
        Intent det = new Intent(c, DetailsActivity.class).putExtra("id", torrentId);
        if (openFolder) det.putExtra("open_folder", true);
        return PendingIntent.getActivities(c, req, new Intent[] { home, det }, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
    }

    private Notification.Action act(String label, String action, int req, int iconRes) {
        Intent i = new Intent(this, BittiService.class).setAction(action);
        PendingIntent pi = PendingIntent.getService(this, req, i, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        return new Notification.Action.Builder(Icon.createWithResource(this, iconRes), label, pi).build();
    }

    /** S7: Quit happens right here: the service stops the engine, the notification goes, nothing opens. Everything is saved and resumes next time. */
    private Notification.Action quitAction() { return act("Quit", ACTION_STOP, 7, R.drawable.ic_act_power); }

    /** "Show folder" without BITTI on screen: an invisible activity hands the folder to the file manager and is gone. */
    private PendingIntent folderPi(int torrentId, int req) {
        String path = "";
        JSONArray ls = list;
        if (ls != null) for (int i = 0; i < ls.length(); i++) { JSONObject t = ls.optJSONObject(i); if (t != null && t.optInt("id", -1) == torrentId) path = folderOf(t); }
        Intent i = new Intent(this, SvcActionActivity.class).setAction(ACTION_FOLDER).putExtra("path", path).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        return PendingIntent.getActivity(this, req, i, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
    }
    /** The torrent's own folder if it has one, else the save folder. */
    static String folderOf(JSONObject t) {
        String sp = t.optString("savePath", ""); String c = DetailsActivity.childDir(sp, t.optString("name", ""));
        return c != null ? c : sp;
    }

    /** Everything one foreground notification shows. */
    private static final class Fg {
        String title = "BITTI", text = "", big = null, sub = null, chip = null, pub = "BITTI";
        int pct = -1, mode = 0;
        boolean indet = false, turtle = false, promote = false;
        int[] segLen = null, segColor = null;          // ProgressStyle segments (API 36); progress is in the same units
        int segProgress = 0;
        String key() {
            StringBuilder k = new StringBuilder();
            k.append(title).append('|').append(text).append('|').append(big).append('|').append(sub).append('|').append(chip).append('|').append(pub).append('|')
             .append(pct).append(indet).append('|').append(mode).append(turtle).append(promote).append('|').append(segProgress);
            if (segLen != null) for (int i = 0; i < segLen.length; i++) k.append(',').append(segLen[i]);
            return k.toString();
        }
    }

    private Notification.Builder newFg(Fg f) {
        Notification.Builder b = new Notification.Builder(this, CH_SVC)
                .setSmallIcon(R.drawable.ic_stat).setContentTitle(f.title).setContentText(f.text)
                .setContentIntent(openPi(0)).setOngoing(true).setOnlyAlertOnce(true).setShowWhen(false)
                .setColor(BRAND).setCategory(Notification.CATEGORY_SERVICE);
        if (f.sub != null && f.sub.length() > 0) b.setSubText(f.sub);
        // S8: private on the lock screen with a public stand-in that has no names, speeds or progress. The user can opt in to names.
        if (Prefs.lockNames(this)) b.setVisibility(Notification.VISIBILITY_PUBLIC);
        else {
            b.setVisibility(Notification.VISIBILITY_PRIVATE);
            b.setPublicVersion(new Notification.Builder(this, CH_SVC).setSmallIcon(R.drawable.ic_stat).setColor(BRAND)
                    .setContentTitle(f.pub).setShowWhen(false).build());
        }
        if (f.mode == 1) b.addAction(act("Pause all", ACTION_PAUSE_ALL, 3, R.drawable.ic_act_pause));
        else if (f.mode == 2) b.addAction(act("Resume all", ACTION_RESUME_ALL, 4, R.drawable.ic_act_play));
        b.addAction(act(Prefs.turtle(this) ? "Speed limit off" : "Speed limit on", ACTION_TURTLE, 5, R.drawable.ic_act_speed));
        b.addAction(quitAction());
        if (Build.VERSION.SDK_INT >= 31) b.setForegroundServiceBehavior(Notification.FOREGROUND_SERVICE_IMMEDIATE);

        if (f.promote && Build.VERSION.SDK_INT >= 36 && f.segLen != null) Api36.progressStyle(b, f);
        else {
            if (f.big != null) b.setStyle(new Notification.BigTextStyle().setBigContentTitle(f.title).bigText(f.big));
            if (f.pct >= 0) b.setProgress(100, f.pct, false);
            else if (f.indet) b.setProgress(0, 0, true);
        }
        if (f.promote && Build.VERSION.SDK_INT >= 36) Api36.requestPromotion(b, f.chip);
        return b;
    }

    /**
     * Android 16+ pieces, kept in their own class so older devices never load them. UNVERIFIED on a device:
     *  - android-36.jar has Notification.ProgressStyle (+Segment), Builder.setShortCriticalText, Notification.FLAG_PROMOTED_ONGOING,
     *    isPromotedOngoing() and NotificationManager.canPostPromotedNotifications(), all used below behind SDK_INT >= 36;
     *  - it does NOT have Builder.setRequestPromotedOngoing, an EXTRA_REQUEST_PROMOTED_ONGOING constant or a POST_PROMOTED_NOTIFICATIONS
     *    constant. requestPromotion() therefore tries the method by reflection and otherwise puts the raw extra "android.requestPromotedOngoing"
     *    (the key name is from memory of the AndroidX/AOSP sources, NOT verified). If either is wrong, the result is a normal notification.
     */
    private static final class Api36 {
        static void progressStyle(Notification.Builder b, Fg f) {
            Notification.ProgressStyle ps = new Notification.ProgressStyle();
            if (f.indet && f.segLen.length == 0) { ps.setProgressIndeterminate(true); b.setStyle(ps); return; }
            for (int i = 0; i < f.segLen.length; i++) ps.addProgressSegment(new Notification.ProgressStyle.Segment(Math.max(1, f.segLen[i])).setColor(f.segColor[i]));
            ps.setProgress(Math.max(0, f.segProgress)).setStyledByProgress(true);
            b.setStyle(ps);
        }
        static void requestPromotion(Notification.Builder b, String chip) {
            try { Notification.Builder.class.getMethod("setRequestPromotedOngoing", boolean.class).invoke(b, true); }
            catch (Throwable noMethod) {
                android.os.Bundle x = new android.os.Bundle(); x.putBoolean("android.requestPromotedOngoing", true); b.addExtras(x);
            }
            if (chip != null && chip.length() > 0) b.setShortCriticalText(chip);      // exact length limit UNVERIFIED; keep it near 7 characters
        }
        static boolean canPost(NotificationManager nm) { try { return nm.canPostPromotedNotifications(); } catch (Throwable t) { return false; } }
        static boolean isPromoted(Notification n) { try { return (Boolean) Notification.class.getMethod("isPromotedOngoing").invoke(n); } catch (Throwable t) { return false; } }
    }

    /** True when this phone can show Live Updates and the user has not switched them off for BITTI (Android 16+). */
    static boolean canPromote(Context c) {
        if (Build.VERSION.SDK_INT < 36) return false;
        try { return Api36.canPost((NotificationManager) c.getSystemService(Context.NOTIFICATION_SERVICE)); } catch (Throwable t) { return false; }
    }
    /** Settings screen where the user turns Live Updates on or off for BITTI; falls back to the app's notification settings. */
    static Intent promotionSettingsIntent(Context c) {
        Intent i = new Intent("android.settings.APP_NOTIFICATION_PROMOTION_SETTINGS").putExtra("android.provider.extra.APP_PACKAGE", c.getPackageName());
        if (i.resolveActivity(c.getPackageManager()) != null) return i;
        return notificationSettingsIntent(c);
    }
    /** The app's own notification settings page (channels: engine, Finished, Problems). */
    static Intent notificationSettingsIntent(Context c) {
        return new Intent(android.provider.Settings.ACTION_APP_NOTIFICATION_SETTINGS).putExtra(android.provider.Settings.EXTRA_APP_PACKAGE, c.getPackageName());
    }

    private String lastPromoState = "";
    private void logPromotion(final boolean requested) {
        final String st = String.valueOf(requested);
        if (st.equals(lastPromoState)) return;
        lastPromoState = st;
        if (!requested || Build.VERSION.SDK_INT < 36) return;
        IO.execute(new Runnable() { public void run() {
            try {
                Thread.sleep(1500);
                NotificationManager nm = (NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE);
                for (android.service.notification.StatusBarNotification s : nm.getActiveNotifications())
                    if (s.getId() == NID) dlog(BittiService.this, "live update requested: canPost=" + Api36.canPost(nm) + " promotedOngoing=" + Api36.isPromoted(s.getNotification()));
            } catch (Throwable t) { dlog(BittiService.this, "live update check: " + t); }
        } });
    }

    private void postFg(Fg f, boolean force) {
        long now = SystemClock.elapsedRealtime();
        String key = f.key();
        if (fgSuspended || stopping) return;                                   // idle or quitting: no ongoing notification
        if (key.equals(lastFgKey)) return;                                     // nothing visible changed
        if (!force && now - lastFgAt < 1400) return;                           // at most one update per ~1.5 s
        try {
            ((NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE)).notify(NID, newFg(f).build());
            lastFgKey = key; lastFgAt = now;
            logPromotion(f.promote);
        } catch (Throwable ignored) { }
    }

    private Notification baseNotification(String text) {
        Fg f = new Fg(); f.text = text;
        return newFg(f).build();
    }

    private void update(String text) {
        Fg f = new Fg(); f.text = text;
        postFg(f, true);
    }

    /** Short status-bar chip text such as "3.2MB/s" (7 characters at most for values under 1000 of the unit). */
    private static String chipSpeed(double b) {
        if (b < 0) b = 0;
        String[] u = {"B", "KB", "MB", "GB"}; int i = 0;
        while (b >= 1000 && i < u.length - 1) { b /= 1024; i++; }
        if (i == 0) return (long) b + "B/s";
        return String.format(Locale.US, b >= 100 ? "%.0f%s/s" : "%.1f%s/s", b, u[i]);
    }
    private static String etaText(long s) {
        if (s < 0) return "";
        if (s < 60) return s + " s";
        if (s < 3600) return (s + 30) / 60 + " min";
        long h = s / 3600, m = (s % 3600 + 30) / 60;
        if (m == 60) { h++; m = 0; }
        if (h >= 48) return (h / 24) + " d";
        return h + " h" + (m > 0 ? " " + m + " min" : "");
    }

    private void refreshNotification(JSONObject st, JSONArray ls) {
        int[] c = countsOf(ls);
        int nRun = 0, paused = c[3], downloading = 0;
        double sumDone = 0, sumSize = 0; boolean metaOnly = true;
        List<JSONObject> act = new ArrayList<JSONObject>();
        List<JSONObject> dls = new ArrayList<JSONObject>();
        for (int i = 0; i < ls.length(); i++) {
            JSONObject t = ls.optJSONObject(i); if (t == null) continue;
            String s = t.optString("state");
            if (isRunningState(s)) nRun++;
            if (s.equals("downloading")) {
                downloading++; metaOnly = false; dls.add(t);
                double size = t.optDouble("size", 0), prog = t.optDouble("progress", 0);
                sumSize += size; sumDone += size * prog;
            }
            if (s.equals("downloading") || s.equals("metadata") || s.equals("checking") || s.equals("seeding")) act.add(t);
        }
        boolean hold = policyReason.length() > 0;
        double dl = st.optDouble("dlRate"), ul = st.optDouble("ulRate");
        boolean turtle = effectiveTurtle(this);
        Fg f = new Fg(); f.turtle = turtle;
        String title, text;
        if (hold) {
            title = policyReason;
            String what = policyReason.equals("Low storage") ? "Downloads on hold" : "Transfers on hold";
            text = c[0] == 0 ? what : what + " · " + c[0] + (c[0] == 1 ? " torrent" : " torrents");
        } else if (nRun == 0 && c[0] > 0 && dl == 0 && ul == 0) {
            title = paused > 0 && paused == c[0] - c[4] ? "BITTI · All paused" : "BITTI · Idle";
            text = c[0] + (c[0] == 1 ? " torrent" : " torrents") + (paused > 0 ? " · " + paused + " paused" : "") + (c[4] > 0 ? " · " + c[4] + " with errors" : "");
        } else if (c[0] == 0) {
            title = "BITTI · Idle"; text = "No torrents";
        } else {
            title = "↓ " + speed(dl) + "   ↑ " + speed(ul);
            StringBuilder sb = new StringBuilder();
            if (c[1] > 0) sb.append(c[1]).append(" downloading");
            if (c[2] > 0) { if (sb.length() > 0) sb.append(" · "); sb.append(c[2]).append(" seeding"); }
            if (paused > 0) { if (sb.length() > 0) sb.append(" · "); sb.append(paused).append(" paused"); }
            if (c[4] > 0) { if (sb.length() > 0) sb.append(" · "); sb.append(c[4]).append(c[4] == 1 ? " error" : " errors"); }
            if (sb.length() == 0) sb.append(c[0]).append(" torrents");
            if (c[5] > 0 || c[6] > 0) sb.append(" · ").append(c[5]).append(c[5] == 1 ? " seed" : " seeds").append(" · ").append(c[6]).append(c[6] == 1 ? " peer" : " peers");
            text = sb.toString();
        }

        // S1: modes go to the sub text beside the app name, not into the title
        StringBuilder sub = new StringBuilder();
        if (turtle) sub.append("Turtle");
        if (Prefs.wifiOnly(this)) { if (sub.length() > 0) sub.append(" · "); sub.append("Wi-Fi only"); }
        f.sub = sub.length() == 0 ? null : sub.toString();

        // S2: expanded view = speed summary, then up to 4 active torrents (busiest first): percent, name, speed, ETA
        Collections.sort(act, new Comparator<JSONObject>() {
            public int compare(JSONObject a, JSONObject b) { return Double.compare(score(b), score(a)); }
            double score(JSONObject t) {
                String s = t.optString("state");
                if (s.equals("downloading")) return 1e12 + t.optDouble("dlRate", 0);
                if (s.equals("metadata") || s.equals("checking")) return 5e11;
                return t.optDouble("ulRate", 0);
            }
        });
        StringBuilder big = new StringBuilder();
        if (hold || act.isEmpty()) big.append(text);
        else {
            big.append("down ").append(speed(dl)).append(", up ").append(speed(ul));
            if (c[5] > 0) big.append(", ").append(c[5]).append(c[5] == 1 ? " seed" : " seeds");
            if (c[6] > 0) big.append(", ").append(c[6]).append(c[6] == 1 ? " peer" : " peers");
        }
        if (!hold) for (int i = 0; i < act.size() && i < 4; i++) {
            JSONObject t = act.get(i); String s = t.optString("state"); String nm = cut(t.optString("name"), 34);
            big.append('\n');
            if (s.equals("downloading")) {
                big.append((int) (t.optDouble("progress", 0) * 100)).append("%  ").append(nm).append("  ").append(speed(t.optDouble("dlRate", 0)));
                String e = etaText(t.optLong("eta", -1)); if (e.length() > 0) big.append("  ").append(e);
            }
            else if (s.equals("seeding")) big.append("↑  ").append(nm).append("  ").append(speed(t.optDouble("ulRate", 0)));
            else if (s.equals("metadata")) big.append("…  ").append(nm).append("  fetching info");
            else big.append("…  ").append(nm).append("  checking ").append((int) (t.optDouble("checkProgress", t.optDouble("progress", 0)) * 100)).append("%");
        }
        if (!hold && act.size() > 4) big.append("\n+").append(act.size() - 4).append(" more");

        int pct = -1; boolean indet = false;
        int overall = sumSize > 0 ? (int) Math.round(sumDone / sumSize * 100) : 0;
        if (!hold && downloading == 1) pct = (int) Math.round(dls.get(0).optDouble("progress", 0) * 100);
        else if (!hold && downloading > 1 && sumSize > 0) pct = overall;
        else if (!hold && downloading == 0 && c[1] > 0 && metaOnly) indet = true;
        if (pct > 100) pct = 100;

        // S3-S5 / R7: promote only while something is really downloading (or fetching info), never while idle, seeding only, paused or on hold
        boolean promote = !hold && Prefs.livePromote(this) && Build.VERSION.SDK_INT >= 36 && (downloading > 0 || indet);
        if (promote) {
            f.promote = true;
            if (downloading == 0) {                                          // metadata only: indeterminate, no chip
                f.indet = true; f.segLen = new int[0]; f.segColor = new int[0];
                f.title = "Fetching torrent info"; f.text = cut(nameOf(ls, "metadata"), 50);
            } else if (downloading == 1) {
                JSONObject t = dls.get(0);
                f.segLen = new int[] { 100 }; f.segColor = new int[] { BRAND }; f.segProgress = pct;
                f.title = cut(t.optString("name"), 44);
                String e = etaText(t.optLong("eta", -1));
                f.text = (e.length() > 0 ? "ETA " + e + " · " : "") + speed(dl);
            } else {
                // S4: one segmented bar. Segment length is proportional to torrent size (10000 units in all); the fill is overall progress.
                Collections.sort(dls, new Comparator<JSONObject>() {
                    public int compare(JSONObject a, JSONObject b) { return Double.compare(b.optDouble("size", 0), a.optDouble("size", 0)); }
                });
                int[] pal = { BRAND, 0xFF7C4DFF, 0xFF3DD68C, 0xFFFFB84D };
                int shown = Math.min(4, dls.size());
                int[] len = new int[dls.size() > shown ? shown + 1 : shown], col = new int[len.length];
                double restSize = 0;
                for (int i = 0; i < dls.size(); i++) if (i >= shown) restSize += dls.get(i).optDouble("size", 0);
                final int UNITS = 10000;
                int used = 0;
                for (int i = 0; i < len.length; i++) {
                    double sz = i < shown ? dls.get(i).optDouble("size", 0) : restSize;
                    int L = sumSize > 0 ? (int) Math.max(1, Math.round(sz / sumSize * UNITS)) : UNITS / len.length;
                    len[i] = L; used += L; col[i] = i < shown ? pal[i % pal.length] : 0xFF8A90A2;
                }
                f.segLen = len; f.segColor = col;
                f.segProgress = (int) Math.round(Math.min(1.0, sumDone / Math.max(1.0, sumSize)) * used);
                f.title = "↓ " + speed(dl) + "   ↑ " + speed(ul);
                StringBuilder line = new StringBuilder();
                List<JSONObject> byRate = new ArrayList<JSONObject>(dls);
                Collections.sort(byRate, new Comparator<JSONObject>() {
                    public int compare(JSONObject a, JSONObject b) { return Double.compare(b.optDouble("dlRate", 0), a.optDouble("dlRate", 0)); }
                });
                for (int i = 0; i < byRate.size() && i < 2; i++) {
                    if (i > 0) line.append(", ");
                    line.append(cut(byRate.get(i).optString("name"), 18)).append(' ').append((int) (byRate.get(i).optDouble("progress", 0) * 100)).append('%');
                }
                if (byRate.size() > 2) line.append(", +").append(byRate.size() - 2);
                f.text = line.toString();
            }
            // S5 chip: Auto = percent for one download, speed for several; Percent; Speed; Off. Metadata only: none.
            int cm = Prefs.chipMode(this);
            if (downloading > 0 && cm != 3) {
                boolean percent = cm == 1 || (cm == 0 && downloading == 1);
                f.chip = percent ? (pct >= 0 ? pct + "%" : null) : chipSpeed(dl);
            }
        } else {
            f.title = title; f.text = text; f.big = big.toString(); f.pct = pct; f.indet = indet;
        }
        f.mode = hold ? 0 : nRun > 0 ? 1 : paused > 0 ? 2 : 0;
        // S8: what the lock screen shows instead (no names, no speeds)
        f.pub = nRun > 0 ? "BITTI · " + nRun + " active" : (paused > 0 && paused >= c[0] - c[4] && c[0] > 0) ? "BITTI · Paused" : "BITTI · Idle";
        postFg(f, false);
        syncShortcut(f.mode == 2 ? 2 : 1);
    }

    private static String nameOf(JSONArray ls, String state) {
        for (int i = 0; i < ls.length(); i++) { JSONObject t = ls.optJSONObject(i); if (t != null && state.equals(t.optString("state"))) return t.optString("name"); }
        return "";
    }

    private String lastTileSig = "";
    /** Pushes state to the tile (it is an active tile) and the home-screen widget; both skip work when nothing changed. */
    private void syncSurfaces() {
        try {
            String[] ts = SvcTile.state();
            String sig = ts[0] + "|" + ts[1];
            if (!sig.equals(lastTileSig)) { lastTileSig = sig; SvcTile.poke(getApplicationContext()); }
        } catch (Throwable ignored) { }
        try { SvcWidget.update(getApplicationContext(), false); } catch (Throwable ignored) { }
    }

    /** Keeps one dynamic launcher shortcut in sync: "Pause all" while something runs, "Resume all" when everything is paused. */
    private void syncShortcut(int which) {
        if (which == lastShortcut) return;
        try {
            ShortcutManager sm = (ShortcutManager) getSystemService(Context.SHORTCUT_SERVICE);
            if (sm == null || sm.isRateLimitingActive()) return;
            boolean pause = which == 1;
            int ic = getResources().getIdentifier(pause ? "svc_sc_pause" : "svc_sc_play", "drawable", getPackageName());
            if (ic == 0) return;
            Intent i = new Intent(this, SvcActionActivity.class).setAction(pause ? ACTION_PAUSE_ALL : ACTION_RESUME_ALL);
            ShortcutInfo si = new ShortcutInfo.Builder(this, "toggle")
                    .setShortLabel(pause ? "Pause all" : "Resume all").setLongLabel(pause ? "Pause all torrents" : "Resume all torrents")
                    .setIcon(Icon.createWithResource(this, ic)).setIntent(i).setRank(0).build();
            sm.setDynamicShortcuts(Collections.singletonList(si));
            lastShortcut = which;
        } catch (Throwable ignored) { }
    }


    // ---- event notifications (S6): "Finished" and "Problems" channels, each with its own group summary. Shown only when Prefs.notifyDone is on.
    // "Waiting for Wi-Fi" is never a notification. A tap opens that torrent when exactly one is concerned, Home when it is a summary.
    private long doneBurstAt = -1000000, errBurstAt = -1000000;

    private static int idByName(String name) {
        JSONArray ls = list;
        if (ls != null && name != null) for (int i = 0; i < ls.length(); i++) {
            JSONObject t = ls.optJSONObject(i);
            if (t != null && name.equals(t.optString("name"))) return t.optInt("id", -1);
        }
        return -1;
    }

    private void onEvent(String title, String text) {
        if (!Prefs.notifyDone(this)) return;
        if (title.equals("Download complete")) {
            String detail = "";
            int id = -1;
            JSONArray ls = list;
            if (ls != null) for (int i = 0; i < ls.length(); i++) {
                JSONObject t = ls.optJSONObject(i);
                if (t != null && text.equals(t.optString("name"))) {
                    id = t.optInt("id", -1);
                    detail = size(t.optDouble("size", 0));
                    String sp = t.optString("savePath"); if (sp.length() > 0) detail += " · " + sp;
                    break;
                }
            }
            postEvent(1000 + Math.abs(text.hashCode() % 5000), false, "Download finished", text, detail, id, id >= 0);
        } else if (title.equals("Move failed") || title.equals("Data limit reached")) {
            postEvent(9000 + Math.abs((title + text).hashCode() % 900), true, title, text, "", idByName(text), false);
        }
    }

    private void notifyErrors(JSONArray ls) {
        if (!Prefs.notifyDone(this)) return;
        for (int i = 0; i < ls.length(); i++) {
            JSONObject t = ls.optJSONObject(i); if (t == null) continue;
            String e = t.optString("error");
            if (e.length() == 0) continue;
            String k = keyOf(t) + "|" + e;
            if (errSeen.add(k)) {
                String why = explain(t)[0];                       // plain words first; the engine's own text goes underneath
                postEvent(6000 + Math.abs(k.hashCode() % 3000), true, "Problem · " + cut(t.optString("name"), 40), why.length() > 0 ? why : e,
                        why.length() > 0 && !why.equals(e) ? e : "", t.optInt("id", -1), false);
            }
        }
    }

    private void postEvent(int nid, boolean error, String title, String text, String detail, int torrentId, boolean showFolder) {
        try {
            NotificationManager nm = (NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE);
            String ch = error ? CH_ERR : CH_DONE, group = error ? GROUP_ERR : GROUP_DONE;
            PendingIntent pi = torrentId >= 0 ? detailsPi(this, torrentId, false, nid) : openPi(nid);
            Notification.Builder b = new Notification.Builder(this, ch).setSmallIcon(R.drawable.ic_stat)
                    .setContentTitle(title).setContentText(detail.length() > 0 ? text + " · " + detail : text)
                    .setStyle(new Notification.BigTextStyle().bigText(detail.length() > 0 ? text + "\n" + detail : text))
                    .setContentIntent(pi).setAutoCancel(true).setColor(BRAND).setGroup(group)
                    .setGroupAlertBehavior(Notification.GROUP_ALERT_CHILDREN)
                    .setCategory(error ? Notification.CATEGORY_ERROR : Notification.CATEGORY_STATUS);
            applyPrivacy(b, ch, error ? "A download needs attention" : "Download finished");
            if (showFolder && torrentId >= 0)
                b.addAction(new Notification.Action.Builder(Icon.createWithResource(this, R.drawable.ic_act_folder), "Show folder", folderPi(torrentId, nid + 20000)).build());
            // burst silencing: the first event in a minute may make a sound, the ones after it only appear
            long now = SystemClock.elapsedRealtime();
            boolean quiet;
            if (error) { quiet = now - errBurstAt < 60000; if (!quiet) errBurstAt = now; }
            else { quiet = now - doneBurstAt < 60000; if (!quiet) doneBurstAt = now; }
            if (quiet) {
                b.setGroupAlertBehavior(Notification.GROUP_ALERT_SUMMARY);       // a child in a group that only lets the (silent) summary alert is silent
                if (Build.VERSION.SDK_INT >= 34) { try { Notification.Builder.class.getMethod("setSilent", boolean.class).invoke(b, true); } catch (Throwable ignored) { } }
            }
            nm.notify(nid, b.build());
            int n = 0;
            for (android.service.notification.StatusBarNotification s : nm.getActiveNotifications())
                if (group.equals(s.getNotification().getGroup()) && s.getId() != NID_SUMMARY && s.getId() != NID_SUMMARY_ERR) n++;
            Notification.Builder sb = new Notification.Builder(this, ch).setSmallIcon(R.drawable.ic_stat)
                    .setContentTitle("BITTI").setContentText(n + (error ? (n == 1 ? " problem" : " problems") : (n == 1 ? " update" : " updates"))).setColor(BRAND)
                    .setGroup(group).setGroupSummary(true).setGroupAlertBehavior(Notification.GROUP_ALERT_CHILDREN)
                    .setContentIntent(openPi(error ? NID_SUMMARY_ERR : NID_SUMMARY)).setAutoCancel(true);
            applyPrivacy(sb, ch, error ? "A download needs attention" : "Download finished");
            nm.notify(error ? NID_SUMMARY_ERR : NID_SUMMARY, sb.build());
        } catch (Throwable ignored) { }
    }

    /** S8: private on the lock screen with a name-free public version, unless the user allowed names there. */
    private void applyPrivacy(Notification.Builder b, String channel, String publicText) {
        if (Prefs.lockNames(this)) { b.setVisibility(Notification.VISIBILITY_PUBLIC); return; }
        b.setVisibility(Notification.VISIBILITY_PRIVATE);
        b.setPublicVersion(new Notification.Builder(this, channel).setSmallIcon(R.drawable.ic_stat).setColor(BRAND)
                .setContentTitle("BITTI").setContentText(publicText).build());
    }

    /** Removes a group summary when every child notification has been dismissed. */
    private void cleanSummary() {
        try {
            NotificationManager nm = (NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE);
            int kidsDone = 0, kidsErr = 0; boolean sumDone = false, sumErr = false;
            for (android.service.notification.StatusBarNotification s : nm.getActiveNotifications()) {
                if (s.getId() == NID_SUMMARY) sumDone = true;
                else if (s.getId() == NID_SUMMARY_ERR) sumErr = true;
                else if (GROUP_DONE.equals(s.getNotification().getGroup())) kidsDone++;
                else if (GROUP_ERR.equals(s.getNotification().getGroup())) kidsErr++;
            }
            if (sumDone && kidsDone == 0) nm.cancel(NID_SUMMARY);
            if (sumErr && kidsErr == 0) nm.cancel(NID_SUMMARY_ERR);
        } catch (Throwable ignored) { }
    }

    // ------------------------------------------------------------------ DNS: the engine is a static binary with no resolver of its own,
    // so it asks this loopback UDP server, which resolves through the ACTIVE Android network (VPN, private DNS and captive networks
    // all just work). Every query is answered: cache hits at once, misses when the lookup ends, and a SERVFAIL after 7 s at most,
    // because an unanswered query makes the native side wait for its own long timeout.
    static final class DnsProxy {
        static final long POS_TTL_MS = 10 * 60 * 1000L, NEG_TTL_MS = 30 * 1000L, GIVE_UP_MS = 7000L;

        static final class Resolved {
            final List<byte[]> v4 = new ArrayList<byte[]>(), v6 = new ArrayList<byte[]>();
            boolean failed; long expires;
        }
        static final class Waiter {
            final InetAddress addr; final int port; final byte[] q; final int qlen, qend, qtype;
            Waiter(InetAddress a, int p, byte[] q, int qlen, int qend, int qtype) { addr = a; port = p; this.q = q; this.qlen = qlen; this.qend = qend; this.qtype = qtype; }
        }
        static final class Pending {
            final long start = SystemClock.elapsedRealtime(); final String name;
            final List<Waiter> waiters = new ArrayList<Waiter>(); boolean done;
            Pending(String n) { name = n; }
            synchronized boolean add(Waiter w) { if (done) return false; waiters.add(w); return true; }
            synchronized List<Waiter> finish() { if (done) return null; done = true; return new ArrayList<Waiter>(waiters); }
        }

        final Context ctx;
        DatagramSocket sock; volatile int port; ExecutorService pool; ScheduledExecutorService timer;
        final ConcurrentHashMap<String, Resolved> cache = new ConcurrentHashMap<String, Resolved>();
        final ConcurrentHashMap<String, Pending> pending = new ConcurrentHashMap<String, Pending>();
        final AtomicLong nQueries = new AtomicLong(), nHits = new AtomicLong(), nFails = new AtomicLong(), nLookups = new AtomicLong(), totalMs = new AtomicLong();

        DnsProxy(Context c) { ctx = c; }

        void start() throws Exception {
            sock = new DatagramSocket(0, InetAddress.getByName("127.0.0.1"));
            port = sock.getLocalPort();
            pool = Executors.newFixedThreadPool(24, new ThreadFactory() {
                public Thread newThread(Runnable r) { Thread t = new Thread(r, "bitti-dns-w"); t.setDaemon(true); return t; }
            });
            timer = Executors.newSingleThreadScheduledExecutor(new ThreadFactory() {
                public Thread newThread(Runnable r) { Thread t = new Thread(r, "bitti-dns-t"); t.setDaemon(true); return t; }
            });
            timer.scheduleAtFixedRate(new Runnable() { public void run() { sweep(); } }, 1, 1, TimeUnit.SECONDS);
            timer.scheduleAtFixedRate(new Runnable() { public void run() { summary(); } }, 10, 10, TimeUnit.SECONDS);
            Thread t = new Thread(new Runnable() {
                public void run() {
                    while (true) {
                        try {
                            byte[] buf = new byte[1500];
                            DatagramPacket p = new DatagramPacket(buf, buf.length);
                            sock.receive(p);
                            handle(p);
                        } catch (Throwable e) { if (sock.isClosed()) return; }
                    }
                }
            }, "bitti-dns");
            t.setDaemon(true); t.start();
        }

        void stop() {
            try { sock.close(); } catch (Throwable ignored) { }
            try { pool.shutdownNow(); } catch (Throwable ignored) { }
            try { timer.shutdownNow(); } catch (Throwable ignored) { }
        }

        void flush() { cache.clear(); }                       // the answer may differ on another network or VPN

        // ---- one incoming datagram; never blocks (lookups run in the pool)
        void handle(DatagramPacket p) {
            try {
                byte[] q = p.getData(); int len = p.getLength();
                if (len < 12) return;
                nQueries.incrementAndGet();
                int qd = ((q[4] & 0xFF) << 8) | (q[5] & 0xFF);
                int pos = 12; StringBuilder name = new StringBuilder();
                boolean bad = qd < 1;
                while (!bad && pos < len && q[pos] != 0) {
                    int l = q[pos] & 0xFF; if (l > 63 || pos + 1 + l > len) { bad = true; break; }
                    if (name.length() > 0) name.append('.');
                    name.append(new String(q, pos + 1, l, "US-ASCII")); pos += 1 + l;
                }
                pos++;
                if (bad || pos + 4 > len) { send(p.getAddress(), p.getPort(), header(q, 1), 12, null, 0, 0, null); return; }   // FORMERR
                int qtype = ((q[pos] & 0xFF) << 8) | (q[pos + 1] & 0xFF);
                int qend = pos + 4;
                Waiter w = new Waiter(p.getAddress(), p.getPort(), q, len, qend, qtype);
                if (qtype != 1 && qtype != 28) { answer(w, null, 0); return; }          // other types: empty NOERROR
                String key = name.toString().toLowerCase(Locale.US);
                Resolved r = cache.get(key);
                if (r != null && r.expires > SystemClock.elapsedRealtime()) { nHits.incrementAndGet(); answer(w, r, r.failed ? 3 : 0); return; }
                // miss: join an in-flight lookup of the same name, or start one
                while (true) {
                    Pending np = new Pending(key);
                    Pending cur = pending.putIfAbsent(key, np);
                    if (cur == null) { np.add(w); startLookup(np); return; }
                    if (cur.add(w)) return;
                    pending.remove(key, cur);                                            // it had just finished; retry
                }
            } catch (Throwable ignored) { }
        }

        void startLookup(final Pending pd) {
            try {
                pool.execute(new Runnable() { public void run() { lookup(pd); } });
            } catch (Throwable t) { complete(pd, failedEntry(), 2); }
        }

        void lookup(Pending pd) {
            long t0 = SystemClock.elapsedRealtime();
            Resolved r = new Resolved();
            try {
                InetAddress[] all = resolve(pd.name);
                for (InetAddress a : all) {
                    if (a instanceof Inet4Address) { if (r.v4.size() < 16) r.v4.add(a.getAddress()); }
                    else if (a instanceof Inet6Address) { if (r.v6.size() < 8) r.v6.add(a.getAddress()); }
                }
                r.expires = SystemClock.elapsedRealtime() + POS_TTL_MS;
            } catch (Throwable e) {
                r = failedEntry();
                nFails.incrementAndGet();
                dlog(ctx, "dns fail " + pd.name + " ms=" + (SystemClock.elapsedRealtime() - t0) + " " + e.getClass().getSimpleName());
            }
            long ms = SystemClock.elapsedRealtime() - t0;
            nLookups.incrementAndGet(); totalMs.addAndGet(ms);
            if (cache.size() > 2000) cache.clear();
            cache.put(pd.name, r);
            complete(pd, r, r.failed ? 3 : 0);
        }

        static Resolved failedEntry() {
            Resolved r = new Resolved(); r.failed = true; r.expires = SystemClock.elapsedRealtime() + NEG_TTL_MS; return r;
        }

        /** Resolve through the active network so VPN and private DNS apply; fall back to the process default. */
        InetAddress[] resolve(String name) throws Exception {
            if (Prefs.vpnBind(ctx)) {                             // VPN lock: names are looked up through the VPN or not at all
                Network v = vpnNetwork(ctx); if (v == null) throw new java.net.UnknownHostException("VPN is not connected");
                return v.getAllByName(name);
            }
            try {
                ConnectivityManager cm = (ConnectivityManager) ctx.getSystemService(Context.CONNECTIVITY_SERVICE);
                Network n = cm == null ? null : cm.getActiveNetwork();
                if (n != null) {
                    InetAddress[] r = n.getAllByName(name);
                    if (r != null && r.length > 0) return r;
                }
            } catch (java.net.UnknownHostException ignored) { }
            catch (Throwable ignored) { }
            return InetAddress.getAllByName(name);
        }

        void complete(Pending pd, Resolved r, int rcode) {
            List<Waiter> ws = pd.finish();
            pending.remove(pd.name, pd);
            if (ws == null) return;                           // the watchdog already answered them
            for (Waiter w : ws) answer(w, r, rcode);
        }

        /** Answers anything that has waited too long, so the engine never has to time out on its own. */
        void sweep() {
            try {
                long now = SystemClock.elapsedRealtime();
                for (Pending pd : new ArrayList<Pending>(pending.values())) {
                    if (now - pd.start < GIVE_UP_MS) continue;
                    List<Waiter> ws = pd.finish();
                    pending.remove(pd.name, pd);
                    if (ws == null) continue;
                    nFails.incrementAndGet();
                    dlog(ctx, "dns fail " + pd.name + " ms=" + (now - pd.start) + " timeout");
                    for (Waiter w : ws) answer(w, null, 2);       // SERVFAIL
                }
            } catch (Throwable ignored) { }
        }

        private long lastQ, lastH, lastF, lastL, lastMs;
        void summary() {
            long q = nQueries.get(), h = nHits.get(), f = nFails.get(), l = nLookups.get(), ms = totalMs.get();
            if (q == lastQ) return;
            long dl = l - lastL;
            dlog(ctx, "dns 10s: queries=" + (q - lastQ) + " hits=" + (h - lastH) + " fails=" + (f - lastF) + " avg_ms=" + (dl > 0 ? (ms - lastMs) / dl : 0) + " pending=" + pending.size());
            lastQ = q; lastH = h; lastF = f; lastL = l; lastMs = ms;
        }

        // ---- response building
        private static byte[] header(byte[] q, int rcode) {
            byte[] h = new byte[12];
            h[0] = q[0]; h[1] = q[1]; h[2] = (byte) 0x81; h[3] = (byte) (0x80 | rcode);
            return h;
        }

        /** rcode 0 with r == null means NOERROR/empty (types we do not serve); rcode > 0 is an error. */
        void answer(Waiter w, Resolved r, int rcode) {
            try {
                List<byte[]> ans = null;
                if (rcode == 0 && r != null) ans = w.qtype == 1 ? r.v4 : r.v6;      // AAAA with no v6 addresses: empty NOERROR
                int n = ans == null ? 0 : ans.size();
                int alen = w.qtype == 1 ? 4 : 16;
                ByteArrayOutputStream o = new ByteArrayOutputStream(w.qend + 16 + n * (12 + alen));
                o.write(w.q[0]); o.write(w.q[1]);
                o.write(0x81); o.write(0x80 | rcode);
                o.write(0); o.write(1);
                o.write(n >> 8); o.write(n);
                o.write(0); o.write(0); o.write(0); o.write(0);
                o.write(w.q, 12, w.qend - 12);
                for (int i = 0; i < n; i++) {
                    o.write(0xC0); o.write(0x0C);
                    o.write(w.qtype >> 8); o.write(w.qtype);
                    o.write(0); o.write(1);
                    o.write(0); o.write(0); o.write(0); o.write(60);
                    o.write(0); o.write(alen);
                    o.write(ans.get(i), 0, alen);
                }
                byte[] out = o.toByteArray();
                sock.send(new DatagramPacket(out, out.length, w.addr, w.port));
            } catch (Throwable ignored) { }
        }

        /** Bare header-only reply (used for malformed queries). */
        private void send(InetAddress a, int prt, byte[] h, int n, Object u1, int u2, int u3, Object u4) {
            try { sock.send(new DatagramPacket(h, n, a, prt)); } catch (Throwable ignored) { }
        }
    }
}
