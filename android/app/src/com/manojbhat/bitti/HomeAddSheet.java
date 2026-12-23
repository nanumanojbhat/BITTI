// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.app.Activity;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.SharedPreferences;
import android.content.res.ColorStateList;
import android.database.Cursor;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.provider.OpenableColumns;
import android.text.Editable;
import android.text.InputType;
import android.text.TextUtils;
import android.text.TextWatcher;
import android.util.Base64;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.BaseAdapter;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.ProgressBar;
import android.widget.Switch;
import android.widget.TextView;
import org.json.JSONArray;
import org.json.JSONObject;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.TreeSet;

/**
 * Add sheet (UX_PLAN R1). Entry point: HomeAddSheet.open(activity, prefillLink, torrentFiles).
 *
 * Flow for one torrent: the torrent is added PAUSED, the file list is polled (a magnet is force-started only until its
 * metadata arrives, then paused again), the user edits the file selection locally (nothing is sent to the engine while
 * editing), and Start sends only the changed file priorities, the sequential flag, the category and then resumes.
 * Cancel (button, back, scrim) removes the torrent again (deleteFiles=false), so no paused row is left behind.
 * Orphans from a crash mid-sheet are recorded in the 'bitti_ui' prefs and removed by cleanOrphans().
 * Several links or files at once skip the tree and are added together.
 */
final class HomeAddSheet {
    private static final String PREFS = "bitti_ui", ORPHANS = "addOrphans";
    private static final Set<Integer> LIVE = Collections.synchronizedSet(new HashSet<Integer>());
    private static HomeAddSheet current;

    // ------------------------------------------------------------------ public API
    /** prefillLink may be null or empty; torrentFiles may be null or empty. If files are given they win over the link. */
    static void open(MainActivity a, String prefillLink, List<Uri> torrentFiles) {
        if (a == null || a.isFinishing()) return;
        HomeAddSheet old = current;
        if (old != null && old.h != null && old.h.isShowing()) old.h.dismiss();
        HomeAddSheet s = new HomeAddSheet(a);
        current = s;
        s.start(prefillLink == null ? "" : prefillLink.trim(), torrentFiles);
        cleanOrphans(a);
    }

    /**
     * Removes paused torrents that a previous run of the add sheet left behind (app killed while the sheet was open).
     * Safe to call at any time and from any thread; WP-H1 may call it from onCreate. Does nothing until the engine is up.
     */
    static void cleanOrphans(final Context c) {
        final Context app = c.getApplicationContext();
        SharedPreferences sp = app.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        if (sp.getStringSet(ORPHANS, null) == null || sp.getStringSet(ORPHANS, null).isEmpty()) return;
        new Thread(new Runnable() { public void run() {
            try {
                if (!Rpc.ready()) return;
                Set<String> es = new HashSet<String>(app.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getStringSet(ORPHANS, new HashSet<String>()));
                JSONArray rows = Rpc.array("torrents.list", new JSONObject());
                for (String e : es) {
                    String[] p = e.split("\\|", -1);
                    int id; long ts; try { id = Integer.parseInt(p[0]); ts = Long.parseLong(p[2]); } catch (Throwable t) { orphanDrop(app, e); continue; }
                    if (LIVE.contains(id)) continue;
                    JSONObject row = null;
                    for (int i = 0; i < rows.length(); i++) { JSONObject r = rows.optJSONObject(i); if (r != null && r.optInt("id", -1) == id) { row = r; break; } }
                    if (row != null) {
                        String hash = p[1].toLowerCase(Locale.US), rh = row.optString("hash").toLowerCase(Locale.US);
                        long added = row.optLong("addedTime", 0);
                        boolean same = (hash.length() == 0 || rh.length() == 0 || hash.equals(rh)) && (added <= 0 || added >= ts - 10);
                        String st = row.optString("state");
                        if (same && (st.equals("paused") || st.equals("metadata"))) {
                            try { Rpc.call("torrents.remove", Rpc.id(id).put("deleteFiles", false)); } catch (Throwable ignored) { }
                        }
                    }
                    orphanDrop(app, e);
                }
            } catch (Throwable ignored) { }
        } }, "bitti-orphans").start();
    }

    // ------------------------------------------------------------------ state
    private static final int ST_INPUT = 0, ST_FETCH = 1, ST_REVIEW = 2, ST_MULTI = 3, ST_MSG = 4;

    private static final class Item { String uri; byte[] data; String name; String hash; }

    private final MainActivity a;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private UiSheet.Handle h;
    private int stage = -1;

    private volatile boolean cancelled, committed;
    private volatile int id = -1;
    private volatile boolean owned, forced;
    private String torrentName = "";
    private String torrentHash = "";
    private long startedMs;

    // fetch stage views
    private TextView fetchTitle, fetchSub;

    // review stage
    private DetFilesPage.Model model;
    private final Map<Integer, Integer> initPrio = new HashMap<Integer, Integer>();
    private final Map<String, DetFilesPage.Row> folderByKey = new HashMap<String, DetFilesPage.Row>();
    private final Set<String> collapsed = new HashSet<String>();
    private final List<DetFilesPage.Row> vis = new ArrayList<DetFilesPage.Row>();
    private ListView tree;
    private TreeAdapter treeAdapter;
    private TextView sumView, spaceView, startBtn;
    private Switch swPaused, swSeq;
    private String category = "";
    private LinearLayout catRow;
    private EditText catNew;
    private boolean catNewShown;
    private boolean startEnabled;

    // multi stage
    private List<Item> multi;

    private HomeAddSheet(MainActivity a) { this.a = a; }

    // ------------------------------------------------------------------ small helpers
    private int dp(float v) { return Ui.dp(a, v); }
    private SharedPreferences uip() { return a.getSharedPreferences(PREFS, Context.MODE_PRIVATE); }

    private TextView button(String label, int bg, int fg, View.OnClickListener l) {
        TextView t = Ui.line(a, label, 15, fg, true);
        t.setGravity(Gravity.CENTER); t.setMinHeight(dp(48)); t.setPadding(dp(16), 0, dp(16), 0);
        t.setBackground(Ui.ripple(Ui.rounded(a, bg, 14), Theme.RIPPLE));
        t.setClickable(true); t.setFocusable(true); t.setContentDescription(label); t.setOnClickListener(l);
        return t;
    }

    private void setEnabledLook(TextView b, boolean on) { b.setEnabled(on); b.setAlpha(on ? 1f : 0.4f); }

    private View footer(String left, View.OnClickListener leftClick, String right, View.OnClickListener rightClick) {
        LinearLayout f = Ui.hbox(a); f.setPadding(dp(20), dp(10), dp(20), dp(12));
        if (left != null) f.addView(button(left, MainActivity.SURF2, MainActivity.TXT, leftClick), Ui.lp(a, 0, -2, 1, 0, 0, right != null ? 10 : 0, 0));
        if (right != null) {
            startBtn = button(right, MainActivity.ACC, Theme.ON_ACC, rightClick);
            f.addView(startBtn, Ui.lp(a, 0, -2, left != null ? 1.4f : 1, 0, 0, 0, 0));
        }
        return f;
    }

    private View.OnClickListener closeClick() { return new View.OnClickListener() { public void onClick(View v) { if (h != null) h.dismiss(); } }; }

    private void swapContent(View content, View footer, String title) {
        if (h == null) return;
        h.setTitle(title);
        h.setContent(content);
        h.setFooter(footer);
        if (UiMotion.enabled()) { content.setAlpha(0f); content.animate().alpha(1f).setDuration(UiMotion.dur(a, 140)).start(); }
    }

    private void post(Runnable r) { ui.post(r); }

    // ------------------------------------------------------------------ start
    private void start(String prefill, List<Uri> files) {
        View empty = new View(a);
        h = UiSheet.show(a, empty, "Add torrent");
        h.setOnDismiss(new Runnable() { public void run() { onClosed(); } });
        if (files != null && !files.isEmpty()) { loadFiles(files); return; }
        List<Item> single = parseLinks(prefill);
        if (single.size() == 1 && !prefill.contains("\n")) { beginSingle(single.get(0)); return; }
        showInput(prefill);
    }

    private void loadFiles(final List<Uri> files) {
        showFetch("Reading file", files.size() > 1 ? files.size() + " files" : "");
        new Thread(new Runnable() { public void run() {
            final List<Item> items = new ArrayList<Item>();
            String err = null;
            for (Uri u : files) {
                try {
                    InputStream in = a.getContentResolver().openInputStream(u);
                    if (in == null) throw new java.io.IOException("cannot open");
                    ByteArrayOutputStream bo = new ByteArrayOutputStream(); byte[] b = new byte[16384]; int n;
                    while ((n = in.read(b)) > 0) { bo.write(b, 0, n); if (bo.size() > 12 << 20) break; }
                    in.close();
                    Item it = new Item(); it.data = bo.toByteArray(); it.name = displayName(u); it.hash = infoHash(it.data);
                    if (it.data.length == 0) throw new java.io.IOException("empty file");
                    items.add(it);
                } catch (Throwable t) { err = "Could not read that file: " + MainActivity.errText(t); }
            }
            final String ferr = err;
            post(new Runnable() { public void run() {
                if (cancelled || h == null || !h.isShowing()) return;
                if (items.isEmpty()) { showMessage("Could not add", ferr != null ? ferr : "No usable file.", true); return; }
                if (ferr != null) a.snackErr(ferr);
                if (items.size() == 1) beginSingle(items.get(0)); else showMulti(items);
            } });
        } }, "bitti-add-read").start();
    }

    private String displayName(Uri u) {
        Cursor c = null;
        try {
            c = a.getContentResolver().query(u, new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null);
            if (c != null && c.moveToFirst()) { String s = c.getString(0); if (s != null && s.length() > 0) return s; }
        } catch (Throwable ignored) { } finally { if (c != null) c.close(); }
        String l = u.getLastPathSegment(); return l == null ? "torrent" : l;
    }

    // ------------------------------------------------------------------ link parsing
    /** 0 magnet, 1 web link, 2 bare info hash, 3 unrecognised. Same rules as MainActivity.kind. */
    static int kind(String l) {
        String low = l.toLowerCase(Locale.US);
        if (low.startsWith("magnet:?")) return low.contains("xt=urn:bt") ? 0 : 3;
        if (low.startsWith("http://") || low.startsWith("https://")) return l.indexOf(' ') < 0 ? 1 : 3;
        if (l.matches("[0-9a-fA-F]{40}") || l.matches("[A-Za-z2-7]{32}")) return 2;
        return 3;
    }

    private List<Item> parseLinks(String text) {
        List<Item> out = new ArrayList<Item>();
        for (String l : text.split("[\\r\\n]+")) {
            l = l.trim(); if (l.length() == 0) continue;
            int k = kind(l); if (k == 3) continue;
            if (k == 2) l = "magnet:?xt=urn:btih:" + l;
            Item it = new Item(); it.uri = l; it.hash = magnetHash(l); it.name = nameOf(l);
            out.add(it);
        }
        return out;
    }

    private static String nameOf(String l) {
        try {
            int i = l.indexOf("dn=");
            if (i >= 0) { int e = l.indexOf('&', i); String v = l.substring(i + 3, e < 0 ? l.length() : e); return Uri.decode(v.replace('+', ' ')); }
        } catch (Throwable ignored) { }
        String s = l; int q = s.indexOf('?'); if (q > 0 && !s.toLowerCase(Locale.US).startsWith("magnet")) s = s.substring(0, q);
        int sl = s.lastIndexOf('/'); if (sl >= 0 && sl < s.length() - 1) s = s.substring(sl + 1);
        return Fmt.shortName(s, 60);
    }

    /** Lower-case hex info hash of a magnet link, or null. */
    static String magnetHash(String m) {
        try {
            String low = m.toLowerCase(Locale.US);
            int i = low.indexOf("urn:btih:"); if (i < 0) return null;
            int s = i + 9, e = s; while (e < m.length() && m.charAt(e) != '&') e++;
            String v = m.substring(s, e);
            if (v.matches("[0-9a-fA-F]{40}")) return v.toLowerCase(Locale.US);
            if (v.matches("[A-Za-z2-7]{32}")) return base32Hex(v.toUpperCase(Locale.US));
        } catch (Throwable ignored) { }
        return null;
    }

    private static String base32Hex(String s) {
        String al = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567"; long buf = 0; int bits = 0; StringBuilder sb = new StringBuilder();
        for (int i = 0; i < s.length(); i++) {
            buf = (buf << 5) | al.indexOf(s.charAt(i)); bits += 5;
            while (bits >= 8) { int b = (int) ((buf >> (bits - 8)) & 0xFF); bits -= 8; sb.append(String.format(Locale.US, "%02x", b)); }
            buf &= (1L << bits) - 1;
        }
        return sb.toString();
    }

    /** Info hash of .torrent bytes (SHA-1 of the bencoded "info" value), or null when the file cannot be parsed. */
    static String infoHash(byte[] b) {
        try {
            if (b.length < 2 || b[0] != 'd') return null;
            int i = 1;
            while (i < b.length && b[i] != 'e') {
                int ke = bskip(b, i); int colon = i; while (b[colon] != ':') colon++;
                String key = new String(b, colon + 1, ke - colon - 1, "ISO-8859-1");
                int ve = bskip(b, ke);
                if (key.equals("info")) {
                    MessageDigest md = MessageDigest.getInstance("SHA-1"); md.update(b, ke, ve - ke);
                    StringBuilder sb = new StringBuilder(); for (byte x : md.digest()) sb.append(String.format(Locale.US, "%02x", x & 0xFF));
                    return sb.toString();
                }
                i = ve;
            }
        } catch (Throwable ignored) { }
        return null;
    }
    private static int bskip(byte[] b, int i) {
        byte c = b[i];
        if (c == 'i') { while (b[i] != 'e') i++; return i + 1; }
        if (c == 'l' || c == 'd') { i++; while (b[i] != 'e') i = bskip(b, i); return i + 1; }
        int n = 0; while (b[i] != ':') { n = n * 10 + (b[i] - '0'); i++; }
        return i + 1 + n;
    }

    private static boolean inList(String hash) {
        if (hash == null || hash.length() == 0) return false;
        JSONArray ls = BittiService.list; if (ls == null) return false;
        for (int i = 0; i < ls.length(); i++) { JSONObject t = ls.optJSONObject(i); if (t != null && hash.equalsIgnoreCase(t.optString("hash"))) return true; }
        return false;
    }

    // ------------------------------------------------------------------ stage: input
    private void showInput(String prefill) {
        stage = ST_INPUT;
        LinearLayout box = Ui.vbox(a); box.setPadding(dp(20), dp(4), dp(20), dp(8));
        final EditText et = new EditText(a);
        et.setHint("Magnet links or .torrent web addresses, one per line");
        et.setHintTextColor(MainActivity.MUT); et.setTextColor(MainActivity.TXT); et.setTextSize(14);
        et.setBackground(Ui.rounded(a, MainActivity.SURF2, 14)); et.setPadding(dp(14), dp(12), dp(14), dp(12));
        et.setSingleLine(false); et.setMinLines(3); et.setMaxLines(6); et.setGravity(Gravity.TOP | Gravity.START);
        et.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_MULTI_LINE | InputType.TYPE_TEXT_VARIATION_URI);
        et.setContentDescription("Magnet link or web address");
        et.setText(prefill == null ? "" : prefill);
        box.addView(et, new LinearLayout.LayoutParams(-1, -2));
        final TextView hint = Ui.tv(a, "", 12.5f, MainActivity.MUT, false); hint.setPadding(dp(2), dp(8), dp(2), dp(4));
        box.addView(hint, new LinearLayout.LayoutParams(-1, -2));
        LinearLayout acts = Ui.hbox(a);
        acts.addView(button("Paste", MainActivity.SURF2, MainActivity.TXT, new View.OnClickListener() { public void onClick(View v) {
            try {
                ClipData cd = ((ClipboardManager) a.getSystemService(Context.CLIPBOARD_SERVICE)).getPrimaryClip();
                if (cd != null && cd.getItemCount() > 0) {
                    CharSequence cs = cd.getItemAt(0).coerceToText(a); String cur = et.getText().toString();
                    et.setText(cur.length() == 0 ? cs : cur + "\n" + cs); et.setSelection(et.getText().length());
                }
            } catch (Throwable ignored) { }
        } }), Ui.lp(a, 0, -2, 1, 0, 0, 10, 0));
        acts.addView(button(".torrent file", MainActivity.SURF2, MainActivity.TXT, new View.OnClickListener() { public void onClick(View v) {
            committed = true; // nothing was added yet; the file picker returns through MainActivity and re-opens this sheet
            if (h != null) h.dismiss();
            a.pickTorrent();
        } }), Ui.lp(a, 0, -2, 1.4f, 0, 0, 0, 0));
        box.addView(acts, new LinearLayout.LayoutParams(-1, -2));

        final TextView[] go = new TextView[1];
        View f = footer("Cancel", closeClick(), "Continue", new View.OnClickListener() { public void onClick(View v) {
            List<Item> items = parseLinks(et.getText().toString());
            if (items.isEmpty()) { UiHaptic.reject(v); return; }
            if (h != null) h.hideKeyboard();
            if (items.size() == 1) beginSingle(items.get(0)); else showMulti(items);
        } });
        go[0] = startBtn;

        final TextWatcher tw = new TextWatcher() {
            public void beforeTextChanged(CharSequence s, int x, int y, int z) { }
            public void onTextChanged(CharSequence s, int x, int y, int z) { }
            public void afterTextChanged(Editable e) {
                int m = 0, w = 0, bad = 0;
                for (String l : e.toString().split("[\\r\\n]+")) { l = l.trim(); if (l.length() == 0) continue; int k = kind(l); if (k == 0 || k == 2) m++; else if (k == 1) w++; else bad++; }
                int ok = m + w;
                StringBuilder sb = new StringBuilder();
                if (m > 0) sb.append(m).append(m == 1 ? " magnet link" : " magnet links");
                if (w > 0) { if (sb.length() > 0) sb.append(", "); sb.append(w).append(w == 1 ? " web link" : " web links"); }
                if (ok > 0) sb.append(" ready");
                if (bad > 0) { if (sb.length() > 0) sb.append(". "); sb.append(bad).append(bad == 1 ? " line is not a magnet or link" : " lines are not magnets or links"); }
                hint.setText(sb.length() == 0 ? "Paste a magnet link or a web address ending in .torrent." : sb.toString());
                hint.setTextColor(bad > 0 ? MainActivity.AMB : ok > 0 ? MainActivity.GRN : MainActivity.MUT);
                go[0].setText(ok > 1 ? "Review " + ok : "Continue");
                setEnabledLook(go[0], ok > 0);
            }
        };
        et.addTextChangedListener(tw);
        swapContent(box, f, "Add torrent");
        tw.afterTextChanged(et.getText());
        if (et.getText().length() == 0) h.showKeyboard(et);
    }

    // ------------------------------------------------------------------ stage: message (error, duplicate)
    private void showMessage(String title, String text, boolean reject) {
        stage = ST_MSG;
        LinearLayout box = Ui.vbox(a); box.setPadding(dp(20), dp(8), dp(20), dp(12));
        TextView t = Ui.tv(a, title, 15, MainActivity.TXT, true); box.addView(t, new LinearLayout.LayoutParams(-1, -2));
        TextView s = Ui.tv(a, text, 13.5f, MainActivity.MUT, false); s.setLineSpacing(0, 1.15f);
        box.addView(s, Ui.lp(a, -1, -2, 0, 0, 6, 0, 0));
        swapContent(box, footer("Close", closeClick(), null, null), "Add torrent");
        if (reject && h != null) UiHaptic.reject(box);
    }

    // ------------------------------------------------------------------ stage: fetching
    private void showFetch(String title, String sub) {
        stage = ST_FETCH;
        LinearLayout box = Ui.hbox(a); box.setPadding(dp(20), dp(12), dp(20), dp(16));
        ProgressBar pb = new ProgressBar(a); pb.setIndeterminate(true);
        pb.setIndeterminateTintList(ColorStateList.valueOf(MainActivity.ACC));
        pb.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        box.addView(pb, Ui.lp(a, 32, 32, 0, 0, 0, 16, 0));
        LinearLayout col = Ui.vbox(a);
        fetchTitle = Ui.tv(a, title, 15, MainActivity.TXT, true);
        fetchSub = Ui.tv(a, sub, 12.5f, MainActivity.MUT, false); fetchSub.setLineSpacing(0, 1.12f);
        col.addView(fetchTitle, new LinearLayout.LayoutParams(-1, -2));
        col.addView(fetchSub, Ui.lp(a, -1, -2, 0, 0, 3, 0, 0));
        box.addView(col, new LinearLayout.LayoutParams(0, -2, 1f));
        box.setContentDescription(title);
        swapContent(box, footer("Cancel", closeClick(), null, null), "Add torrent");
    }

    private void fetchStatus(final String title, final String sub) {
        post(new Runnable() { public void run() {
            if (stage != ST_FETCH || fetchTitle == null) return;
            fetchTitle.setText(title); fetchSub.setText(sub);
        } });
    }

    // ------------------------------------------------------------------ single torrent: add, wait for files
    private void beginSingle(final Item it) {
        showFetch("Adding", "");
        startedMs = System.currentTimeMillis();
        new Thread(new Runnable() { public void run() { quickAdd(it); } }, "bitti-add-flow").start();
    }

    private void failUi(final String title, final String text) {
        post(new Runnable() { public void run() { if (!cancelled && h != null && h.isShowing()) showMessage(title, text, true); } });
    }

    /** Adds at once (running, all files) and closes the sheet. Metadata, file list and file choice all happen afterwards from the list and Details. */
    private void quickAdd(final Item it) {
        try {
            if (!a.waitReady()) { failUi("Engine not ready", "The engine is still starting. Try again in a moment."); return; }
            if (it.hash != null && inList(it.hash)) { dup(it.name); return; }
            JSONObject p = new JSONObject().put("paused", false);
            if (it.uri != null) p.put("uri", it.uri); else p.put("torrentBase64", Base64.encodeToString(it.data, Base64.NO_WRAP));
            long t0 = System.currentTimeMillis() / 1000;
            Object r = Rpc.call("torrents.add", p, 20000);
            int nid = r instanceof JSONObject ? ((JSONObject) r).optInt("id", -1) : -1;
            if (nid < 0) { failUi("Could not add", "The engine did not return a torrent."); return; }
            JSONObject row = rowOf(nid);
            long added = row == null ? 0 : row.optLong("addedTime", 0);
            final boolean existing = added > 0 && added < t0 - 3;
            committed = true;
            post(new Runnable() { public void run() { if (h != null && h.isShowing()) h.dismiss(); try { UiHaptic.confirm(a.view()); } catch (Throwable ignored) { } } });
            a.snack(existing ? "Already in your list" : "Added. Pick files any time from the torrent.");
            try { a.refreshNow(); } catch (Throwable ignored) { }
        } catch (Rpc.RpcError e) {
            failUi("Could not add", e.getMessage() == null ? "The engine refused this link." : e.getMessage());
        } catch (Throwable e) {
            failUi("Could not add", MainActivity.errText(e));
        }
    }

    private void flow(Item it) {
        try {
            if (!a.waitReady()) { failUi("Engine not ready", "The engine is still starting. Try again in a moment."); return; }
            if (it.hash != null && inList(it.hash)) { dup(it.name); return; }
            JSONObject p = new JSONObject().put("paused", true);
            if (it.uri != null) p.put("uri", it.uri); else p.put("torrentBase64", Base64.encodeToString(it.data, Base64.NO_WRAP));
            long t0 = System.currentTimeMillis() / 1000;
            Object r = Rpc.call("torrents.add", p, 60000);
            int nid = r instanceof JSONObject ? ((JSONObject) r).optInt("id", -1) : -1;
            if (nid < 0) { failUi("Could not add", "The engine did not return a torrent."); return; }
            JSONObject row = rowOf(nid);
            long added = row == null ? 0 : row.optLong("addedTime", 0);
            if (added > 0 && added < t0 - 3) { dup(row.optString("name", it.name)); return; } // the engine returned an existing torrent
            id = nid; owned = true; LIVE.add(nid);
            torrentHash = row != null && row.optString("hash").length() > 0 ? row.optString("hash") : it.hash == null ? "" : it.hash;
            orphanPut(a, nid, torrentHash, t0);
            torrentName = row != null && row.optString("name").length() > 0 ? row.optString("name") : it.name == null ? "" : it.name;
            if (cancelled) { removeOwned(); return; }

            JSONArray fs = filesOf(nid);
            int ioFails = 0;
            if (fs == null || fs.length() == 0) {
                try { Rpc.call("torrents.setForceStart", Rpc.id(nid).put("on", true)); forced = true; } catch (Throwable ignored) { }
                post(new Runnable() { public void run() { if (stage == ST_FETCH && fetchTitle != null) fetchTitle.setText("Fetching file list"); } });
                long begin = System.currentTimeMillis();
                while (!cancelled) {
                    try { Thread.sleep(500); } catch (InterruptedException e) { break; }
                    try { fs = filesOf(nid); ioFails = 0; } catch (Rpc.RpcError e) { fs = null; ioFails = 0; } catch (Throwable e) { fs = null; ioFails++; }
                    if (fs != null && fs.length() > 0) break;
                    if (ioFails > 12) { failUi("Could not add", "Lost contact with the engine."); return; }
                    JSONObject live = BittiService.find(nid);
                    long secs = (System.currentTimeMillis() - begin) / 1000;
                    int peers = live == null ? 0 : live.optInt("peers", 0), seeds = live == null ? 0 : live.optInt("seeds", 0);
                    String sub = secs + " s  ·  " + peers + (peers == 1 ? " peer" : " peers") + ", " + seeds + (seeds == 1 ? " seed" : " seeds");
                    if (secs >= 60) sub += "\nStill looking. A magnet link needs at least one peer that has the file list.";
                    fetchStatus("Fetching file list", sub);
                }
            }
            if (cancelled) { removeOwned(); return; }
            // Hold the torrent again before the user decides: no data should flow until Start.
            if (forced) { try { Rpc.call("torrents.setForceStart", Rpc.id(nid).put("on", false)); } catch (Throwable ignored) { } forced = false; }
            try { Rpc.call("torrents.pause", Rpc.id(nid)); } catch (Throwable ignored) { }
            JSONObject row2 = rowOf(nid);
            if (row2 != null) {
                if (row2.optString("name").length() > 0) torrentName = row2.optString("name");
                if (row2.optString("hash").length() > 0 && !row2.optString("hash").equalsIgnoreCase(torrentHash)) { torrentHash = row2.optString("hash"); orphanPut(a, nid, torrentHash, t0); }
            }
            final DetFilesPage.Model m = DetFilesPage.build(fs);
            if (m.fileRows.isEmpty()) { removeOwned(); failUi("Nothing to download", "This torrent has no files."); return; }
            post(new Runnable() { public void run() {
                if (cancelled || h == null || !h.isShowing()) return;
                model = m; showReview();
            } });
        } catch (Rpc.RpcError e) {
            failUi("Could not add", e.getMessage() == null ? "The engine refused this link." : e.getMessage());
            if (owned) removeOwned();
        } catch (Throwable e) {
            failUi("Could not add", MainActivity.errText(e));
            if (owned) removeOwned();
        }
    }

    private void dup(final String name) {
        post(new Runnable() { public void run() {
            if (cancelled || h == null || !h.isShowing()) return;
            showMessage("Already in your list", name == null || name.length() == 0 ? "This torrent is already added." : name, true);
        } });
    }

    private JSONObject rowOf(int nid) {
        try {
            JSONArray rows = Rpc.array("torrents.list", new JSONObject());
            for (int i = 0; i < rows.length(); i++) { JSONObject r = rows.optJSONObject(i); if (r != null && r.optInt("id", -1) == nid) return r; }
        } catch (Throwable ignored) { }
        return null;
    }

    private JSONArray filesOf(int nid) throws Exception {
        Object o = Rpc.call("torrents.files", Rpc.id(nid), 20000);
        return o instanceof JSONArray ? (JSONArray) o : new JSONArray();
    }

    /** Called from any thread when the sheet closes without Start (or Start never happened). */
    private void onClosed() {
        if (current == this) current = null;
        if (committed) return;
        cancelled = true;
        if (owned && id >= 0) new Thread(new Runnable() { public void run() { removeOwned(); } }, "bitti-add-cancel").start();
    }

    private synchronized void removeOwned() {
        int nid = id;
        if (!owned || nid < 0) return;
        owned = false;
        try {
            if (forced) { try { Rpc.call("torrents.setForceStart", Rpc.id(nid).put("on", false)); } catch (Throwable ignored) { } }
            Rpc.call("torrents.remove", Rpc.id(nid).put("deleteFiles", false));
        } catch (Throwable ignored) { }
        orphanDropId(a, nid); LIVE.remove(nid);
        try { a.refreshNow(); } catch (Throwable ignored) { }
    }

    // ------------------------------------------------------------------ orphan bookkeeping (bitti_ui prefs)
    private static synchronized void orphanPut(Context c, int id, String hash, long ts) {
        SharedPreferences sp = c.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        Set<String> s = new HashSet<String>(sp.getStringSet(ORPHANS, new HashSet<String>()));
        String pre = id + "|"; Set<String> drop = new HashSet<String>(); for (String e : s) if (e.startsWith(pre)) drop.add(e);
        s.removeAll(drop); s.add(id + "|" + (hash == null ? "" : hash.toLowerCase(Locale.US)) + "|" + ts);
        sp.edit().putStringSet(ORPHANS, s).commit();
    }
    private static synchronized void orphanDrop(Context c, String entry) {
        SharedPreferences sp = c.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        Set<String> s = new HashSet<String>(sp.getStringSet(ORPHANS, new HashSet<String>())); s.remove(entry);
        sp.edit().putStringSet(ORPHANS, s).commit();
    }
    private static synchronized void orphanDropId(Context c, int id) {
        SharedPreferences sp = c.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        Set<String> s = new HashSet<String>(sp.getStringSet(ORPHANS, new HashSet<String>())); String pre = id + "|";
        Set<String> drop = new HashSet<String>(); for (String e : s) if (e.startsWith(pre)) drop.add(e);
        s.removeAll(drop); sp.edit().putStringSet(ORPHANS, s).commit();
    }

    // ------------------------------------------------------------------ stage: review (file tree)
    private static final class Box extends View {
        int state; // 0 none, 1 some, 2 all
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG); private final RectF rf = new RectF();
        Box(Context c) { super(c); }
        @Override protected void onDraw(Canvas cv) {
            float s = Ui.dpf(getContext(), 20), cx = getWidth() / 2f, cy = getHeight() / 2f;
            rf.set(cx - s / 2, cy - s / 2, cx + s / 2, cy + s / 2);
            float rad = Ui.dpf(getContext(), 5);
            if (state == 0) {
                p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(Ui.dpf(getContext(), 2)); p.setColor(MainActivity.MUT);
                rf.inset(Ui.dpf(getContext(), 1), Ui.dpf(getContext(), 1)); cv.drawRoundRect(rf, rad, rad, p);
            } else {
                p.setStyle(Paint.Style.FILL); p.setColor(MainActivity.ACC); cv.drawRoundRect(rf, rad, rad, p);
                if (state == 2) Ui.icon(cv, Ui.CHECK, cx, cy, s * 0.86f, Theme.ON_ACC, p);
                else { p.setColor(Theme.ON_ACC); float w = s * 0.5f, t = Ui.dpf(getContext(), 2); cv.drawRoundRect(cx - w / 2, cy - t / 2, cx + w / 2, cy + t / 2, t / 2, t / 2, p); }
            }
        }
    }
    private static final class Chev extends View {
        boolean open; private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        Chev(Context c) { super(c); }
        @Override protected void onDraw(Canvas cv) { Ui.icon(cv, open ? Ui.CHEV_DOWN : Ui.CHEV_RIGHT, getWidth() / 2f, getHeight() / 2f, getWidth() * 0.9f, MainActivity.MUT, p); }
    }

    private void showReview() {
        stage = ST_REVIEW;
        for (DetFilesPage.Row r : model.fileRows) initPrio.put(r.index, r.priority);
        folderByKey.clear();
        for (DetFilesPage.Row r : model.rows) if (r.folder) folderByKey.put(r.key, r);
        // Large trees start with every folder below the top level collapsed so the list stays short.
        if (model.fileRows.size() > 60) for (DetFilesPage.Row r : model.rows) if (r.folder && r.depth >= 1) collapsed.add(r.key);

        LinearLayout box = Ui.vbox(a); box.setPadding(dp(20), dp(2), dp(20), dp(6));
        TextView nm = Ui.tv(a, torrentName.length() > 0 ? torrentName : "Torrent", 15, MainActivity.TXT, true);
        nm.setMaxLines(2); nm.setEllipsize(TextUtils.TruncateAt.MIDDLE);
        box.addView(nm, new LinearLayout.LayoutParams(-1, -2));
        box.addView(Ui.line(a, Fmt.size(model.totalSize) + "  ·  " + model.total + (model.total == 1 ? " file" : " files"), 12.5f, MainActivity.MUT, false), Ui.lp(a, -1, -2, 0, 0, 3, 0, 8));

        if (model.total > 1) {
            LinearLayout chips = Ui.hbox(a);
            chips.addView(chip("All", new View.OnClickListener() { public void onClick(View v) { bulk(0); } }), Ui.lp(a, 0, -2, 1, 0, 0, 8, 0));
            chips.addView(chip("None", new View.OnClickListener() { public void onClick(View v) { bulk(1); } }), Ui.lp(a, 0, -2, 1, 0, 0, 8, 0));
            chips.addView(chip("Largest only", new View.OnClickListener() { public void onClick(View v) { bulk(2); } }), Ui.lp(a, 0, -2, 1.4f, 0, 0, 0, 0));
            box.addView(chips, Ui.lp(a, -1, -2, 0, 0, 0, 0, 6));
        }

        tree = new ListView(a);
        tree.setDivider(null); tree.setSelector(android.R.color.transparent); tree.setOverScrollMode(View.OVER_SCROLL_NEVER);
        tree.setBackground(Ui.rounded(a, Theme.isLight() ? MainActivity.SURF2 : MainActivity.BG, 14));
        treeAdapter = new TreeAdapter(); tree.setAdapter(treeAdapter);
        tree.setOnTouchListener(new View.OnTouchListener() { public boolean onTouch(View v, MotionEvent e) {
            if (tree.canScrollVertically(1) || tree.canScrollVertically(-1)) v.getParent().requestDisallowInterceptTouchEvent(true);
            return false;
        } });
        tree.setContentDescription("Files");
        box.addView(tree, new LinearLayout.LayoutParams(-1, dp(120)));

        sumView = Ui.tv(a, "", 13.5f, MainActivity.TXT, true);
        box.addView(sumView, Ui.lp(a, -1, -2, 0, 2, 12, 0, 0));
        spaceView = Ui.tv(a, "", 12.5f, MainActivity.MUT, false); spaceView.setLineSpacing(0, 1.12f);
        box.addView(spaceView, Ui.lp(a, -1, -2, 0, 2, 3, 0, 0));

        // Category
        box.addView(Ui.tv(a, "Category", 12.5f, MainActivity.MUT, false), Ui.lp(a, -1, -2, 0, 2, 14, 0, 6));
        HorizontalScrollView hs = new HorizontalScrollView(a); hs.setHorizontalScrollBarEnabled(false); hs.setOverScrollMode(View.OVER_SCROLL_NEVER);
        catRow = Ui.hbox(a); hs.addView(catRow, new ViewGroup.LayoutParams(-2, -2));
        box.addView(hs, new LinearLayout.LayoutParams(-1, -2));
        catNew = new EditText(a); catNew.setSingleLine(true); catNew.setHint("Category name"); catNew.setHintTextColor(MainActivity.MUT); catNew.setTextColor(MainActivity.TXT); catNew.setTextSize(14);
        catNew.setBackground(Ui.rounded(a, MainActivity.SURF2, 12)); catNew.setPadding(dp(14), dp(10), dp(14), dp(10)); catNew.setMinHeight(dp(48));
        catNew.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_SENTENCES);
        catNew.setImeOptions(android.view.inputmethod.EditorInfo.IME_ACTION_DONE);
        catNew.setContentDescription("New category name");
        catNew.addTextChangedListener(new TextWatcher() {
            public void beforeTextChanged(CharSequence s, int x, int y, int z) { }
            public void onTextChanged(CharSequence s, int x, int y, int z) { }
            public void afterTextChanged(Editable e) { String t = e.toString().trim(); if (t.length() > 24) t = t.substring(0, 24); category = t.replace('|', ' '); }
        });
        catNew.setVisibility(View.GONE);
        box.addView(catNew, Ui.lp(a, -1, -2, 0, 0, 8, 0, 0));
        catNewShown = false;
        buildCats();

        // Toggles
        swPaused = toggleRow(box, "Start paused", false);
        swSeq = toggleRow(box, "Sequential download", uip().getBoolean("seqDefault", false));
        swPaused.setOnCheckedChangeListener(new android.widget.CompoundButton.OnCheckedChangeListener() { public void onCheckedChanged(android.widget.CompoundButton b, boolean on) { UiHaptic.toggle(b, on); updateStartLabel(); } });
        swSeq.setOnCheckedChangeListener(new android.widget.CompoundButton.OnCheckedChangeListener() { public void onCheckedChanged(android.widget.CompoundButton b, boolean on) { UiHaptic.toggle(b, on); } });

        View f = footer("Cancel", closeClick(), "Start", new View.OnClickListener() { public void onClick(View v) { commit(v); } });
        swapContent(box, f, "Add torrent");
        rebuildVisible(); updateSummary();
    }

    private TextView chip(String label, View.OnClickListener l) {
        TextView t = Ui.line(a, label, 13, MainActivity.TXT, true); t.setGravity(Gravity.CENTER); t.setMinHeight(dp(48));
        t.setBackground(Ui.ripple(Ui.rounded(a, MainActivity.SURF2, 14), Theme.RIPPLE)); t.setClickable(true); t.setFocusable(true);
        t.setContentDescription(label); t.setOnClickListener(l); return t;
    }

    private Switch toggleRow(LinearLayout parent, final String label, boolean on) {
        LinearLayout row = Ui.hbox(a); row.setMinimumHeight(dp(48));
        row.addView(Ui.tv(a, label, 14.5f, MainActivity.TXT, false), new LinearLayout.LayoutParams(0, -2, 1f));
        final Switch sw = new Switch(a); sw.setChecked(on); sw.setContentDescription(label);
        int[][] st = new int[][]{{android.R.attr.state_checked}, {}};
        sw.setThumbTintList(new ColorStateList(st, new int[]{MainActivity.ACC, MainActivity.MUT}));
        sw.setTrackTintList(new ColorStateList(st, new int[]{Ui.alpha(MainActivity.ACC, 0x66), Ui.alpha(MainActivity.MUT, 0x44)}));
        row.addView(sw, new LinearLayout.LayoutParams(-2, -2));
        row.setClickable(true); row.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { sw.toggle(); } });
        parent.addView(row, Ui.lp(a, -1, -2, 0, 2, 4, 0, 0));
        return sw;
    }

    private void updateStartLabel() { if (startBtn != null && stage == ST_REVIEW) { String s = swPaused != null && swPaused.isChecked() ? "Add paused" : "Start"; startBtn.setText(s); startBtn.setContentDescription(s); } }

    // ---- categories
    private void buildCats() {
        catRow.removeAllViews();
        List<String> names = new ArrayList<String>();
        TreeSet<String> set = new TreeSet<String>(String.CASE_INSENSITIVE_ORDER);
        JSONArray ls = BittiService.list;
        if (ls != null) for (int i = 0; i < ls.length(); i++) { JSONObject t = ls.optJSONObject(i); if (t != null && t.optString("category").trim().length() > 0) set.add(t.optString("category").trim()); }
        names.addAll(set);
        catRow.addView(catChip("None", category.length() == 0 && !catNewShown, new View.OnClickListener() { public void onClick(View v) { pickCat(""); } }));
        boolean matched = false;
        for (final String n : names) {
            boolean on = !catNewShown && n.equalsIgnoreCase(category); if (on) matched = true;
            catRow.addView(catChip(n, on, new View.OnClickListener() { public void onClick(View v) { pickCat(n); } }));
        }
        catRow.addView(catChip(catNewShown ? "New" : "New…", catNewShown || (category.length() > 0 && !matched), new View.OnClickListener() { public void onClick(View v) {
            catNewShown = true; catNew.setVisibility(View.VISIBLE); category = catNew.getText().toString().trim(); buildCats();
            if (h != null) h.showKeyboard(catNew);
        } }));
    }

    private void pickCat(String n) {
        catNewShown = false; catNew.setVisibility(View.GONE); category = n; UiHaptic.tick(catRow); buildCats();
        if (h != null) h.hideKeyboard();
    }

    private TextView catChip(String label, boolean on, View.OnClickListener l) {
        TextView t = Ui.line(a, label, 13.5f, on ? Theme.ON_ACC : MainActivity.TXT, true); t.setGravity(Gravity.CENTER); t.setMinHeight(dp(48)); t.setPadding(dp(16), 0, dp(16), 0);
        t.setBackground(Ui.ripple(Ui.rounded(a, on ? MainActivity.ACC : MainActivity.SURF2, 16), Theme.RIPPLE));
        t.setClickable(true); t.setFocusable(true); t.setContentDescription(on ? label + ", selected" : label); t.setOnClickListener(l);
        LinearLayout.LayoutParams lp = Ui.lp(a, -2, -2, 0, 0, 0, 8, 0); t.setLayoutParams(lp);
        return t;
    }

    // ---- tree
    private void rebuildVisible() {
        vis.clear();
        int skipBelow = -1;
        for (DetFilesPage.Row r : model.rows) {
            if (skipBelow >= 0) { if (r.depth > skipBelow) continue; skipBelow = -1; }
            vis.add(r);
            if (r.folder && collapsed.contains(r.key)) skipBelow = r.depth;
        }
        treeAdapter.notifyDataSetChanged();
        int rows = vis.size(), want = rows * dp(48);
        int cap = Math.max(dp(144), Math.min(dp(300), (int) (a.getResources().getDisplayMetrics().heightPixels * 0.30f)));
        ViewGroup.LayoutParams lp = tree.getLayoutParams(); lp.height = Math.max(dp(48), Math.min(want, cap)); tree.setLayoutParams(lp);
    }

    private void recount() {
        model.selected = 0; model.selSize = 0;
        for (DetFilesPage.Row f : folderByKey.values()) { f.files = 0; f.skipped = 0; f.fsize = 0; }
        for (DetFilesPage.Row r : model.fileRows) {
            if (r.priority > 0) { model.selected++; model.selSize += r.size; }
            String[] parts = r.path.split("/"); StringBuilder k = new StringBuilder();
            for (int i = 0; i < parts.length - 1; i++) {
                if (i > 0) k.append('/'); k.append(parts[i]);
                DetFilesPage.Row fr = folderByKey.get(k.toString());
                if (fr != null) { fr.files++; fr.fsize += r.size; if (r.priority == 0) fr.skipped++; }
            }
        }
    }

    private void toggleRow(DetFilesPage.Row r) {
        if (r.folder) {
            boolean all = r.skipped == 0; int np = all ? 0 : 1; String pre = r.key + "/";
            for (DetFilesPage.Row f : model.fileRows) if (f.path.startsWith(pre)) f.priority = np;
        } else r.priority = r.priority > 0 ? 0 : 1;
        recount(); treeAdapter.notifyDataSetChanged(); updateSummary();
    }

    private void bulk(int how) {
        if (how == 0) for (DetFilesPage.Row f : model.fileRows) f.priority = 1;
        else if (how == 1) for (DetFilesPage.Row f : model.fileRows) f.priority = 0;
        else {
            DetFilesPage.Row big = null; for (DetFilesPage.Row f : model.fileRows) if (big == null || f.size > big.size) big = f;
            for (DetFilesPage.Row f : model.fileRows) f.priority = f == big ? 1 : 0;
        }
        UiHaptic.tick(tree); recount(); treeAdapter.notifyDataSetChanged(); updateSummary();
    }

    private void updateSummary() {
        if (sumView == null) return;
        sumView.setText("Selected " + model.selected + " of " + model.total + "  ·  " + Fmt.size(model.selSize));
        long freeMb = BittiService.freeMb(a);
        String dir = Prefs.saveDir(a);
        boolean unknown = freeMb < 0;
        double free = unknown ? 0 : freeMb * 1024.0 * 1024.0;
        boolean noSpace = !unknown && model.selSize > free;
        boolean none = model.selected == 0;
        StringBuilder sb = new StringBuilder("Saves to " + dir + "\n");
        int col = MainActivity.GRN;
        if (noSpace) { sb.append("Not enough space: needs ").append(Fmt.size(model.selSize)).append(", only ").append(Fmt.size(free)).append(" free"); col = MainActivity.RED; }
        else if (none) { sb.append("Select at least one file"); col = MainActivity.AMB; }
        else if (unknown) { sb.append("Free space unknown"); col = MainActivity.MUT; }
        else sb.append(Fmt.size(free)).append(" free");
        android.text.SpannableString ss = new android.text.SpannableString(sb.toString());
        int nl = sb.indexOf("\n");
        ss.setSpan(new android.text.style.ForegroundColorSpan(MainActivity.MUT), 0, nl, 0);
        ss.setSpan(new android.text.style.ForegroundColorSpan(col), nl + 1, sb.length(), 0);
        spaceView.setText(ss);
        startEnabled = !noSpace && !none;
        if (startBtn != null) {
            setEnabledLook(startBtn, startEnabled);
            startBtn.setContentDescription(startEnabled ? (swPaused != null && swPaused.isChecked() ? "Add paused" : "Start") : noSpace ? "Start, disabled, not enough space" : "Start, disabled, no files selected");
        }
    }

    private final class TreeAdapter extends BaseAdapter {
        public int getCount() { return vis.size(); }
        public Object getItem(int i) { return vis.get(i); }
        public long getItemId(int i) { return i; }
        public View getView(int pos, View cv, ViewGroup parent) {
            final DetFilesPage.Row r = vis.get(pos);
            LinearLayout row = (cv instanceof LinearLayout) ? (LinearLayout) cv : null;
            if (row == null) {
                row = Ui.hbox(a); row.setMinimumHeight(dp(48));
                row.setBackground(Ui.ripple(null, Theme.RIPPLE));
                row.setTag(new Object[]{new View(a), new Chev(a), new FrameLayout(a), new Box(a), Ui.line(a, "", 13.5f, MainActivity.TXT, false), Ui.line(a, "", 12, MainActivity.MUT, false)});
                Object[] t = (Object[]) row.getTag();
                row.addView((View) t[0], new LinearLayout.LayoutParams(0, 1));
                row.addView((View) t[1], Ui.lp(a, 20, 20, 0, 0, 0, 0, 0));
                FrameLayout bf = (FrameLayout) t[2]; bf.addView((View) t[3], new FrameLayout.LayoutParams(-1, -1));
                row.addView(bf, Ui.lp(a, 44, 48, 0, 0, 0, 0, 0));
                TextView name = (TextView) t[4]; name.setEllipsize(TextUtils.TruncateAt.MIDDLE);
                row.addView(name, new LinearLayout.LayoutParams(0, -2, 1f));
                TextView sz = (TextView) t[5]; sz.setGravity(Gravity.END);
                row.addView(sz, Ui.lp(a, -2, -2, 0, 8, 0, 12, 0));
            }
            Object[] t = (Object[]) row.getTag();
            ((LinearLayout.LayoutParams) ((View) t[0]).getLayoutParams()).width = dp(10 + 14 * r.depth);
            Chev ch = (Chev) t[1]; ch.setVisibility(r.folder ? View.VISIBLE : View.INVISIBLE); ch.open = !collapsed.contains(r.key); ch.invalidate();
            Box bx = (Box) t[3];
            bx.state = r.folder ? (r.skipped == 0 ? 2 : r.skipped >= r.files ? 0 : 1) : (r.priority > 0 ? 2 : 0);
            bx.invalidate();
            TextView name = (TextView) t[4], sz = (TextView) t[5];
            name.setText(r.name); name.setTypeface(r.folder ? android.graphics.Typeface.DEFAULT_BOLD : android.graphics.Typeface.DEFAULT);
            name.setTextColor(r.folder || r.priority > 0 ? MainActivity.TXT : MainActivity.MUT);
            sz.setText(r.folder ? r.files + (r.files == 1 ? " file" : " files") + "  ·  " + Fmt.size(r.fsize) : Fmt.size(r.size));
            String state = bx.state == 2 ? "selected" : bx.state == 1 ? "partly selected" : "not selected";
            row.setContentDescription(r.name + ", " + sz.getText() + ", " + state);
            if (r.folder) {
                row.setOnClickListener(new View.OnClickListener() { public void onClick(View v) {
                    if (collapsed.contains(r.key)) collapsed.remove(r.key); else collapsed.add(r.key);
                    UiHaptic.tick(v); rebuildVisible();
                } });
                ((View) t[2]).setClickable(true); ((View) t[2]).setContentDescription("Select folder " + r.name);
                ((View) t[2]).setOnClickListener(new View.OnClickListener() { public void onClick(View v) { UiHaptic.tick(v); toggleRow(r); } });
            } else {
                row.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { UiHaptic.tick(v); toggleRow(r); } });
                ((View) t[2]).setOnClickListener(null); ((View) t[2]).setClickable(false); ((View) t[2]).setContentDescription(null);
            }
            return row;
        }
    }

    // ------------------------------------------------------------------ commit (Start)
    private void commit(View src) {
        if (committed || !startEnabled || id < 0) { if (!startEnabled) UiHaptic.reject(src); return; }
        final int nid = id;
        final boolean startNow = !swPaused.isChecked(), seq = swSeq.isChecked();
        String cat = catNewShown ? catNew.getText().toString().trim() : category.trim();
        if (cat.length() > 24) cat = cat.substring(0, 24);
        final String fcat = cat.replace('|', ' ');
        final List<int[]> changes = new ArrayList<int[]>();
        for (DetFilesPage.Row r : model.fileRows) { Integer was = initPrio.get(r.index); if (was == null || was != r.priority) changes.add(new int[]{r.index, r.priority}); }
        committed = true;
        UiHaptic.confirm(src);
        if (h != null) h.dismiss();
        new Thread(new Runnable() { public void run() {
            try {
                for (int[] c : changes) Rpc.call("torrents.setFilePriority", Rpc.id(nid).put("index", c[0]).put("priority", c[1]));
                if (seq) Rpc.call("torrents.setSequential", Rpc.id(nid).put("on", true));
                if (fcat.length() > 0) Rpc.call("torrents.setCategory", Rpc.id(nid).put("category", fcat));
                if (startNow) Rpc.call("torrents.resume", Rpc.id(nid));
                a.snack(startNow ? "Added" : "Added (paused)");
            } catch (Throwable t) {
                a.snackErr("Could not finish adding: " + MainActivity.errText(t));
            }
            orphanDropId(a, nid); LIVE.remove(nid);
            try { a.refreshNow(); } catch (Throwable ignored) { }
        } }, "bitti-add-commit").start();
    }

    // ------------------------------------------------------------------ stage: several torrents at once
    private void showMulti(List<Item> items) {
        stage = ST_MULTI; multi = items;
        LinearLayout box = Ui.vbox(a); box.setPadding(dp(20), dp(4), dp(20), dp(6));
        box.addView(Ui.tv(a, items.size() + " torrents", 15, MainActivity.TXT, true), new LinearLayout.LayoutParams(-1, -2));
        LinearLayout list = Ui.vbox(a); list.setPadding(dp(14), dp(10), dp(14), dp(10)); list.setBackground(Ui.rounded(a, MainActivity.SURF2, 14));
        int n = Math.min(items.size(), 6);
        for (int i = 0; i < n; i++) {
            TextView t = Ui.line(a, items.get(i).name == null || items.get(i).name.length() == 0 ? "Torrent" : items.get(i).name, 13.5f, MainActivity.TXT, false);
            t.setEllipsize(TextUtils.TruncateAt.MIDDLE); t.setMinHeight(dp(26)); t.setGravity(Gravity.CENTER_VERTICAL);
            list.addView(t, new LinearLayout.LayoutParams(-1, -2));
        }
        if (items.size() > n) list.addView(Ui.line(a, "+ " + (items.size() - n) + " more", 12.5f, MainActivity.MUT, false), Ui.lp(a, -1, -2, 0, 0, 4, 0, 0));
        box.addView(list, Ui.lp(a, -1, -2, 0, 0, 8, 0, 4));
        box.addView(Ui.tv(a, "The file list is not shown when adding several at once. Open a torrent later to choose files.", 12.5f, MainActivity.MUT, false), Ui.lp(a, -1, -2, 0, 2, 4, 0, 4));
        swPaused = toggleRow(box, "Start paused", false);
        swPaused.setOnCheckedChangeListener(new android.widget.CompoundButton.OnCheckedChangeListener() { public void onCheckedChanged(android.widget.CompoundButton b, boolean on) { UiHaptic.toggle(b, on); } });
        View f = footer("Cancel", closeClick(), "Add " + items.size(), new View.OnClickListener() { public void onClick(View v) { commitMulti(v); } });
        swapContent(box, f, "Add torrents");
    }

    private void commitMulti(View src) {
        if (committed) return;
        committed = true; UiHaptic.confirm(src);
        final boolean paused = swPaused.isChecked(), seq = uip().getBoolean("seqDefault", false);
        final List<Item> items = multi;
        if (h != null) h.dismiss();
        new Thread(new Runnable() { public void run() {
            int ok = 0, dupes = 0; String err = null;
            if (!a.waitReady()) { a.snackErr("The engine is still starting. Try again in a moment."); return; }
            for (Item it : items) {
                try {
                    if (it.hash != null && inList(it.hash)) { dupes++; continue; }
                    JSONObject p = new JSONObject().put("paused", paused);
                    if (it.uri != null) p.put("uri", it.uri); else p.put("torrentBase64", Base64.encodeToString(it.data, Base64.NO_WRAP));
                    Object r = Rpc.call("torrents.add", p, 60000);
                    if (seq && r instanceof JSONObject) { int nid = ((JSONObject) r).optInt("id", -1); if (nid >= 0) Rpc.call("torrents.setSequential", Rpc.id(nid).put("on", true)); }
                    ok++;
                } catch (Throwable t) { err = MainActivity.errText(t); }
            }
            if (ok > 0) { String m = ok == 1 ? "Added" : ok + " torrents added"; if (paused) m += " (paused)"; if (dupes > 0) m += ", " + dupes + " already in list"; a.snack(m); }
            else if (dupes > 0) a.snackErr(dupes == 1 ? "Already in your list" : "All " + dupes + " are already in your list");
            else if (err != null) a.snackErr("Could not add: " + err);
            if (ok > 0 && err != null) a.snackErr("Some could not be added: " + err);
            try { a.refreshNow(); } catch (Throwable ignored) { }
        } }, "bitti-add-multi").start();
    }
}
