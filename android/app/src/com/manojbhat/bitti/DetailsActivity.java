// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.DialogInterface;
import android.content.Intent;
import android.content.res.Configuration;
import android.graphics.Color;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.provider.DocumentsContract;
import android.webkit.MimeTypeMap;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;
import org.json.JSONArray;
import org.json.JSONObject;
import java.io.File;

/**
 * Full-screen torrent details. Opened with Intent extra "id" (int torrent id).
 * Header (progress ring, live numbers, one-tap actions) + tabs: Overview, Files, Peers, Trackers.
 */
public class DetailsActivity extends Activity implements DetHost {
    private static final int SAMPLES = 120;
    /** Intent extras. id: int torrent id. open_folder: boolean, show the save folder once the torrent is known (notification action). tab: int 0..3. */
    static final String EXTRA_ID = "id", EXTRA_OPEN_FOLDER = "open_folder", EXTRA_TAB = "tab";

    /** Intent that opens Details for one torrent, optionally straight into its save folder. */
    static Intent intent(Context c, int torrentId, boolean openFolder) {
        Intent i = new Intent(c, DetailsActivity.class).putExtra(EXTRA_ID, torrentId);
        if (openFolder) i.putExtra(EXTRA_OPEN_FOLDER, true);
        return i;
    }

    private final Handler ui = new Handler(Looper.getMainLooper());
    private int id = -1;
    private JSONObject snap;
    private long freshAt, lastPoll, lastSample;
    private boolean resumed, dead, leaving, confirming;
    private final boolean[] inflight = new boolean[4];
    private final float[] gdl = new float[SAMPLES], gul = new float[SAMPLES];
    private int gn;
    private int gen;                 // bumped when the screen switches to another torrent, so late callbacks of the old one are dropped
    private int themeVer, lastDensity;
    private boolean wantFolder, resTransition, closeRes;

    private FrameLayout root;
    private DetSplit split;
    private TextView tvName, tvErr, tvState, tvDown, tvUp, tvEta, cTitle, cSpeeds, checkTv;
    private DetRing ring;
    private DetBar cBar, checkBar;
    private LinearLayout checkBox;
    private DetCollapse expanded, compact;
    private DetAction aPause, aRecheck, aForce, aSeq, aAnnounce, aRemove;
    private DetTabs tabs;
    private DetPager pager;
    private DetOverview overview;
    private DetFilesPage files;
    private DetPeersPage peersPage;
    private DetTrackersPage trackersPage;
    private DetSnack snackBar;

    // ------------------------------------------------------------------ DetHost
    public int torrentId() { return id; }
    public Context ctx() { return this; }
    public boolean alive() { return !dead && !isFinishing(); }
    public void bg(Runnable r) { new Thread(r, "bitti-details-bg").start(); }
    public void ui(final Runnable r) { ui.post(new Runnable() { public void run() { if (alive()) r.run(); } }); }
    public void snack(String msg, boolean error) { if (snackBar != null && alive()) snackBar.show(msg, error); }
    public void haptic(View v, boolean on) {
        try { View t = v == null ? root : v; if (on) UiHaptic.confirm(t); else UiHaptic.reject(t); } catch (Throwable ignored) { }
    }
    public JSONObject snapshot() { return snap; }
    public void reannounce() { rpc("torrents.reannounce", DetUi.json("id", id), "Asking trackers for peers"); }
    public void promptAddTracker() { DetAdd.tracker(this); }
    public void promptAddPeer() { DetAdd.peer(this); }
    // ---- parcels: missing pieces as a file (hash-checked by the engine)
    private static final int RC_PARCEL = 71;
    public void parcelNeed() { bg(new Runnable() { public void run() {
        String s = null, e = null; try { s = String.valueOf(Rpc.call("pieces.need", Rpc.id(id))); } catch (Throwable t) { e = DetUi.errMsg(t); } final String fs = s, fe = e;
        ui(new Runnable() { public void run() { if (fs == null) snack(fe, true); else copy("BITTI need list", fs, "Copied. Send it to someone who has this file"); } });
    } }); }
    public void parcelOpen() {
        try { startActivityForResult(new android.content.Intent(android.content.Intent.ACTION_OPEN_DOCUMENT).addCategory(android.content.Intent.CATEGORY_OPENABLE).setType("*/*"), RC_PARCEL); } catch (Throwable t) { snack("No file picker on this phone", true); }
    }
    @Override protected void onActivityResult(int rc, int res, android.content.Intent data) {
        super.onActivityResult(rc, res, data); if (rc != RC_PARCEL || res != RESULT_OK || data == null || data.getData() == null) return;
        final android.net.Uri u = data.getData(); snack("Checking the parcel…", false);
        bg(new Runnable() { public void run() {
            final java.io.File f = new java.io.File(getCacheDir(), "in.bittiparcel"); String m; boolean bad = false;
            try {
                java.io.InputStream in = getContentResolver().openInputStream(u); java.io.OutputStream out = new java.io.FileOutputStream(f);
                try { byte[] b = new byte[1 << 16]; int n; while ((n = in.read(b)) > 0) out.write(b, 0, n); } finally { in.close(); out.close(); }
                JSONObject r = (JSONObject) Rpc.call("pieces.import", new JSONObject().put("path", f.getAbsolutePath()), 600000); int n = r.optInt("pieces"); String note = r.optString("note", "");
                m = n > 0 ? n + (n == 1 ? " missing piece added" : " missing pieces added") + (note.length() > 0 ? ". " + note : "") : note.length() > 0 ? note : "You already have every piece in this parcel";
            } catch (Throwable t) { m = DetUi.errMsg(t); bad = true; }
            f.delete(); final String fm = m; final boolean fb = bad; ui(new Runnable() { public void run() { snack(fm, fb); } });
        } });
    }
    public void parcelMake() {
        CharSequence cs = null; try { ClipData cd = ((ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE)).getPrimaryClip(); if (cd != null && cd.getItemCount() > 0) cs = cd.getItemAt(0).coerceToText(this); } catch (Throwable ignored) { }
        final String need = cs == null ? "" : cs.toString(); if (!need.contains("bitti-need:1:")) { snack("First copy the need list the other person sent you", true); return; }
        final String dir = Prefs.saveDir(this); snack("Making the parcel…", false);
        bg(new Runnable() { public void run() {
            String m; boolean bad = false; String path = dir + "/pieces-" + System.currentTimeMillis() / 1000 + ".bittiparcel";
            try { JSONObject r = (JSONObject) Rpc.call("pieces.export", new JSONObject().put("need", need).put("path", path), 600000); int n = r.optInt("pieces"); m = "Parcel with " + n + (n == 1 ? " piece" : " pieces") + " saved in your download folder. Send that file back"; } catch (Throwable t) { m = DetUi.errMsg(t); bad = true; }
            final String fm = m; final boolean fb = bad; ui(new Runnable() { public void run() { snack(fm, fb); } });
        } });
    }
    public void copy(String label, String text, String confirm) {
        try {
            ((ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE)).setPrimaryClip(ClipData.newPlainText(label, text));
            snack(confirm, false);
        } catch (Throwable t) { snack("Could not copy: " + DetUi.errMsg(t), true); }
    }
    public void rpc(final String method, final JSONObject params, final String okMsg) {
        bg(new Runnable() { public void run() {
            try {
                Rpc.call(method, params);
                if (okMsg != null) ui(new Runnable() { public void run() { snack(okMsg, false); } });
                fetchFresh();
            } catch (final Throwable t) { ui(new Runnable() { public void run() { snack(DetUi.errMsg(t), true); } }); }
        } });
    }
    public void stream(final int fileIndex, final String path) {
        snack("Opening a player…", false);
        bg(new Runnable() { public void run() {
            try {
                final String url = (String) Rpc.call("stream.url", DetUi.json("id", id, "file", fileIndex));
                ui(new Runnable() { public void run() {
                    try {
                        Intent i = new Intent(Intent.ACTION_VIEW); i.setDataAndType(Uri.parse(url), DetUi.isAudio(path) ? "audio/*" : "video/*");
                        startActivity(Intent.createChooser(i, "Play with"));
                    } catch (ActivityNotFoundException e) { snack("No player found. Install VLC or MX Player.", true); }
                    catch (Throwable e) { snack(DetUi.errMsg(e), true); }
                } });
            } catch (final Throwable t) { ui(new Runnable() { public void run() { snack("Could not stream: " + DetUi.errMsg(t), true); } }); }
        } });
    }
    private String magnetSync() {
        try { Object o = Rpc.call("torrents.magnet", Rpc.id(id)); if (o instanceof String && ((String) o).length() > 0) return (String) o; } catch (Throwable ignored) { }
        JSONObject t = snap;
        if (t != null && t.optString("hash").length() > 0) return "magnet:?xt=urn:btih:" + t.optString("hash") + "&dn=" + Uri.encode(t.optString("name"));
        return null;
    }
    public void copyMagnet() {
        bg(new Runnable() { public void run() {
            final String m = magnetSync();
            ui(new Runnable() { public void run() { if (m == null) snack("No magnet link available yet", true); else copy("magnet", m, "Magnet link copied"); } });
        } });
    }
    public void shareMagnet() {
        bg(new Runnable() { public void run() {
            final String m = magnetSync();
            ui(new Runnable() { public void run() {
                if (m == null) { snack("No magnet link available yet", true); return; }
                try {
                    Intent i = new Intent(Intent.ACTION_SEND); i.setType("text/plain"); i.putExtra(Intent.EXTRA_TEXT, m);
                    if (snap != null) i.putExtra(Intent.EXTRA_SUBJECT, snap.optString("name"));
                    startActivity(Intent.createChooser(i, "Share magnet link"));
                } catch (Throwable t) { snack(DetUi.errMsg(t), true); }
            } });
        } });
    }
    /** Path below the shared storage root ("Download/x"), "" for the root itself, or null when the path is elsewhere. */
    /** The torrent's own subfolder, returned only when it is genuinely a direct child of the save folder; otherwise null. Canonicalising resolves any "..", links or odd name, and the prefix check confines the result. */
    static String childDir(String sp, String nm) {
        if (sp == null || sp.length() == 0 || nm == null || nm.length() == 0) return null;
        try {
            File base = new File(sp).getCanonicalFile();
            File f = new File(base, nm).getCanonicalFile();
            String bp = base.getPath(), fp = f.getCanonicalPath();
            if (f.isDirectory() && fp.startsWith(bp + File.separator) && f.getParentFile() != null && f.getParentFile().equals(base)) return fp;
        } catch (Throwable ignored) { }
        return null;
    }
    static String storageRel(String target) {
        String[] roots = {"/storage/emulated/0", "/sdcard", "/storage/self/primary"};
        for (String r : roots) {
            if (target.equals(r)) return "";
            if (target.startsWith(r + "/")) return target.substring(r.length() + 1);
        }
        return null;
    }
    public void openFolder() {
        JSONObject t = snap; if (t == null) return;
        String sp = t.optString("savePath", ""), nm = t.optString("name", "");
        if (sp.length() == 0) { snack("Save folder unknown", true); return; }
        String c = childDir(sp, nm);
        openFolderAt(c != null ? c : sp);
    }
    private void openFolderAt(String target) {
        while (target.length() > 1 && target.endsWith("/")) target = target.substring(0, target.length() - 1);
        String rel = storageRel(target);
        if (rel != null) {
            try {
                Uri u = DocumentsContract.buildDocumentUri("com.android.externalstorage.documents", "primary:" + rel);
                Intent i = new Intent(Intent.ACTION_VIEW); i.setDataAndType(u, DocumentsContract.Document.MIME_TYPE_DIR);
                i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
                startActivity(i); return;
            } catch (Throwable ignored) { }
            if (rel.startsWith("Download")) {
                try { startActivity(new Intent("android.intent.action.VIEW_DOWNLOADS")); return; } catch (Throwable ignored) { }
            }
        }
        copy("Save path", target, "No file manager opened. Path copied: " + target);
        Toast.makeText(this, target, Toast.LENGTH_LONG).show();
    }
    /** Opens a finished file with another app through its Documents URI. UNVERIFIED on a device: falls back to its folder. */
    public void openFile(String relPath) {
        JSONObject t = snap; if (t == null || relPath == null) return;
        String sp = t.optString("savePath", "");
        if (sp.length() == 0) { snack("Save folder unknown", true); return; }
        File f = new File(sp, relPath);
        if (!f.isFile()) { snack("That file is not on disk yet", true); return; }
        String rel = storageRel(f.getPath());
        String name = f.getName(); int dot = name.lastIndexOf('.');
        String mime = dot >= 0 ? MimeTypeMap.getSingleton().getMimeTypeFromExtension(name.substring(dot + 1).toLowerCase(java.util.Locale.US)) : null;
        if (rel != null) {
            try {
                Uri u = DocumentsContract.buildDocumentUri("com.android.externalstorage.documents", "primary:" + rel);
                Intent i = new Intent(Intent.ACTION_VIEW); i.setDataAndType(u, mime == null ? "*/*" : mime);
                i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
                startActivity(Intent.createChooser(i, "Open with")); return;
            } catch (ActivityNotFoundException e) { snack("No app can open this type of file", true); }
            catch (SecurityException e) { snack("Could not open it directly. Showing the folder.", true); }
            catch (Throwable e) { snack(DetUi.errMsg(e), true); }
        }
        String parent = f.getParent();
        if (parent != null) openFolderAt(parent);
    }

    // ------------------------------------------------------------------ lifecycle
    /** Torrent id from the "id" extra (any number type or numeric string), else from a data URI such as .../torrent/12 or ?id=12. */
    private static int idFrom(Intent i) {
        if (i == null) return -1;
        int v = i.getIntExtra(EXTRA_ID, Integer.MIN_VALUE);
        if (v != Integer.MIN_VALUE) return v;
        try {
            Bundle ex = i.getExtras();
            Object o = ex == null ? null : ex.get(EXTRA_ID);
            if (o instanceof Number) return ((Number) o).intValue();
            if (o instanceof String) return Integer.parseInt(((String) o).trim());
        } catch (Throwable ignored) { }
        try {
            Uri d = i.getData();
            if (d != null) {
                String q = d.getQueryParameter("id");
                return Integer.parseInt(q != null ? q : d.getLastPathSegment());
            }
        } catch (Throwable ignored) { }
        return -1;
    }

    /** Applies the optional "tab" and "open_folder" extras of an intent; extras are consumed so a recreate does not repeat them. */
    private void handleExtras(Intent i, boolean fresh) {
        if (i == null || root == null) return;
        int tab = i.getIntExtra(EXTRA_TAB, -1);
        if (tab >= 0 && tab < 4) { pager.setPage(tab, false); tabs.setPos(tab); i.removeExtra(EXTRA_TAB); }
        boolean of = i.getBooleanExtra(EXTRA_OPEN_FOLDER, false) || i.getBooleanExtra("com.manojbhat.bitti.OPEN_FOLDER", false);
        if (of) { i.removeExtra(EXTRA_OPEN_FOLDER); i.removeExtra("com.manojbhat.bitti.OPEN_FOLDER"); if (fresh) wantFolder = true; }
    }

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        Theme.init(this); themeVer = Theme.version();
        lastDensity = getResources().getConfiguration().densityDpi;
        id = idFrom(getIntent());
        if (id < 0) { finish(); return; }
        Theme.applyWindow(this);
        getWindow().setStatusBarColor(Color.TRANSPARENT); getWindow().setNavigationBarColor(Color.TRANSPARENT);
        getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
        buildUi();
        if (b == null) setupTransitions();
        // Back: no callback is registered. With android:enableOnBackInvokedCallback in the manifest the system plays its own
        // cross-activity animation and finishes this screen; below API 33 onBackPressed() below runs.
        JSONObject c = findIn(BittiService.list);
        if (c != null) { snap = c; apply(c); }
        else { tvName.setText("Loading…"); }
        handleExtras(getIntent(), b == null);
        if (c != null && wantFolder) { wantFolder = false; openFolder(); }
        pollTab(0);
    }

    @Override protected void onNewIntent(Intent i) {
        super.onNewIntent(i);
        setIntent(i);
        if (root == null) return;
        int nid = idFrom(i);
        if (nid < 0) return;
        if (nid != id) switchTo(nid);
        handleExtras(i, true);
        if (wantFolder && snap != null) { wantFolder = false; openFolder(); }
    }

    /** Shows another torrent in this same screen (a notification for a different torrent arrived while Details was open). */
    private void switchTo(int nid) {
        gen++;
        id = nid; snap = null; freshAt = 0; lastPoll = 0; lastSample = 0; gn = 0; leaving = false; confirming = false; wantFolder = false;
        java.util.Arrays.fill(inflight, false);
        buildUi();
        JSONObject c = findIn(BittiService.list);
        if (c != null) { snap = c; apply(c); } else tvName.setText("Loading…");
        pollTab(0);
    }

    /** Back arrow and onBackPressed: when this screen is the task root (opened from a notification) go to the list instead of leaving the app. */
    private void leave() {
        if (isTaskRoot()) {
            try { startActivity(new Intent(this, MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP | Intent.FLAG_ACTIVITY_SINGLE_TOP)); } catch (Throwable ignored) { }
        }
        finish();
    }

    @Override @SuppressWarnings("deprecation") public void onBackPressed() { if (isTaskRoot()) leave(); else super.onBackPressed(); }

    @Override public void finish() {
        super.finish();
        if (Build.VERSION.SDK_INT < 34 && closeRes) {
            int ce = animRes("det_close_enter"), co = animRes("det_close_exit");
            if (ce != 0 && co != 0) overridePendingTransition(ce, co);
        }
    }

    private int animRes(String name) { return getResources().getIdentifier(name, "anim", getPackageName()); }

    /**
     * Open/close transition (R12). Uses res/anim det_open_enter, det_open_exit, det_close_enter, det_close_exit when WP-SVC has
     * added them (looked up by name so this file compiles either way); otherwise the content slides up and fades in by itself.
     */
    private void setupTransitions() {
        int ie = animRes("det_open_enter"), io = animRes("det_open_exit");
        if (ie != 0 && io != 0) {
            resTransition = true;
            int ce = animRes("det_close_enter"), co = animRes("det_close_exit");
            closeRes = ce != 0 && co != 0;
            if (Build.VERSION.SDK_INT >= 34) {
                overrideActivityTransition(OVERRIDE_TRANSITION_OPEN, ie, io);
                if (closeRes) overrideActivityTransition(OVERRIDE_TRANSITION_CLOSE, ce, co);
            } else overridePendingTransition(ie, io);
        } else if (UiMotion.enabled() && root != null) {
            root.setAlpha(0f); root.setTranslationY(DetUi.dp(this, 28));
            root.animate().alpha(1f).translationY(0f).setDuration(UiMotion.dur(this, 300)).setInterpolator(UiMotion.EMPH_DECEL).start();
        }
    }

    @Override protected void onStart() { super.onStart(); BittiService.uiVisible(true); }
    @Override protected void onStop() { super.onStop(); BittiService.uiVisible(false); }
    @Override protected void onResume() {
        super.onResume();
        if (Theme.version() != themeVer) { recreate(); return; }
        resumed = true; ui.removeCallbacks(tick); ui.post(tick);
    }
    @Override protected void onPause() { super.onPause(); resumed = false; ui.removeCallbacks(tick); if (overview != null) overview.setActive(false); if (files != null) files.hideKeyboard(); }
    @Override protected void onDestroy() {
        dead = true; ui.removeCallbacksAndMessages(null);
        super.onDestroy();
    }
    @Override public void onConfigurationChanged(Configuration c) {
        super.onConfigurationChanged(c);
        if (root == null) return;
        if (Theme.followsSystem()) { int v = Theme.version(); Theme.init(this); if (Theme.version() != v) { recreate(); return; } }
        // every dp value in the views was computed at the old density: rebuild rather than keep stale sizes
        if (c.densityDpi != lastDensity) { recreate(); return; }
        Theme.applyBars(this);
        root.requestApplyInsets();   // rotation or unfold: re-apply bars, cutout (side and bottom) and keyboard insets
        root.requestLayout();
    }

    private final Runnable tick = new Runnable() { public void run() { if (!resumed || dead || root == null) return; onTick(); ui.postDelayed(this, 1000); } };

    // ------------------------------------------------------------------ polling
    private JSONObject findIn(JSONArray a) {
        if (a == null) return null;
        for (int i = 0; i < a.length(); i++) { JSONObject o = a.optJSONObject(i); if (o != null && o.optInt("id", -1) == id) return o; }
        return null;
    }

    private void onTick() {
        if (leaving) return;
        long now = SystemClock.uptimeMillis();
        overview.setActive(pager.getPage() == 0);
        if (now - freshAt > 1800) {
            JSONObject c = findIn(BittiService.list);
            if (c != null) snap = c; else confirmMissing();
        }
        if (snap != null) {
            apply(snap);
            if (now - lastSample >= 900) { lastSample = now; pushSample(snap.optDouble("dlRate", 0), snap.optDouble("ulRate", 0)); }
        }
        int pg = pager.getPage();
        if (pg == 3) trackersPage.tick();
        if (now - lastPoll >= 1900) { lastPoll = now; pollTab(pg); }
    }

    private void pushSample(double d, double u) {
        if (gn == SAMPLES) { System.arraycopy(gdl, 1, gdl, 0, SAMPLES - 1); System.arraycopy(gul, 1, gul, 0, SAMPLES - 1); gn--; }
        gdl[gn] = (float) d; gul[gn] = (float) u; gn++;
        float[] a = new float[gn], c = new float[gn];
        System.arraycopy(gdl, 0, a, 0, gn); System.arraycopy(gul, 0, c, 0, gn);
        overview.setGraph(a, c);
    }

    /** Fetches a fresh torrents.list over RPC (off the UI thread) and applies it. */
    void fetchFresh() {
        if (!Rpc.ready()) return;
        final int g = gen;
        bg(new Runnable() { public void run() {
            try {
                final JSONObject t = findIn(Rpc.array("torrents.list", null));
                if (t != null) ui(new Runnable() { public void run() { if (g != gen) return; snap = t; freshAt = SystemClock.uptimeMillis(); apply(t); } });
            } catch (Throwable ignored) { }
        } });
    }

    private void confirmMissing() {
        if (confirming || !Rpc.ready()) return;
        confirming = true;
        final int g = gen;
        bg(new Runnable() { public void run() {
            try {
                final JSONObject t = findIn(Rpc.array("torrents.list", null));
                ui(new Runnable() { public void run() {
                    confirming = false;
                    if (g != gen) return;
                    if (t != null) { snap = t; freshAt = SystemClock.uptimeMillis(); apply(t); }
                    else if (!leaving) { Toast.makeText(DetailsActivity.this, "This torrent was removed", Toast.LENGTH_SHORT).show(); finish(); }
                } });
            } catch (Throwable e) { confirming = false; }
        } });
    }

    private void pollTab(final int page) {
        if (page <= 0 || page > 3 || !Rpc.ready() || inflight[page]) return;
        inflight[page] = true;
        final int g = gen;
        bg(new Runnable() { public void run() {
            try {
                if (page == 1) {
                    final DetFilesPage.Model m = DetFilesPage.build(Rpc.array("torrents.files", Rpc.id(id)));
                    ui(new Runnable() { public void run() { if (g != gen) return; files.setModel(m); tabs.setBadge(1, m.total > 0 ? String.valueOf(m.total) : ""); } });
                } else if (page == 2) {
                    final JSONArray a = Rpc.array("torrents.peers", Rpc.id(id));
                    ui(new Runnable() { public void run() { if (g != gen) return; peersPage.setPeers(a); tabs.setBadge(2, a.length() > 0 ? String.valueOf(a.length()) : ""); } });
                } else {
                    final JSONArray a = Rpc.array("torrents.trackers", Rpc.id(id));
                    ui(new Runnable() { public void run() { if (g != gen) return; trackersPage.setTrackers(a); } });
                }
            } catch (final Throwable e) {
                ui(new Runnable() { public void run() {
                    if (g != gen) return;
                    boolean noMeta = snap != null && !snap.optBoolean("hasMeta", true);
                    if (page == 1) files.setMessage(noMeta ? "Waiting for metadata.\nThe file list appears once the magnet link has been resolved." : "Could not load files: " + DetUi.errMsg(e));
                    else if (page == 2) peersPage.setError(DetUi.errMsg(e));
                    else trackersPage.setError(DetUi.errMsg(e));
                } });
            } finally { inflight[page] = false; }
        } });
    }

    // ------------------------------------------------------------------ apply snapshot to the header and pages
    private long holdUntil; private boolean holdPaused;
    private void apply(JSONObject t) {
        if (SystemClock.uptimeMillis() < holdUntil) {
            boolean isP = "paused".equals(t.optString("state"));
            if (isP == holdPaused) holdUntil = 0; else { try { t.put("state", holdPaused ? "paused" : "downloading"); t.put("dlRate", 0); t.put("ulRate", 0); } catch (Throwable ignored) { } }
        }
        String st = t.optString("state", "");
        int col = DetUi.stateColor(st);
        boolean checking = "checking".equals(st);
        double prog = t.optDouble("progress", 0), size = t.optDouble("size", 0);
        float rv = checking ? (float) t.optDouble("checkProgress", 0) : (float) prog;
        String nm = t.optString("name", "");
        tvName.setText(nm.length() > 0 ? nm : "(unnamed)"); setTitle(nm);
        String label = Fmt.state(st);
        if ("queued".equals(st) && t.optInt("queuePos", -1) >= 0) label += " · #" + (t.optInt("queuePos") + 1);
        if (t.optBoolean("moving", false)) label += " · moving files " + DetUi.pct(t.optDouble("moveProgress", 0));
        if (t.optBoolean("forceStart", false) && !"paused".equals(st)) label += " · forced";
        tvState.setText(label); tvState.setTextColor(col);
        ring.set(rv, col, "downloading".equals(st), DetUi.pct(rv), checking ? "checking" : (size > 0 ? "of " + Fmt.size(size) : ""));
        ring.setSpoken((checking ? "Checking files " : "Progress ") + Fmt.sayPct(rv) + ", " + Fmt.sayState(st) + (size > 0 ? ", of " + Fmt.sayBytes(size) : ""));
        String err = t.optString("error", "");
        if (err.length() > 0) { tvErr.setText(err); tvErr.setVisibility(View.VISIBLE); } else tvErr.setVisibility(View.GONE);

        double dl = t.optDouble("dlRate", 0), ul = t.optDouble("ulRate", 0);
        long eta = (long) t.optDouble("eta", -1);
        String etaS = ("seeding".equals(st) || "finished".equals(st)) ? "Done" : (dl > 0 && Fmt.eta(eta).length() > 0 ? Fmt.eta(eta) : "—");
        tvDown.setText(Fmt.speed(dl)); tvUp.setText(Fmt.speed(ul)); tvEta.setText(etaS);
        tvDown.setContentDescription("Download speed " + Fmt.speed(dl)); tvUp.setContentDescription("Upload speed " + Fmt.speed(ul)); tvEta.setContentDescription("Time left " + etaS);

        if (checking) {
            checkBox.setVisibility(View.VISIBLE);
            checkBar.set((float) t.optDouble("checkProgress", 0), MainActivity.AMB, false);
            checkTv.setText("Checking files · " + DetUi.pct(t.optDouble("checkProgress", 0)));
        } else checkBox.setVisibility(View.GONE);

        cTitle.setText(DetUi.pct(rv) + " · " + label); cTitle.setTextColor(col);
        cSpeeds.setText("↓ " + Fmt.speed(dl) + "   ↑ " + Fmt.speed(ul) + (etaS.equals("—") ? "" : "   · " + etaS));
        cBar.set(rv, col, "downloading".equals(st));

        boolean resumeMode = "paused".equals(st) || "error".equals(st);
        aPause.setGlyph(resumeMode ? DetGlyph.PLAY : DetGlyph.PAUSE); aPause.setLabel(resumeMode ? "Resume" : "Pause"); aPause.setOn(resumeMode);
        aForce.setOn(t.optBoolean("forceStart", false)); aSeq.setOn(t.optBoolean("sequential", false));
        aForce.setContentDescription("Force start, " + (aForce.isOn() ? "on" : "off")); aSeq.setContentDescription("Sequential download, " + (aSeq.isOn() ? "on" : "off"));

        tabs.setBadge(2, t.optInt("peers", 0) > 0 ? String.valueOf(t.optInt("peers")) : "");
        if (t.has("trackersTotal") && t.optInt("trackersTotal") > 0) tabs.setBadge(3, t.optInt("trackersWorking") + "/" + t.optInt("trackersTotal"));
        files.setSavePath(t.optString("savePath", "")); peersPage.setState(st);
        overview.update(t);
        if (wantFolder) { wantFolder = false; openFolder(); }
    }

    // ------------------------------------------------------------------ actions
    private void actPause() {
        if (snap == null) return; haptic(aPause, true);
        String st = snap.optString("state");
        boolean resume = "paused".equals(st) || "error".equals(st);
        try { JSONObject c = new JSONObject(snap.toString()); c.put("state", resume ? "downloading" : "paused"); c.put("dlRate", 0); c.put("ulRate", 0); snap = c; apply(c); holdPaused = !resume; holdUntil = SystemClock.uptimeMillis() + 4000; } catch (Throwable ignored) { }
        rpc(resume ? "torrents.resume" : "torrents.pause", DetUi.json("id", id), null);
    }
    private void actToggle(DetAction a, String method, String key, String onMsg, String offMsg) {
        if (snap == null) return;
        boolean on = !snap.optBoolean(key, false);
        UiHaptic.toggle(a, on);
        a.setOn(on);
        try { snap = new JSONObject(snap.toString()); snap.put(key, on); freshAt = SystemClock.uptimeMillis(); } catch (Throwable ignored) { }
        rpc(method, DetUi.json("id", id, "on", on), on ? onMsg : offMsg);
    }
    private void askRemove() {
        String nm = snap != null ? Fmt.shortName(snap.optString("name"), 30) : "this torrent";
        double bytes = snap != null ? snap.optDouble("size", 0) * Math.min(1.0, snap.optDouble("progress", 0)) : 0;
        RemoveSheet.show(this, new int[]{id}, nm, bytes > 0 ? Fmt.size(bytes) : null, new RemoveSheet.Done() { public void onConfirm(boolean files) { doRemove(files); } });
    }
    private void doRemove(final boolean delFiles) {
        haptic(aRemove, false);
        bg(new Runnable() { public void run() {
            try {
                Rpc.call("torrents.remove", DetUi.json("id", id, "deleteFiles", delFiles));
                ui(new Runnable() { public void run() {
                    leaving = true; snack(delFiles ? "Removed and files deleted" : "Removed from the list", false);
                    ui.postDelayed(new Runnable() { public void run() { if (!dead) finish(); } }, 1000);
                } });
            } catch (final Throwable t) { ui(new Runnable() { public void run() { snack(DetUi.errMsg(t), true); } }); }
        } });
    }
    private AlertDialog.Builder dlg() { return new AlertDialog.Builder(this, Theme.dialogTheme()); }

    // ------------------------------------------------------------------ UI construction
    private void applyCollapse(boolean animate) {
        boolean small = !split.isLandscape() && pager.getPage() != 0;
        expanded.animateTo(small ? 0f : 1f, animate); compact.animateTo(small ? 1f : 0f, animate);
    }

    private void buildUi() {
        final Context c = this;
        root = new FrameLayout(c); root.setBackgroundColor(MainActivity.BG);
        root.setFocusable(true); root.setFocusableInTouchMode(true);   // initial focus stays on the root, so the Files search field never pops the keyboard by itself
        UiInsets.apply(root);   // bars + display cutout (left, top, right, bottom) and the keyboard; root.requestApplyInsets() on rotation

        // ---- header (left pane in landscape)
        ScrollView headScroll = new ScrollView(c); headScroll.setOverScrollMode(View.OVER_SCROLL_NEVER); headScroll.setFillViewport(false);
        LinearLayout head = DetUi.vbox(c);
        headScroll.addView(head, new FrameLayout.LayoutParams(-1, -2));

        LinearLayout bar = DetUi.hbox(c); bar.setPadding(DetUi.dp(c, 4), DetUi.dp(c, 6), DetUi.dp(c, 12), DetUi.dp(c, 2));
        FrameLayout back = new FrameLayout(c);
        back.addView(new DetGlyph(c, DetGlyph.BACK, MainActivity.TXT), new FrameLayout.LayoutParams(DetUi.dp(c, 24), DetUi.dp(c, 24), Gravity.CENTER));
        back.setBackground(DetUi.ripple(c, DetUi.rounded(c, 0x00000000, 24), 24));
        back.setClickable(true); back.setFocusable(true); back.setContentDescription("Back"); DetUi.asButton(back); DetUi.quiet(back.getChildAt(0));
        back.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { leave(); } });
        bar.addView(back, new LinearLayout.LayoutParams(DetUi.dp(c, 48), DetUi.dp(c, 48)));
        tvName = DetUi.tv(c, "", 18, MainActivity.TXT, true); tvName.setMaxLines(2); tvName.setEllipsize(TextUtils.TruncateAt.END);
        if (Build.VERSION.SDK_INT >= 28) tvName.setAccessibilityHeading(true);
        bar.addView(tvName, DetUi.lp(c, 0, -2, 1, 4, 0, 0, 0));
        head.addView(bar);
        tvErr = DetUi.tv(c, "", 12, MainActivity.RED, false); tvErr.setMaxLines(3); tvErr.setEllipsize(TextUtils.TruncateAt.END); tvErr.setVisibility(View.GONE);
        tvErr.setPadding(DetUi.dp(c, 16), 0, DetUi.dp(c, 16), DetUi.dp(c, 4));
        head.addView(tvErr);

        // expanded block: ring, state, big numbers
        LinearLayout ex = DetUi.vbox(c); ex.setGravity(Gravity.CENTER_HORIZONTAL); ex.setPadding(DetUi.dp(c, 12), DetUi.dp(c, 4), DetUi.dp(c, 12), DetUi.dp(c, 6));
        ring = new DetRing(c); ring.setDesired(DetUi.dp(c, 140));
        ex.addView(ring, new LinearLayout.LayoutParams(-2, -2));
        tvState = DetUi.line(c, "", 15, MainActivity.MUT, true); tvState.setGravity(Gravity.CENTER);
        ex.addView(tvState, DetUi.lp(c, -1, -2, 0, 0, 8, 0, 8));
        LinearLayout nums = DetUi.hbox(c); nums.setBackground(DetUi.rounded(c, MainActivity.SURF, 14)); nums.setPadding(DetUi.dp(c, 6), DetUi.dp(c, 10), DetUi.dp(c, 6), DetUi.dp(c, 10));
        tvDown = bigNum(nums, "↓ Download", Theme.DL); tvUp = bigNum(nums, "↑ Upload", MainActivity.GRN); tvEta = bigNum(nums, "Time left", MainActivity.TXT);
        ex.addView(nums, new LinearLayout.LayoutParams(-1, -2));
        expanded = new DetCollapse(c); expanded.addView(ex, new FrameLayout.LayoutParams(-1, -2));
        head.addView(expanded, new LinearLayout.LayoutParams(-1, -2));

        // compact block: one-line summary
        LinearLayout co = DetUi.vbox(c); co.setPadding(DetUi.dp(c, 16), DetUi.dp(c, 4), DetUi.dp(c, 16), DetUi.dp(c, 8));
        cTitle = DetUi.line(c, "", 15, MainActivity.TXT, true); cSpeeds = DetUi.line(c, "", 13, MainActivity.MUT, false);
        cBar = new DetBar(c);
        co.addView(cTitle); co.addView(cSpeeds, DetUi.lp(c, -1, -2, 0, 0, 2, 0, 6)); co.addView(cBar, new LinearLayout.LayoutParams(-1, DetUi.dp(c, 5)));
        compact = new DetCollapse(c); compact.addView(co, new FrameLayout.LayoutParams(-1, -2)); compact.setFrac(0f);
        head.addView(compact, new LinearLayout.LayoutParams(-1, -2));

        // checking bar
        checkBox = DetUi.vbox(c); checkBox.setPadding(DetUi.dp(c, 16), DetUi.dp(c, 2), DetUi.dp(c, 16), DetUi.dp(c, 8)); checkBox.setVisibility(View.GONE);
        checkTv = DetUi.line(c, "", 13, MainActivity.AMB, true); checkBar = new DetBar(c);
        checkBox.addView(checkTv, DetUi.lp(c, -1, -2, 0, 0, 0, 0, 5)); checkBox.addView(checkBar, new LinearLayout.LayoutParams(-1, DetUi.dp(c, 6)));
        head.addView(checkBox);

        // action row
        HorizontalScrollView hs = new HorizontalScrollView(c); hs.setHorizontalScrollBarEnabled(false); hs.setFillViewport(true); hs.setOverScrollMode(View.OVER_SCROLL_NEVER);
        LinearLayout ar = new LinearLayout(c); ar.setOrientation(LinearLayout.HORIZONTAL); ar.setPadding(DetUi.dp(c, 8), DetUi.dp(c, 2), DetUi.dp(c, 8), DetUi.dp(c, 6));
        aPause = new DetAction(c, DetGlyph.PAUSE, "Pause");
        aRecheck = new DetAction(c, DetGlyph.RECHECK, "Recheck");
        aForce = new DetAction(c, DetGlyph.BOLT, "Force start");
        aSeq = new DetAction(c, DetGlyph.SEQ, "Sequential");
        aAnnounce = new DetAction(c, DetGlyph.ANNOUNCE, "Find peers");
        aRemove = new DetAction(c, DetGlyph.TRASH, "Remove"); aRemove.setDanger(true);
        DetAction[] all = {aPause, aRecheck, aForce, aSeq, aAnnounce, aRemove};
        for (DetAction a : all) ar.addView(a, new LinearLayout.LayoutParams(DetUi.dp(c, 68), -2, 1f));
        hs.addView(ar, new FrameLayout.LayoutParams(-1, -2));
        head.addView(hs, new LinearLayout.LayoutParams(-1, -2));
        aPause.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { actPause(); } });
        aRecheck.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { haptic(v, true); rpc("torrents.recheck", DetUi.json("id", id), "Rechecking files"); } });
        aForce.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { actToggle(aForce, "torrents.setForceStart", "forceStart", "Force start on", "Force start off"); } });
        aSeq.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { actToggle(aSeq, "torrents.setSequential", "sequential", "Sequential download on", "Sequential download off"); } });
        aAnnounce.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { haptic(v, true); reannounce(); } });
        aRemove.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { askRemove(); } });

        // ---- tabs + pager (right pane in landscape)
        LinearLayout right = DetUi.vbox(c);
        tabs = new DetTabs(c, new String[]{"Overview", "Files", "Peers", "Trackers"});
        right.addView(tabs, new LinearLayout.LayoutParams(-1, DetUi.dp(c, 48)));
        pager = new DetPager(c);
        overview = new DetOverview(c, this); files = new DetFilesPage(c, this); peersPage = new DetPeersPage(c, this);
        trackersPage = new DetTrackersPage(c, this);
        pager.addPage(overview); pager.addPage(files); pager.addPage(peersPage); pager.addPage(trackersPage);
        right.addView(pager, new LinearLayout.LayoutParams(-1, 0, 1f));
        tabs.setListener(new DetTabs.Listener() { public void onTab(int i) { pager.setPage(i, true); } });
        pager.setListener(new DetPager.Listener() {
            public void onScroll(float pos) { tabs.setPos(pos); }
            public void onPage(int p) { applyCollapse(true); lastPoll = SystemClock.uptimeMillis(); pollTab(p); files.hideKeyboard(); overview.setActive(p == 0 && resumed); }
        });

        split = new DetSplit(c);
        split.addView(headScroll, new ViewGroupLP());
        split.addView(right, new ViewGroupLP());
        split.setMode(new DetSplit.Mode() { public void onMode(boolean land) {
            ring.setDesired(DetUi.dp(DetailsActivity.this, land ? 116 : 140)); applyCollapse(false);
        } });
        root.addView(split, new FrameLayout.LayoutParams(-1, -1));

        snackBar = new DetSnack(c);
        FrameLayout.LayoutParams sl = new FrameLayout.LayoutParams(-1, -2, Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL);
        sl.setMargins(DetUi.dp(c, 12), 0, DetUi.dp(c, 12), DetUi.dp(c, 16));
        root.addView(snackBar, sl);
        setContentView(root);
    }

    private static final class ViewGroupLP extends android.view.ViewGroup.LayoutParams { ViewGroupLP() { super(-1, -1); } }

    private TextView bigNum(LinearLayout parent, String label, int color) {
        Context c = this;
        LinearLayout col = DetUi.vbox(c); col.setGravity(Gravity.CENTER_HORIZONTAL);
        TextView v = DetUi.line(c, "—", 19, color, true); v.setGravity(Gravity.CENTER);
        TextView l = DetUi.line(c, label, 11, MainActivity.MUT, false); l.setGravity(Gravity.CENTER);
        col.addView(v, new LinearLayout.LayoutParams(-1, -2)); col.addView(l, DetUi.lp(c, -1, -2, 0, 0, 3, 0, 0));
        parent.addView(col, new LinearLayout.LayoutParams(0, -2, 1f));
        return v;
    }
}
