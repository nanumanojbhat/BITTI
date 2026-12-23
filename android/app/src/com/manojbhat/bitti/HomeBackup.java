// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.Uri;
import android.view.View;
import android.widget.CompoundButton;
import android.widget.LinearLayout;
import android.widget.TextView;
import org.json.JSONArray;
import org.json.JSONObject;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.URLEncoder;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Date;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;

/**
 * Backup and restore of settings (R14). One JSON file: {app:"BITTI", format:1, created, version, prefs:{bitti:{key:{t,v}}, bitti_ui:{...}}, torrents:[...]}.
 * Every value carries a type tag (b, i, l, f, s, ss). On import a key is accepted only when its type matches the built-in schema (known keys),
 * or the current value (keys already present), and known numeric keys must be in range. Secrets, transient state and the onboarding flag are never
 * exported and are ignored on import. No engine data and no downloaded files are involved.
 * Hook for MainActivity.onActivityResult: if (HomeBackup.onActivityResult(this, req, res, data)) return;  (request codes 21 and 22).
 */
final class HomeBackup {
    private HomeBackup() {}

    static final int REQ_EXPORT = 21, REQ_IMPORT = 22, FORMAT = 1;
    private static final int MAX_BYTES = 4 << 20;
    private static final String[] FILES = {"bitti", "bitti_ui"};
    private static final String KEY_TORRENTS = "backupTorrents";

    // ------------------------------------------------------------------ schema of known keys: "file|key" -> type
    private static final Map<String, String> SCHEMA = new HashMap<String, String>();
    private static void sc(String file, String type, String... keys) { for (int i = 0; i < keys.length; i++) SCHEMA.put(file + "|" + keys[i], type); }
    static {
        sc("bitti", "b", "metadataCache", "wifiOnly", "dht", "encrypt", "notifyDone", "turtle", "chargingOnly", "pauseLowBattery", "vpnGuard", "vpnBind", "offline", "dnsFallback", "schedOn", "schedTurtle", "lsd", "webrtc", "upnp", "natpmp");
        sc("bitti", "i", "btPort", "dlLimit", "ulLimit", "maxActive", "turtleDl", "turtleUl", "schedStart", "schedEnd", "schedDays", "seedMinutes", "minFreeMb", "maxPeers", "maxPeersGlobal", "proxyType", "proxyPort");
        sc("bitti", "f", "seedRatioLimit");
        sc("bitti", "s", "saveDir", "proxyHost", "proxyUser");
        sc("bitti_ui", "i", "themeMode", "chipMode", "sort");
        sc("bitti_ui", "b", "dynamicAccent", "livePromote", "lockNames", "seqDefault", KEY_TORRENTS);
        sc("bitti_ui", "i", "eng.connRate");
        sc("bitti_ui", "b", "eng.addPublicTrackers");
    }

    /** Keys that are device state, transient or secret: never exported, ignored on import. */
    private static boolean skip(String k) {
        String l = k.toLowerCase(Locale.US);
        if (l.equals("policyset") || l.equals("seeddone") || l.equals("onboarded") || l.equals(HomeAppearance.Store.DIRTY) || l.startsWith("reopensub")) return true;
        if (l.startsWith("tmp") || l.startsWith("pending") || l.startsWith("orphan")) return true;
        return l.contains("password") || l.contains("passwd") || l.contains("secret") || l.contains("token") || l.endsWith("pass") || l.contains("apikey") || l.contains("api_key");
    }
    private static boolean keyOk(String k) { return k != null && k.length() > 0 && k.length() <= 64 && k.matches("[A-Za-z0-9_.\\-]+"); }

    private static boolean inRange(String key, Object v) {
        if (v instanceof Integer) {
            int n = (Integer) v;
            if (key.equals("themeMode") || key.equals("chipMode")) return n >= 0 && n <= 3;
            if (key.equals("sort")) return n >= 0 && n < MainActivity.SORT_NAMES.length;
            if (key.equals("btPort")) return n >= 1024 && n <= 65535;
            if (key.equals("schedStart") || key.equals("schedEnd")) return n >= 0 && n <= 1439;
            if (key.equals("schedDays")) return n >= 0 && n <= 127;
            if (key.equals("maxActive")) return n >= 1 && n <= 100;
            if (key.equals("turtleDl") || key.equals("turtleUl")) return n >= 1;
            if (key.equals("dlLimit") || key.equals("ulLimit") || key.equals("seedMinutes") || key.equals("minFreeMb")) return n >= 0;
            if (key.equals("maxPeers")) return n == 0 || (n >= 5 && n <= 400);
            if (key.equals("maxPeersGlobal")) return n == 0 || (n >= 20 && n <= 900);
            if (key.equals("eng.connRate")) return n >= 5 && n <= 300;
        }
        if (v instanceof Float && key.equals("seedRatioLimit")) { float f = (Float) v; return f >= 0f && f <= 1000f; }
        return true;
    }

    // ------------------------------------------------------------------ Backup page (Settings > Backup)
    static void build(final MainActivity a, LinearLayout subBody) {
        final HomeAppearance.Rows r = new HomeAppearance.Rows(a);
        final Context c = a;
        subBody.addView(r.section("Settings file"));
        subBody.addView(r.group(
            r.row("Export settings", "Save your settings to a .json file you choose", null, new View.OnClickListener() { public void onClick(View v) { export(a); } }),
            r.row("Import settings", "Restore from a file made by BITTI", null, new View.OnClickListener() { public void onClick(View v) { startImport(a); } })));
        subBody.addView(r.section("Options"));
        subBody.addView(r.group(r.switchRow("Include torrent list", "Names, hashes, categories and save folders. Torrents are added paused on import.", includeTorrents(c), new CompoundButton.OnCheckedChangeListener() {
            public void onCheckedChanged(CompoundButton b, boolean on) { HomeAppearance.Store.ui(c).edit().putBoolean(KEY_TORRENTS, on).apply(); } })));
        subBody.addView(r.note("Downloaded files and torrent data are not included. Passwords and keys are never exported. Import shows what it will change before it does anything."));
    }

    private static boolean includeTorrents(Context c) { return HomeAppearance.Store.ui(c).getBoolean(KEY_TORRENTS, false); }

    // ------------------------------------------------------------------ result hook
    /** Returns true when the request code belonged to backup (21 or 22), whatever the outcome. */
    static boolean onActivityResult(MainActivity a, int req, int res, Intent data) {
        if (req == REQ_EXPORT) {
            if (res == MainActivity.RESULT_OK && data != null && data.getData() != null) exportTo(a, data.getData());
            return true;
        }
        if (req == REQ_IMPORT) {
            if (res == MainActivity.RESULT_OK && data != null && data.getData() != null) importFrom(a, data.getData());
            return true;
        }
        return false;
    }

    // ------------------------------------------------------------------ export
    /** Opens the system "save as" screen; the result (request code 21) arrives in onActivityResult. */
    static void export(MainActivity a) {
        Intent i = new Intent(Intent.ACTION_CREATE_DOCUMENT); i.addCategory(Intent.CATEGORY_OPENABLE); i.setType("application/json");
        i.putExtra(Intent.EXTRA_TITLE, "bitti-settings-" + new SimpleDateFormat("yyyyMMdd", Locale.US).format(new Date()) + ".json");
        try { a.startActivityForResult(i, REQ_EXPORT); } catch (Throwable t) { a.toast("No file picker available"); }
    }

    /** Opens the system file picker for a backup file; the result (request code 22) arrives in onActivityResult. */
    static void startImport(MainActivity a) {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT); i.addCategory(Intent.CATEGORY_OPENABLE); i.setType("*/*");
        i.putExtra(Intent.EXTRA_MIME_TYPES, new String[]{"application/json", "text/plain", "application/octet-stream"});
        try { a.startActivityForResult(i, REQ_IMPORT); } catch (Throwable t) { a.toast("No file picker available"); }
    }

    /** Writes the backup to the chosen document. Off the UI thread. */
    static void exportTo(final MainActivity a, final Uri u) {
        a.bg(new Runnable() { public void run() {
            try {
                byte[] out = build(a).toString(2).getBytes("UTF-8");
                OutputStream o = a.getContentResolver().openOutputStream(u, "wt");
                if (o == null) throw new IOException("Could not open the file");
                try { o.write(out); o.flush(); } finally { o.close(); }
                a.post(new Runnable() { public void run() { UiHaptic.confirm(a.view()); } });
                a.snack("Settings saved");
            } catch (Throwable t) {
                a.post(new Runnable() { public void run() { UiHaptic.reject(a.view()); } });
                a.snackErr("Export failed: " + (t.getMessage() == null ? t.getClass().getSimpleName() : t.getMessage()));
            }
        } });
    }

    private static JSONObject build(Context c) throws Exception {
        JSONObject root = new JSONObject();
        root.put("app", "BITTI").put("format", FORMAT).put("created", System.currentTimeMillis()).put("version", HomeSettings.versionName(c));
        JSONObject all = new JSONObject();
        for (int f = 0; f < FILES.length; f++) {
            SharedPreferences sp = c.getApplicationContext().getSharedPreferences(FILES[f], Context.MODE_PRIVATE);
            JSONObject o = new JSONObject();
            for (Map.Entry<String, ?> e : sp.getAll().entrySet()) {
                String k = e.getKey(); Object v = e.getValue();
                if (!keyOk(k) || skip(k) || v == null) continue;
                JSONObject cell = new JSONObject();
                if (v instanceof Boolean) cell.put("t", "b").put("v", ((Boolean) v).booleanValue());
                else if (v instanceof Integer) cell.put("t", "i").put("v", ((Integer) v).intValue());
                else if (v instanceof Long) cell.put("t", "l").put("v", ((Long) v).longValue());
                else if (v instanceof Float) { float fl = (Float) v; if (Float.isNaN(fl) || Float.isInfinite(fl)) continue; cell.put("t", "f").put("v", (double) fl); }
                else if (v instanceof String) cell.put("t", "s").put("v", (String) v);
                else if (v instanceof Set) { JSONArray ar = new JSONArray(); for (Object s : (Set<?>) v) if (s instanceof String) ar.put((String) s); cell.put("t", "ss").put("v", ar); }
                else continue;
                o.put(k, cell);
            }
            all.put(FILES[f], o);
        }
        root.put("prefs", all);
        if (includeTorrents(c)) {
            JSONArray ts = new JSONArray(); JSONArray ls = BittiService.list;
            if (ls != null) for (int i = 0; i < ls.length(); i++) {
                JSONObject t = ls.optJSONObject(i); if (t == null) continue;
                String h = t.optString("hash", "");
                if (!h.matches("[0-9a-fA-F]{40}")) continue;
                ts.put(new JSONObject().put("name", t.optString("name", "")).put("hash", h.toLowerCase(Locale.US)).put("category", t.optString("category", "")).put("savePath", t.optString("savePath", "")));
            }
            root.put("torrents", ts);
        }
        return root;
    }

    // ------------------------------------------------------------------ import
    private static final class Item { String file, key, type; Object value; }
    private static final class Plan { final List<Item> items = new ArrayList<Item>(); final List<JSONObject> torrents = new ArrayList<JSONObject>(); int skipped; }

    /** Reads and validates the file off the UI thread, asks for confirmation with the exact counts, then applies. */
    static void importFrom(final MainActivity a, final Uri u) {
        a.bg(new Runnable() { public void run() {
            final Plan plan; final String err;
            Plan p = null; String e = null;
            try { p = parse(readAll(a, u), a); } catch (Throwable t) { e = t.getMessage() == null ? "Could not read the file" : t.getMessage(); }
            plan = p; err = e;
            a.post(new Runnable() { public void run() {
                if (plan == null) { UiHaptic.reject(a.view()); a.snackErr(err); return; }
                confirm(a, plan);
            } });
        } });
    }

    private static byte[] readAll(Context c, Uri u) throws IOException {
        InputStream in = c.getContentResolver().openInputStream(u);
        if (in == null) throw new IOException("Could not open the file");
        try {
            ByteArrayOutputStream bo = new ByteArrayOutputStream(); byte[] buf = new byte[8192]; int n;
            while ((n = in.read(buf)) > 0) { bo.write(buf, 0, n); if (bo.size() > MAX_BYTES) throw new IOException("File is too large to be a BITTI backup"); }
            return bo.toByteArray();
        } finally { try { in.close(); } catch (IOException ignored) { } }
    }

    private static Plan parse(byte[] raw, Context c) throws Exception {
        JSONObject root;
        try { root = new JSONObject(new String(raw, "UTF-8")); } catch (Exception e) { throw new IOException("This is not a BITTI settings file"); }
        if (!"BITTI".equals(root.optString("app"))) throw new IOException("This is not a BITTI settings file");
        int fmt = root.optInt("format", 0);
        if (fmt < 1) throw new IOException("This is not a BITTI settings file");
        if (fmt > FORMAT) throw new IOException("This file was made by a newer BITTI. Update the app first.");
        Plan plan = new Plan();
        JSONObject prefs = root.optJSONObject("prefs");
        if (prefs == null) throw new IOException("The file has no settings");
        for (int f = 0; f < FILES.length; f++) {
            JSONObject o = prefs.optJSONObject(FILES[f]); if (o == null) continue;
            SharedPreferences sp = c.getApplicationContext().getSharedPreferences(FILES[f], Context.MODE_PRIVATE);
            Map<String, ?> cur = sp.getAll();
            java.util.Iterator<String> it = o.keys();
            while (it.hasNext()) {
                String k = it.next();
                if (skip(k)) continue;
                JSONObject cell = o.optJSONObject(k);
                if (!keyOk(k) || cell == null) { plan.skipped++; continue; }
                String t = cell.optString("t", ""), expect = SCHEMA.get(FILES[f] + "|" + k);
                if (expect == null) { Object now = cur.get(k); if (now != null) expect = typeOf(now); }
                if (expect != null && !expect.equals(t)) { plan.skipped++; continue; }
                Object v = coerce(t, cell.opt("v"));
                if (v == null || !inRange(k, v)) { plan.skipped++; continue; }
                Item it2 = new Item(); it2.file = FILES[f]; it2.key = k; it2.type = t; it2.value = v; plan.items.add(it2);
            }
        }
        JSONArray ts = root.optJSONArray("torrents");
        if (ts != null) for (int i = 0; i < ts.length() && plan.torrents.size() < 2000; i++) {
            JSONObject t = ts.optJSONObject(i);
            if (t != null && t.optString("hash", "").matches("[0-9a-fA-F]{40}")) plan.torrents.add(t); else if (t != null) plan.skipped++;
        }
        if (plan.items.isEmpty() && plan.torrents.isEmpty()) throw new IOException("The file has nothing that can be restored");
        return plan;
    }

    private static String typeOf(Object v) {
        if (v instanceof Boolean) return "b"; if (v instanceof Integer) return "i"; if (v instanceof Long) return "l"; if (v instanceof Float) return "f";
        if (v instanceof String) return "s"; if (v instanceof Set) return "ss"; return null;
    }
    /** The typed value, or null when the JSON value does not fit the declared type. */
    private static Object coerce(String t, Object v) {
        if (v == null) return null;
        if (t.equals("b")) return v instanceof Boolean ? v : null;
        if (t.equals("i")) { if (!(v instanceof Number) || v instanceof Double) return null; long n = ((Number) v).longValue(); return n >= Integer.MIN_VALUE && n <= Integer.MAX_VALUE ? (Object) Integer.valueOf((int) n) : null; }
        if (t.equals("l")) return v instanceof Number && !(v instanceof Double) ? (Object) Long.valueOf(((Number) v).longValue()) : null;
        if (t.equals("f")) { if (!(v instanceof Number)) return null; double d = ((Number) v).doubleValue(); return Double.isNaN(d) || Double.isInfinite(d) ? null : (Object) Float.valueOf((float) d); }
        if (t.equals("s")) return v instanceof String && ((String) v).length() <= 65536 ? v : null;
        if (t.equals("ss")) {
            if (!(v instanceof JSONArray)) return null; JSONArray ar = (JSONArray) v; if (ar.length() > 5000) return null;
            Set<String> s = new HashSet<String>(); for (int i = 0; i < ar.length(); i++) { Object e = ar.opt(i); if (!(e instanceof String)) return null; s.add((String) e); }
            return s;
        }
        return null;
    }

    private static void confirm(final MainActivity a, final Plan plan) {
        StringBuilder sb = new StringBuilder();
        sb.append(plan.items.size()).append(plan.items.size() == 1 ? " setting will be replaced." : " settings will be replaced.");
        if (!plan.torrents.isEmpty()) sb.append("\n").append(plan.torrents.size()).append(plan.torrents.size() == 1 ? " torrent" : " torrents").append(" will be added paused when the engine is running (ones you already have are skipped).");
        if (plan.skipped > 0) sb.append("\n").append(plan.skipped).append(plan.skipped == 1 ? " entry is unknown or invalid and is ignored." : " entries are unknown or invalid and are ignored.");
        sb.append("\nThe screen restarts if the theme changes.");
        TextView body = Ui.tv(a, sb.toString(), 14, MainActivity.TXT, false); body.setLineSpacing(0, 1.15f);
        HomeAppearance.Dlg.show(a, "Restore settings", body, null, null, "Restore", new Runnable() { public void run() { apply(a, plan); } });
    }

    private static void apply(final MainActivity a, final Plan plan) {
        a.bg(new Runnable() { public void run() {
            try {
                final int modeBefore = Theme.mode(); final boolean dynBefore = Theme.dynamicAccent();
                Context app = a.getApplicationContext();
                boolean engineKeys = false; Integer sortNew = null;
                for (int f = 0; f < FILES.length; f++) {
                    SharedPreferences.Editor ed = app.getSharedPreferences(FILES[f], Context.MODE_PRIVATE).edit(); boolean any = false;
                    for (int i = 0; i < plan.items.size(); i++) {
                        Item it = plan.items.get(i); if (!it.file.equals(FILES[f])) continue;
                        any = true;
                        if (it.type.equals("b")) ed.putBoolean(it.key, (Boolean) it.value);
                        else if (it.type.equals("i")) ed.putInt(it.key, (Integer) it.value);
                        else if (it.type.equals("l")) ed.putLong(it.key, (Long) it.value);
                        else if (it.type.equals("f")) ed.putFloat(it.key, (Float) it.value);
                        else if (it.type.equals("s")) ed.putString(it.key, (String) it.value);
                        else ed.putStringSet(it.key, new HashSet<String>(castSet(it.value)));
                        if (it.key.startsWith(HomeAppearance.Store.ENG)) engineKeys = true;
                        if (FILES[f].equals("bitti_ui") && it.key.equals("sort")) sortNew = (Integer) it.value;
                    }
                    if (any) { if (FILES[f].equals("bitti_ui") && engineKeys) ed.putBoolean(HomeAppearance.Store.DIRTY, true); ed.commit(); }
                }
                if (engineKeys) HomeAppearance.Store.pushEngine(app);
                a.pushPrefs();
                try { BittiService.applyAsync(app); BittiService.kick(); } catch (Throwable ignored) { }
                Theme.init(a);
                final boolean themeChanged = Theme.mode() != modeBefore || Theme.dynamicAccent() != dynBefore;
                final Integer sortFinal = sortNew;
                int added = 0, present = 0; boolean engineDown = false;
                if (!plan.torrents.isEmpty()) {
                    if (!Rpc.ready()) engineDown = true;
                    else {
                        Set<String> have = new HashSet<String>(); JSONArray ls = BittiService.list;
                        if (ls != null) for (int i = 0; i < ls.length(); i++) { JSONObject t = ls.optJSONObject(i); if (t != null) have.add(t.optString("hash", "").toLowerCase(Locale.US)); }
                        for (int i = 0; i < plan.torrents.size(); i++) {
                            JSONObject t = plan.torrents.get(i); String h = t.optString("hash").toLowerCase(Locale.US);
                            if (have.contains(h)) { present++; continue; }
                            String name = t.optString("name", ""); if (name.length() > 200) name = name.substring(0, 200);
                            JSONObject p = new JSONObject();
                            p.put("uri", "magnet:?xt=urn:btih:" + h + (name.length() > 0 ? "&dn=" + URLEncoder.encode(name, "UTF-8") : ""));
                            p.put("paused", true);
                            String sp = t.optString("savePath", ""); if (sp.length() > 0 && sp.length() < 1024) p.put("savePath", sp);
                            String cat = t.optString("category", ""); if (cat.length() > 0 && cat.length() < 100) p.put("category", cat);
                            if (Rpc.tryCall("torrents.add", p)) { added++; have.add(h); }
                        }
                    }
                }
                final String msg = "Restored " + plan.items.size() + (plan.items.size() == 1 ? " setting" : " settings")
                    + (plan.torrents.isEmpty() ? "" : engineDown ? ". Engine is not running, torrents were not added" : ", " + added + (added == 1 ? " torrent" : " torrents") + " added" + (present > 0 ? ", " + present + " already there" : ""));
                a.post(new Runnable() { public void run() {
                    UiHaptic.confirm(a.view());
                    if (sortFinal != null) a.setSortMode(sortFinal);
                    a.snack(msg);
                    if (themeChanged) { HomeAppearance.rememberPage(a, HomeSettings.ST_BACKUP); a.recreate(); }
                } });
            } catch (Throwable t) {
                a.post(new Runnable() { public void run() { UiHaptic.reject(a.view()); } });
                a.snackErr("Restore failed: " + (t.getMessage() == null ? t.getClass().getSimpleName() : t.getMessage()));
            }
        } });
    }

    @SuppressWarnings("unchecked")
    private static Set<String> castSet(Object o) { return (Set<String>) o; }
}
