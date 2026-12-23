// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.app.AlertDialog;
import android.content.Context;
import android.content.DialogInterface;
import android.os.Bundle;
import android.os.SystemClock;
import android.text.Editable;
import android.text.InputType;
import android.text.TextUtils;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.inputmethod.EditorInfo;
import android.widget.AdapterView;
import android.widget.BaseAdapter;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.TextView;
import org.json.JSONArray;
import org.json.JSONObject;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/**
 * Files tab: folder-grouped list with per-file progress, include/skip checkboxes, a three-level priority chip
 * (Skip, Normal, High), name search, sort (name, size, progress), file-type glyphs, and play/open for finished files.
 * build(JSONArray) and the Row/Model fields are also read by the add sheet; only fields were added, none removed.
 */
final class DetFilesPage extends LinearLayout {
    /** One row of the flattened list: a folder header or a file. */
    static final class Row {
        boolean folder; int depth; String name; String key;
        int index; String path; double size, done; int priority; // files (priority is the engine value: 0 skip, 1 normal, 2+ high)
        int files, skipped; double fsize, fdone;                  // folders
        int high;                                                 // folders: files at high priority
        String parent = "";                                       // containing folder path (files and folders), "" at the top
    }
    /** Result of flattening on a worker thread. */
    static final class Model {
        final List<Row> rows = new ArrayList<Row>();
        final List<Row> fileRows = new ArrayList<Row>();
        final Map<String, Row> folders = new HashMap<String, Row>();
        int total, selected, high; double totalSize, selSize;
    }

    private static final int SORT_NAME = 0, SORT_SIZE = 1, SORT_DONE = 2;
    private static final int A_SKIP = 1, A_NORMAL = 2, A_HIGH = 3;

    private final DetHost host;
    private final ListView list;
    private final TextView summary, empty, sortChip;
    private final EditText search;
    private final View clear;
    private Model model = new Model();
    private final List<Row> shown = new ArrayList<Row>();
    private final Map<Integer, Long> pendingUntil = new HashMap<Integer, Long>();
    private final Map<Integer, Integer> pendingPrio = new HashMap<Integer, Integer>();
    private final Adapter adapter = new Adapter();
    private String savePath = "";
    private String query = "";
    private int sort = SORT_NAME;
    private String errorMsg;

    DetFilesPage(Context c, DetHost h) {
        super(c);
        host = h; setOrientation(VERTICAL);
        LinearLayout top = DetUi.vbox(c); top.setPadding(DetUi.dp(c, 14), DetUi.dp(c, 10), DetUi.dp(c, 10), DetUi.dp(c, 2));
        summary = DetUi.line(c, "Files", 13, MainActivity.MUT, false);
        top.addView(summary, DetUi.lp(c, -1, -2, 0, 0, 0, 4, 2));

        LinearLayout row = DetUi.hbox(c);
        FrameLayout sbox = new FrameLayout(c);
        search = new EditText(c);
        search.setHint("Search files"); search.setHintTextColor(MainActivity.MUT); search.setTextColor(MainActivity.TXT);
        search.setTextSize(android.util.TypedValue.COMPLEX_UNIT_SP, 14); search.setSingleLine(true);
        search.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        search.setImeOptions(EditorInfo.IME_ACTION_SEARCH | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        search.setBackground(DetUi.rounded(c, MainActivity.SURF2, 14));
        search.setPadding(DetUi.dp(c, 38), 0, DetUi.dp(c, 40), 0); search.setMinHeight(DetUi.dp(c, 48));
        search.setContentDescription("Search files by name");
        sbox.addView(search, new FrameLayout.LayoutParams(-1, DetUi.dp(c, 48)));
        DetGlyph sg = new DetGlyph(c, DetGlyph.SEARCH, MainActivity.MUT);
        sbox.addView(sg, new FrameLayout.LayoutParams(DetUi.dp(c, 18), DetUi.dp(c, 18), Gravity.CENTER_VERTICAL | Gravity.START));
        ((FrameLayout.LayoutParams) sg.getLayoutParams()).leftMargin = DetUi.dp(c, 12);
        DetUi.quiet(sg);
        FrameLayout cl = new FrameLayout(c);
        cl.addView(new DetGlyph(c, DetGlyph.CLOSE, MainActivity.MUT), new FrameLayout.LayoutParams(DetUi.dp(c, 16), DetUi.dp(c, 16), Gravity.CENTER));
        cl.setBackground(DetUi.ripple(c, DetUi.rounded(c, 0x00000000, 24), 24)); cl.setClickable(true); cl.setFocusable(true);
        cl.setContentDescription("Clear search"); cl.setVisibility(GONE); DetUi.asButton(cl);
        cl.setOnClickListener(new OnClickListener() { public void onClick(View v) { search.setText(""); } });
        sbox.addView(cl, new FrameLayout.LayoutParams(DetUi.dp(c, 44), DetUi.dp(c, 48), Gravity.END | Gravity.CENTER_VERTICAL));
        clear = cl;
        row.addView(sbox, DetUi.lp(c, 0, DetUi.dp(c, 48), 1, 0, 0, 6, 0));
        sortChip = chip(c, "By name", new OnClickListener() { public void onClick(View v) { cycleSort(); } });
        row.addView(sortChip, DetUi.lp(c, -2, -2, 0, 0, 0, 6, 0));
        row.addView(chip(c, "Select", new OnClickListener() { public void onClick(View v) { selectMenu(); } }), new LayoutParams(-2, -2));
        top.addView(row);
        addView(top, new LayoutParams(-1, -2));

        search.addTextChangedListener(new TextWatcher() {
            public void beforeTextChanged(CharSequence s, int a, int b, int c2) { }
            public void onTextChanged(CharSequence s, int a, int b, int c2) { }
            public void afterTextChanged(Editable s) {
                query = s.toString().trim().toLowerCase(Locale.US);
                clear.setVisibility(s.length() > 0 ? VISIBLE : GONE);
                applyView(true);
            }
        });
        search.setOnEditorActionListener(new TextView.OnEditorActionListener() {
            public boolean onEditorAction(TextView v, int actionId, android.view.KeyEvent e) { DetUi.hideKeyboard(v); return true; }
        });

        list = new ListView(c); list.setDivider(null); list.setDividerHeight(DetUi.dp(c, 3)); list.setSelector(android.R.color.transparent);
        list.setClipToPadding(false); list.setPadding(DetUi.dp(c, 8), DetUi.dp(c, 4), DetUi.dp(c, 8), DetUi.dp(c, 110));
        list.setOverScrollMode(OVER_SCROLL_NEVER); list.setAdapter(adapter);
        list.setOnItemClickListener(new AdapterView.OnItemClickListener() { public void onItemClick(AdapterView<?> a, View v, int pos, long id) { tapRow(pos); } });
        list.setOnItemLongClickListener(new AdapterView.OnItemLongClickListener() { public boolean onItemLongClick(AdapterView<?> a, View v, int pos, long id) { longRow(pos); return true; } });
        list.setOnScrollListener(new android.widget.AbsListView.OnScrollListener() {
            public void onScrollStateChanged(android.widget.AbsListView v, int st) { if (st != SCROLL_STATE_IDLE) DetUi.hideKeyboard(search); }
            public void onScroll(android.widget.AbsListView v, int a, int b, int c2) { }
        });
        empty = DetUi.tv(c, "", 14, MainActivity.MUT, false); empty.setGravity(Gravity.CENTER); empty.setPadding(DetUi.dp(c, 32), DetUi.dp(c, 40), DetUi.dp(c, 32), DetUi.dp(c, 40));
        FrameLayout fl = new FrameLayout(c);
        fl.addView(list, new FrameLayout.LayoutParams(-1, -1)); fl.addView(empty, new FrameLayout.LayoutParams(-1, -2, Gravity.CENTER));
        addView(fl, new LayoutParams(-1, 0, 1f));
        empty.setText("Loading files…");
    }

    private TextView chip(Context c, String s, OnClickListener l) {
        TextView t = DetUi.line(c, s, 13, MainActivity.TXT, true); t.setGravity(Gravity.CENTER); t.setMinHeight(DetUi.dp(c, 48)); t.setMinWidth(DetUi.dp(c, 56));
        t.setPadding(DetUi.dp(c, 12), 0, DetUi.dp(c, 12), 0);
        t.setBackground(DetUi.ripple(c, DetUi.rounded(c, MainActivity.SURF2, 14), 14)); t.setClickable(true); t.setFocusable(true);
        t.setContentDescription(s); t.setOnClickListener(l); DetUi.asButton(t); return t;
    }

    void setSavePath(String p) { savePath = p == null ? "" : p; }
    void hideKeyboard() { DetUi.hideKeyboard(search); }
    void setMessage(String m) { errorMsg = m; refreshEmpty(); }

    private void refreshEmpty() {
        String m = errorMsg;
        if (m == null || m.length() == 0) {
            if (model.rows.isEmpty()) m = loadedOnce ? "No files yet.\nA magnet link has to fetch its metadata first." : null;
            else if (shown.isEmpty()) m = query.length() > 0 ? "No file matches “" + search.getText().toString().trim() + "”." : null;
        }
        empty.setText(m == null ? "" : m); empty.setVisibility(m == null || m.length() == 0 ? GONE : VISIBLE);
    }
    private boolean loadedOnce;

    // ---------------------------------------------------------------- flattening (worker thread safe)
    static Model build(JSONArray fs) {
        Model m = new Model();
        final List<JSONObject> files = new ArrayList<JSONObject>();
        for (int i = 0; i < fs.length(); i++) { JSONObject f = fs.optJSONObject(i); if (f != null) files.add(f); }
        Collections.sort(files, new Comparator<JSONObject>() {
            public int compare(JSONObject a, JSONObject b) { return a.optString("path").compareToIgnoreCase(b.optString("path")); }
        });
        String[] prev = new String[0];
        for (JSONObject f : files) {
            String path = f.optString("path"); String[] parts = path.split("/");
            int nd = Math.max(0, parts.length - 1);
            int common = 0; while (common < nd && common < prev.length && prev[common].equals(parts[common])) common++;
            StringBuilder key = new StringBuilder();
            for (int k = 0; k < nd; k++) {
                if (k > 0) key.append('/'); key.append(parts[k]);
                if (k >= common) {
                    Row fr = new Row(); fr.folder = true; fr.depth = k; fr.name = parts[k]; fr.key = key.toString();
                    int sl = fr.key.lastIndexOf('/'); fr.parent = sl > 0 ? fr.key.substring(0, sl) : "";
                    m.folders.put(fr.key, fr); m.rows.add(fr);
                }
            }
            String dir = key.toString();
            String[] dirs = new String[nd]; System.arraycopy(parts, 0, dirs, 0, nd); prev = dirs;
            Row r = new Row(); r.depth = nd; r.name = parts.length > 0 ? parts[parts.length - 1] : path; r.path = path; r.parent = dir; r.index = f.optInt("index", m.fileRows.size());
            r.size = f.optDouble("size", 0); r.done = Math.min(r.size, f.optDouble("done", 0)); r.priority = f.optInt("priority", 1);
            m.rows.add(r); m.fileRows.add(r);
            m.total++; m.totalSize += r.size; if (r.priority > 0) { m.selected++; m.selSize += r.size; } if (r.priority >= 2) m.high++;
            String a = dir;
            while (a.length() > 0) {
                Row fr = m.folders.get(a);
                if (fr != null) { fr.files++; fr.fsize += r.size; fr.fdone += r.done; if (r.priority == 0) fr.skipped++; else if (r.priority >= 2) fr.high++; }
                int sl = a.lastIndexOf('/'); a = sl > 0 ? a.substring(0, sl) : "";
            }
        }
        return m;
    }

    /** Applies a model built off the UI thread; pending optimistic choices keep winning for a few seconds. */
    void setModel(Model m) {
        long now = SystemClock.uptimeMillis();
        boolean changed = false, highRejected = false;
        for (Row r : m.fileRows) {
            Long until = pendingUntil.get(r.index);
            if (until != null) {
                Integer pp = pendingPrio.get(r.index);
                if (now < until) { if (pp != null && pp != r.priority) { r.priority = pp; changed = true; } }
                else {
                    if (pp != null && pp >= 2 && r.priority < 2) highRejected = true;
                    pendingUntil.remove(r.index); pendingPrio.remove(r.index);
                }
            }
        }
        if (changed) { rebuildTotals(m); }
        if (highRejected && DetFilePrio.highSupported()) {
            DetFilePrio.markNoHigh();
            host.snack("This engine ignores High priority, so files stay Normal.", true);
        }
        model = m; loadedOnce = true; errorMsg = null;
        applyView(false);
    }

    private static void rebuildTotals(Model m) {
        m.total = 0; m.selected = 0; m.high = 0; m.totalSize = 0; m.selSize = 0;
        for (Row fr : m.rows) if (fr.folder) { fr.skipped = 0; fr.high = 0; }
        for (Row r : m.fileRows) {
            m.total++; m.totalSize += r.size; if (r.priority > 0) { m.selected++; m.selSize += r.size; } if (r.priority >= 2) m.high++;
            String a = r.parent;
            while (a.length() > 0) {
                Row fr = m.folders.get(a);
                if (fr != null) { if (r.priority == 0) fr.skipped++; else if (r.priority >= 2) fr.high++; }
                int sl = a.lastIndexOf('/'); a = sl > 0 ? a.substring(0, sl) : "";
            }
        }
    }

    /** Recomputes the visible rows from the model, the search text and the sort order. */
    private void applyView(boolean toTop) {
        shown.clear();
        boolean grouped = query.length() == 0 && sort == SORT_NAME;
        if (grouped) shown.addAll(model.rows);
        else {
            for (Row r : model.fileRows) if (query.length() == 0 || r.path.toLowerCase(Locale.US).contains(query)) shown.add(r);
            final int s = sort;
            Collections.sort(shown, new Comparator<Row>() {
                public int compare(Row a, Row b) {
                    if (s == SORT_SIZE) { if (a.size != b.size) return a.size > b.size ? -1 : 1; }
                    else if (s == SORT_DONE) {
                        double pa = a.size > 0 ? a.done / a.size : 1, pb = b.size > 0 ? b.done / b.size : 1;
                        if (pa != pb) return pa > pb ? -1 : 1;
                        if (a.size != b.size) return a.size > b.size ? -1 : 1;
                    }
                    return a.path.compareToIgnoreCase(b.path);
                }
            });
        }
        paintSummary();
        adapter.notifyDataSetChanged();
        if (toTop) list.setSelection(0);
        refreshEmpty();
    }

    private void paintSummary() {
        String s = model.total + " files · " + model.selected + " selected (" + Fmt.size(model.selSize) + " of " + Fmt.size(model.totalSize) + ")";
        if (model.high > 0) s += " · " + model.high + " high";
        if (query.length() > 0) s += " · " + shownFiles().size() + " shown";
        summary.setText(s);
    }

    private void cycleSort() {
        sort = (sort + 1) % 3;
        String t = sort == SORT_NAME ? "By name" : sort == SORT_SIZE ? "By size" : "By done";
        sortChip.setText(t); sortChip.setContentDescription("Sort " + t.toLowerCase(Locale.US) + ". Tap to change.");
        host.haptic(sortChip, true);
        applyView(true);
    }

    private List<Row> shownFiles() {
        List<Row> out = new ArrayList<Row>();
        for (Row r : shown) if (!r.folder) out.add(r);
        return out;
    }

    // ---------------------------------------------------------------- actions
    /** prio is the engine value (0 skip, 1 normal, 2 high). */
    private void setPrio(List<Row> targets, int prio) {
        if (prio >= 2 && !DetFilePrio.highSupported()) prio = 1;
        final List<int[]> calls = new ArrayList<int[]>();
        long until = SystemClock.uptimeMillis() + 5000;
        for (Row r : targets) {
            if (r.folder || r.priority == prio) continue;
            r.priority = prio; pendingUntil.put(r.index, until); pendingPrio.put(r.index, prio); calls.add(new int[]{r.index, prio});
        }
        if (calls.isEmpty()) return;
        rebuildTotals(model); paintSummary(); adapter.notifyDataSetChanged();
        final int id = host.torrentId();
        host.bg(new Runnable() { public void run() {
            String err = null;
            for (int[] c : calls) {
                try { Rpc.call("torrents.setFilePriority", DetUi.json("id", id, "index", c[0], "priority", c[1])); }
                catch (Throwable t) { err = DetUi.errMsg(t); break; }
            }
            final String e = err; final int n = calls.size();
            host.ui(new Runnable() { public void run() { host.snack(e != null ? e : (n == 1 ? "File updated" : n + " files updated"), e != null); } });
        } });
    }

    private List<Row> filesIn(Row folder) {
        List<Row> in = new ArrayList<Row>();
        String pre = folder.key + "/";
        for (Row f : model.fileRows) if (f.path.startsWith(pre)) in.add(f);
        return in;
    }

    private void selectMenu() {
        final boolean high = DetFilePrio.highSupported();
        final List<String> items = new ArrayList<String>();
        final List<Integer> ids = new ArrayList<Integer>();
        String scope = query.length() > 0 ? " shown" : "";
        items.add("Select all" + scope); ids.add(0);
        items.add("Select none" + scope); ids.add(1);
        items.add("Only the largest file"); ids.add(2);
        if (high) { items.add("Set" + (scope.length() > 0 ? scope : " all") + " files to High"); ids.add(3); }
        items.add("Set" + (scope.length() > 0 ? scope : " all") + " files to Normal"); ids.add(4);
        new AlertDialog.Builder(getContext(), Theme.dialogTheme()).setTitle("Files")
            .setItems(items.toArray(new String[0]), new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) { bulk(ids.get(w)); } })
            .setNegativeButton("Cancel", null).show();
    }

    private void bulk(int what) {
        host.haptic(this, true);
        List<Row> sf = shownFiles();
        if (what == 0) { List<Row> t = new ArrayList<Row>(); for (Row r : sf) if (r.priority == 0) t.add(r); setPrio(t, 1); }
        else if (what == 1) setPrio(sf, 0);
        else if (what == 3) setPrio(sf, 2);
        else if (what == 4) setPrio(sf, 1);
        else {
            Row big = null; for (Row r : model.fileRows) if (big == null || r.size > big.size) big = r;
            if (big == null) return;
            List<Row> keep = new ArrayList<Row>(), skip = new ArrayList<Row>();
            for (Row r : model.fileRows) { if (r == big) { if (r.priority == 0) keep.add(r); } else skip.add(r); }
            setPrio(keep, 1); setPrio(skip, 0);
        }
    }

    private void tapRow(int pos) {
        if (pos < 0 || pos >= shown.size()) return;
        Row r = shown.get(pos);
        host.haptic(list, true);
        if (r.folder) setPrio(filesIn(r), r.skipped > 0 ? 1 : 0);
        else { List<Row> one = new ArrayList<Row>(); one.add(r); setPrio(one, r.priority > 0 ? 0 : 1); }
    }

    private void chooseFor(final Row r) {
        int cur;
        if (r.folder) cur = folderLevel(r); else cur = DetFilePrio.level(r.priority);
        DetFilePrio.choose(getContext(), r.folder ? r.name + "/" : r.name, cur, new DetFilePrio.Pick() {
            public void onPick(int level) {
                if (r.folder) setPrio(filesIn(r), DetFilePrio.engine(level));
                else { List<Row> one = new ArrayList<Row>(); one.add(r); setPrio(one, DetFilePrio.engine(level)); }
            }
        });
    }

    /** SKIP, NORMAL or HIGH when every file of the folder agrees, else MIXED. */
    private static int folderLevel(Row r) {
        if (r.files == 0) return DetFilePrio.NORMAL;
        if (r.skipped >= r.files) return DetFilePrio.SKIP;
        if (r.high >= r.files) return DetFilePrio.HIGH;
        if (r.skipped == 0 && r.high == 0) return DetFilePrio.NORMAL;
        return DetFilePrio.MIXED;
    }

    private static boolean isComplete(Row r) { return r.size == 0 || r.done >= r.size - 0.5; }

    private void longRow(int pos) {
        if (pos < 0 || pos >= shown.size()) return;
        final Row r = shown.get(pos);
        final List<String> items = new ArrayList<String>();
        if (r.folder) { items.add("Set priority for the folder"); }
        else {
            final boolean media = DetUi.isMedia(r.path), complete = isComplete(r);
            if (media) items.add("Play / stream");
            if (complete && r.priority > 0) items.add("Open");
            items.add("Set priority"); items.add("Copy path"); items.add(r.priority > 0 ? "Skip this file" : "Include this file");
        }
        new AlertDialog.Builder(getContext(), Theme.dialogTheme()).setTitle(r.name)
            .setItems(items.toArray(new String[0]), new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) {
                String s = items.get(w);
                if (s.startsWith("Play")) host.stream(r.index, r.path);
                else if (s.equals("Open")) host.openFile(r.path);
                else if (s.startsWith("Set priority")) chooseFor(r);
                else if (s.startsWith("Copy")) host.copy("Path", fullPath(r), "Path copied");
                else { List<Row> one = new ArrayList<Row>(); one.add(r); setPrio(one, r.priority > 0 ? 0 : 1); }
            } }).show();
    }

    private String fullPath(Row r) { return (savePath.length() > 0 ? savePath + (savePath.endsWith("/") ? "" : "/") : "") + r.path; }

    private void playOrOpen(Row r) {
        if (DetUi.isMedia(r.path)) host.stream(r.index, r.path);
        else host.openFile(r.path);
    }

    // ---------------------------------------------------------------- adapter + rows
    private final class Adapter extends BaseAdapter {
        public int getCount() { return shown.size(); }
        public Object getItem(int i) { return shown.get(i); }
        public long getItemId(int i) { return i; }
        public View getView(int i, View v, ViewGroup p) {
            RowView rv = v instanceof RowView ? (RowView) v : new RowView(getContext());
            rv.bind(shown.get(i), query.length() > 0 || sort != SORT_NAME); return rv;
        }
    }

    private final class RowView extends LinearLayout {
        private final DetGlyph box, type, play; private final TextView name, sub, open, prio; private final DetBar bar; private final LinearLayout main;
        private Row row;
        RowView(Context c) {
            super(c);
            setOrientation(HORIZONTAL); setGravity(Gravity.CENTER_VERTICAL);
            setMinimumHeight(DetUi.dp(c, 56));
            setPadding(DetUi.dp(c, 6), DetUi.dp(c, 4), DetUi.dp(c, 4), DetUi.dp(c, 4));
            box = new DetGlyph(c, DetGlyph.BOX, MainActivity.ACC);
            addView(box, new LayoutParams(DetUi.dp(c, 26), DetUi.dp(c, 26)));
            type = new DetGlyph(c, DetGlyph.FILE, MainActivity.MUT);
            addView(type, DetUi.lp(c, 20, 20, 0, 8, 0, 0, 0));
            main = DetUi.vbox(c);
            name = DetUi.tv(c, "", 14, MainActivity.TXT, false); name.setMaxLines(2); name.setEllipsize(TextUtils.TruncateAt.MIDDLE);
            sub = DetUi.line(c, "", 11, MainActivity.MUT, false);
            bar = new DetBar(c);
            main.addView(name); main.addView(sub, DetUi.lp(c, -1, -2, 0, 0, 2, 0, 4));
            main.addView(bar, new LayoutParams(-1, DetUi.dp(c, 4)));
            addView(main, DetUi.lp(c, 0, -2, 1, 8, 0, 2, 0));
            prio = DetFilePrio.chip(c);
            prio.setOnClickListener(new OnClickListener() { public void onClick(View v) { if (row != null) chooseFor(row); } });
            addView(prio, new LayoutParams(-2, -2));
            play = new DetGlyph(c, DetGlyph.PLAY_CIRCLE, MainActivity.ACC);
            play.setPadding(DetUi.dp(c, 10), DetUi.dp(c, 10), DetUi.dp(c, 10), DetUi.dp(c, 10));
            play.setBackground(DetUi.ripple(c, DetUi.rounded(c, 0x00000000, 24), 24));
            play.setClickable(true); play.setFocusable(true); play.setContentDescription("Play or stream this file"); DetUi.asButton(play);
            play.setOnClickListener(new OnClickListener() { public void onClick(View v) { if (row != null && !row.folder) playOrOpen(row); } });
            addView(play, new LayoutParams(DetUi.dp(c, 48), DetUi.dp(c, 48)));
            open = DetUi.line(c, "Open", 12, MainActivity.ACC, true); open.setGravity(Gravity.CENTER); open.setMinHeight(DetUi.dp(c, 48)); open.setMinWidth(DetUi.dp(c, 48));
            open.setClickable(true); open.setFocusable(true); open.setContentDescription("Open this file"); DetUi.asButton(open);
            open.setOnClickListener(new OnClickListener() { public void onClick(View v) { if (row != null && !row.folder) host.openFile(row.path); } });
            addView(open, new LayoutParams(-2, -2));
            DetUi.quiet(box, type, name, sub, bar, main);
        }

        void bind(Row r, boolean flat) {
            row = r; Context c = getContext();
            int indent = flat ? 0 : DetUi.dp(c, Math.min(r.depth, 8) * 14);
            setPadding(DetUi.dp(c, 6) + indent, DetUi.dp(c, 4), DetUi.dp(c, 4), DetUi.dp(c, 4));
            if (r.folder) {
                int st = r.skipped == 0 ? 1 : (r.skipped >= r.files ? 0 : 2);
                box.set(DetGlyph.BOX, MainActivity.ACC, st);
                type.set(DetGlyph.FOLDER, MainActivity.MUT, 0);
                name.setText(r.name + "/"); name.setTextColor(MainActivity.TXT); name.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
                sub.setText(r.files + " files · " + Fmt.size(r.fsize) + " · " + (r.fsize > 0 ? DetUi.pct(r.fdone / r.fsize) : "0%"));
                bar.set(r.fsize > 0 ? (float) (r.fdone / r.fsize) : 0, MainActivity.ACC, true); bar.setVisibility(VISIBLE);
                int fl = folderLevel(r);
                DetFilePrio.style(prio, fl); prio.setVisibility(VISIBLE);
                play.setVisibility(GONE); open.setVisibility(GONE);
                setBackground(DetUi.rounded(c, MainActivity.SURF, 10));
                setContentDescription("Folder " + r.name + ", " + r.files + " files, " + (r.skipped >= r.files ? "all skipped" : r.skipped == 0 ? "all included" : (r.files - r.skipped) + " of " + r.files + " included") + ", " + DetFilePrio.say(fl) + ". Tap to include or skip all.");
            } else {
                int lv = DetFilePrio.level(r.priority);
                boolean skip = lv == DetFilePrio.SKIP; double p = r.size > 0 ? r.done / r.size : 0; boolean complete = isComplete(r);
                box.set(DetGlyph.BOX, MainActivity.ACC, skip ? 0 : 1);
                type.set(DetFilePrio.glyphFor(r.path), skip ? MainActivity.MUT : complete ? MainActivity.GRN : MainActivity.TXT, 0);
                name.setText(r.name); name.setTextColor(skip ? MainActivity.MUT : MainActivity.TXT); name.setTypeface(android.graphics.Typeface.DEFAULT);
                String where = flat && r.parent.length() > 0 ? " · in " + r.parent : "";
                sub.setText(Fmt.size(r.size) + " · " + (skip ? "skipped" : complete ? "done" : DetUi.pct(p)) + where);
                bar.set((float) p, complete ? MainActivity.GRN : MainActivity.ACC, !complete); bar.setVisibility(skip ? INVISIBLE : VISIBLE);
                DetFilePrio.style(prio, lv); prio.setVisibility(VISIBLE);
                boolean media = DetUi.isMedia(r.path);
                play.setVisibility(media && !skip ? VISIBLE : GONE);
                open.setVisibility(!media && complete && !skip ? VISIBLE : GONE);
                setBackground(null);
                setContentDescription(r.name + ", " + Fmt.sayBytes(r.size) + ", " + (skip ? "skipped" : complete ? "complete" : Fmt.sayPct(p) + " done") + ", " + DetFilePrio.say(lv) + (flat && r.parent.length() > 0 ? ", in folder " + r.parent : "") + ". Tap to include or skip.");
            }
        }

        @Override public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo info) {
            super.onInitializeAccessibilityNodeInfo(info);
            if (row == null) return;
            info.setClassName("android.widget.CheckBox"); info.setCheckable(true);
            info.setChecked(row.folder ? row.skipped < row.files : row.priority > 0);
            info.addAction(new AccessibilityNodeInfo.AccessibilityAction(DetUi.actionId(A_SKIP), "Skip"));
            info.addAction(new AccessibilityNodeInfo.AccessibilityAction(DetUi.actionId(A_NORMAL), "Normal priority"));
            if (DetFilePrio.highSupported()) info.addAction(new AccessibilityNodeInfo.AccessibilityAction(DetUi.actionId(A_HIGH), "High priority"));
        }

        @Override public boolean performAccessibilityAction(int action, Bundle args) {
            if (row != null) {
                int lv = action == DetUi.actionId(A_SKIP) ? DetFilePrio.SKIP : action == DetUi.actionId(A_NORMAL) ? DetFilePrio.NORMAL : action == DetUi.actionId(A_HIGH) ? DetFilePrio.HIGH : -2;
                if (lv != -2) {
                    if (row.folder) setPrio(filesIn(row), DetFilePrio.engine(lv));
                    else { List<Row> one = new ArrayList<Row>(); one.add(row); setPrio(one, DetFilePrio.engine(lv)); }
                    return true;
                }
            }
            return super.performAccessibilityAction(action, args);
        }
    }
}
