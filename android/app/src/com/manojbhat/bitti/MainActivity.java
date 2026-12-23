// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.Manifest;
import android.animation.ObjectAnimator;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.DialogInterface;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.text.Editable;
import android.text.InputType;
import android.text.SpannableStringBuilder;
import android.text.Spanned;
import android.text.TextUtils;
import android.text.TextWatcher;
import android.text.style.ForegroundColorSpan;
import android.util.Base64;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.animation.LinearInterpolator;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.BaseAdapter;
import android.widget.Button;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.ScrollView;
import android.widget.TextView;
import org.json.JSONArray;
import org.json.JSONObject;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

public class MainActivity extends Activity {
    static int BG = 0xFF000000, SURF = 0xFF12141A, SURF2 = 0xFF2A2E38, TXT = 0xFFF2F4F8, MUT = 0xFF9AA3B2,
            ACC = 0xFF8FA3FF, ACC2 = 0xFF7AA2FF, GRN = 0xFF4ADE80, RED = 0xFFFF6B6B, AMB = 0xFFFFB547;   // overwritten by Theme.init (see Theme for the one palette)
    static final int PAGE_LIST = 0, PAGE_SEARCH = 1, PAGE_SETTINGS = 2, PAGE_SUB = 3, PAGE_QUEUE = 4, PAGE_SESSION = 5, REQ_PICK = 11, REQ_NOTIF = 12;
    /** Reserved for WP-SET: 21 = ACTION_CREATE_DOCUMENT result (backup export), 22 = ACTION_OPEN_DOCUMENT result (backup import). */
    static final int REQ_BACKUP_EXPORT = 21, REQ_BACKUP_IMPORT = 22;
    static final String[] SORT_NAMES = {"Newest", "Name", "Progress", "Speed", "Size", "Ratio"};
    /** Filter tabs. Every torrent belongs to exactly one tab from 1..5 (see tabOf), so the counts never overlap. */
    static final String[] TAB_NAMES = {"All", "Active", "Seeding", "Completed", "Paused", "Errors"};
    static final int TAB_ALL = 0, TAB_ACTIVE = 1, TAB_SEEDING = 2, TAB_DONE = 3, TAB_PAUSED = 4, TAB_ERRORS = 5;

    private final Handler ui = new Handler(Looper.getMainLooper());
    private float dens;
    private FrameLayout root, pages;
    private View[] pageViews = new View[6];
    private int page = PAGE_LIST;
    private HomeSnack snack; private FrameLayout.LayoutParams snackLp;
    private boolean resumed = false;
    private int themeVer;
    private HomeBackAnim backAnim;
    private boolean suppressPageAnim = false;
    private String lastAppliedDir = "";
    private SharedPreferences uip;

    // list page
    private LinearLayout appBar, selBar, searchRow, bannerBox;
    private TextView tvSub, tvSelCount, tvEmptyTitle;
    private UiIconView icSearch, icMore;
    private LinearLayout selActions; private TextView chipSort;
    private EditText etFilter;
    private HomeTabs tabs;
    private ListView lv;
    private HomeListAnim listAnim;
    private TorrentAdapter adapter;
    private FrameLayout footerBox; private LinearLayout noMatchBox; private TextView tvNoMatch, tvNoMatchLink;
    private ScrollView emptyScroll; private LinearLayout engineView, engineBtns; private TextView tvEngine, tvEngineSub, tvEngineLog; private UiIconView engineLogo;
    private long engineWaitSince = 0;
    private ObjectAnimator pulse;
    private HomeFab fab;
    private TextView btnPaste;
    private boolean fabShown = true, imeVisible = false;
    // undo-based removal (R4)
    private final Set<Integer> removing = new HashSet<Integer>();
    private final List<Integer> undoIds = new ArrayList<Integer>();
    private boolean undoDeleteFiles = false, undoActive = false;
    private final List<JSONObject> shown = new ArrayList<JSONObject>();
    private final int[] fcount = new int[6];
    private int filter = 0, sort = 0; private String query = "";
    private final Set<Integer> selected = new HashSet<Integer>();
    private boolean selecting = false;
    private long turtleHold = 0; private boolean turtleLocal = false;

    // banners
    private LinearLayout polBanner, permBanner, clipBanner;
    private TextView tvPol, tvPerm, tvClip, tvClipSub; private TextView btnPol, btnPerm;
    private int permAction = 0;
    private String clipLink = null;

    // search page
    private EditText etSearch; private TextView tvSearchStatus; private LinearLayout searchState; private TextView tvSearchTitle, tvSearchMsg, tvSearchAction; private HomeEmptyArt searchArt; private Runnable searchActionRun; private ListView lvRes; private HomeShimmer shimmer; private LinearLayout recentRow;
    private ResultAdapter resAdapter;
    private final List<JSONObject> results = new ArrayList<JSONObject>();
    private final Set<String> addedKeys = new HashSet<String>();
    private long searchSeq = 0;

    // other pages
    private HomeSettings settings; private LinearLayout setCat, setSub; private TextView tvSubTitle; private ScrollView subScroll;
    private HomeQueue queue; private HomeSession session;
    private AlertDialog addDialog; private boolean pickPaused;

    // ------------------------------------------------------------------ helpers
    int dp(float v) { return (int) (v * dens + 0.5f); }
    TextView tv(String s, float sp, int color, boolean bold) { return Ui.tv(this, s, sp, color, bold); }
    GradientDrawable rounded(int color, float radiusDp) { return Ui.rounded(this, color, radiusDp); }
    Button btn(String label, int bg, View.OnClickListener l) {
        Button b = new Button(this); b.setText(label); b.setAllCaps(false); b.setTextColor(onFill(bg)); b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        b.setBackground(Ui.ripple(rounded(bg, 12), Theme.RIPPLE)); b.setPadding(dp(14), dp(8), dp(14), dp(8)); b.setMinHeight(0); b.setMinimumHeight(dp(44)); b.setMinWidth(0); b.setMinimumWidth(dp(48));
        b.setOnClickListener(l); return b;
    }
    private static final int INK = 0xFF0E1015, PAPER = 0xFFFFFFFF;   // the two candidates for text on an arbitrary fill (contrast picks one)
    /** Text or glyph colour for a filled button: ON_ACC on the accent, TXT on neutral surfaces, otherwise whichever of near-black and white reads better. */
    static int onFill(int fill) {
        if (fill == ACC) return Theme.ON_ACC;
        if (fill == SURF || fill == SURF2 || fill == BG) return TXT;
        return Theme.contrast(INK, fill) >= Theme.contrast(PAPER, fill) ? INK : PAPER;
    }
    LinearLayout vbox() { return Ui.vbox(this); }
    LinearLayout hbox() { return Ui.hbox(this); }
    LinearLayout.LayoutParams lp(int w, int h, float weight, int l, int t, int r, int b) { return Ui.lp(this, w, h, weight, l, t, r, b); }
    EditText field(String hint, String text, boolean numeric) {
        EditText e = new EditText(this); e.setHint(hint); e.setText(text); e.setTextColor(TXT); e.setHintTextColor(MUT); e.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15);
        e.setBackground(rounded(SURF2, 10)); e.setPadding(dp(12), dp(10), dp(12), dp(10)); e.setSingleLine(!hint.startsWith("Paste"));
        if (numeric) e.setInputType(InputType.TYPE_CLASS_NUMBER); return e;
    }
    void post(Runnable r) { ui.post(r); }
    void bg(Runnable r) { new Thread(r, "bitti-ui-bg").start(); }
    AlertDialog.Builder dlg() { return new AlertDialog.Builder(this, Theme.dialogTheme()); }
    SharedPreferences uiPrefs() { return uip; }
    View view() { return root; }
    long turtleHold() { return turtleHold; }
    int sortMode() { return sort; }
    void setSortMode(int m) { sort = m; uip.edit().putInt("sort", m).apply(); updateSortChip(); if (page == PAGE_LIST) refreshList(); }
    void snack(final String s) { ui.post(new Runnable() { public void run() { if (snack != null) { if (undoActive) flushRemoval(); snack.show(s, false); } } }); }
    void snackErr(final String s) { ui.post(new Runnable() { public void run() { if (snack != null) { if (undoActive) flushRemoval(); snack.show(s, true); } } }); }
    void toast(String s) { snackErr(s); }
    void hideKeyboard(View v) { try { ((InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE)).hideSoftInputFromWindow(v.getWindowToken(), 0); } catch (Throwable ignored) { } }
    static String errText(Throwable e) { String m = e.getMessage(); return m == null || m.length() == 0 ? e.getClass().getSimpleName() : m; }

    // ------------------------------------------------------------------ lifecycle
    @Override protected void onCreate(Bundle b) {
        Theme.init(this); themeVer = Theme.version();
        super.onCreate(b);
        Theme.applyWindow(this);
        dens = getResources().getDisplayMetrics().density;
        uip = getSharedPreferences("bitti_ui", MODE_PRIVATE); sort = Math.max(0, Math.min(SORT_NAMES.length - 1, uip.getInt("sort", 0)));
        buildUi();
        backAnim = new HomeBackAnim(this, backHost);
        HomeOnboard.maybeShow(this, root);
        updateBackCallback(); updateFab();
        startEngine();
        handleIntent(getIntent());
    }
    @Override protected void onNewIntent(Intent i) { super.onNewIntent(i); setIntent(i); handleIntent(i); }
    @Override @SuppressWarnings("deprecation") public void onBackPressed() { handleBack(); }

    /** True while back has to be handled in-app. At the root list this is false and no callback is registered, so the system plays back-to-home. */
    boolean backConsumes() { return selecting || HomeOnboard.visible() || page != PAGE_LIST || (searchRow != null && searchRow.getVisibility() == View.VISIBLE); }
    void updateBackCallback() { if (backAnim != null) backAnim.update(); }
    /** Called by HomeOnboard once its overlay is gone. */
    void onboardClosed() { updateBackCallback(); updateFab(); refreshBanner(); }

    private final HomeBackAnim.Host backHost = new HomeBackAnim.Host() {
        public boolean backConsumes() { return MainActivity.this.backConsumes(); }
        public View backCurrent() { return pageChangeOnBack() ? pageViews[page] : null; }
        public View backUnder() { return pageChangeOnBack() ? pageViews[backTarget()] : null; }
        public void backCommit(boolean animated) { suppressPageAnim = !animated; try { handleBack(); } finally { suppressPageAnim = false; } }
        public void backRestore() { for (int i = 0; i < pageViews.length; i++) { pageViews[i].setScaleX(1f); pageViews[i].setScaleY(1f); pageViews[i].setVisibility(i == page ? View.VISIBLE : View.GONE); } }
    };
    /** True when the next back press leaves the current page for another page (so the gesture animation applies). */
    private boolean pageChangeOnBack() { return !selecting && !HomeOnboard.visible() && page != PAGE_LIST && !(page == PAGE_LIST && searchRow.getVisibility() == View.VISIBLE); }
    private int backTarget() { return page == PAGE_SUB ? PAGE_SETTINGS : PAGE_LIST; }

    void handleBack() {
        if (HomeOnboard.visible()) { HomeOnboard.dismiss(this); return; }
        if (selecting) { exitSelection(); return; }
        if (page == PAGE_LIST && searchRow.getVisibility() == View.VISIBLE) { closeSearchRow(); return; }
        if (page == PAGE_SUB) { settings.close(); show(PAGE_SETTINGS); return; }
        if (page != PAGE_LIST) { show(PAGE_LIST); return; }
        moveTaskToBack(true);
    }
    @Override public void onConfigurationChanged(Configuration c) {
        super.onConfigurationChanged(c);
        if (Theme.followsSystem()) {
            int before = Theme.version(); Theme.init(this);
            if (Theme.version() != before) { recreate(); return; }
        }
        dens = getResources().getDisplayMetrics().density;
        if (root != null) root.requestApplyInsets();
        sizeEmptyView();
    }

    void startEngine() {
        try { startForegroundService(new Intent(this, BittiService.class)); } catch (Throwable t) { toast("Could not start the engine: " + t.getMessage()); }
    }
    /** Restarts the engine process (Restart engine button); torrents are kept. */
    void restartEngine() {
        engineWaitSince = System.currentTimeMillis();
        try { BittiService.restartEngine(this); } catch (Throwable t) { toast("Could not restart the engine: " + t.getMessage()); }
    }
    @Override protected void onResume() {
        super.onResume(); resumed = true;
        if (Theme.version() != themeVer) { recreate(); return; }
        if (!BittiService.running) startEngine();
        refreshBanner(); HomeOnboard.onResume(this); if (!HomeOnboard.visible()) Updater.daily(this); ui.removeCallbacks(tick); ui.post(tick);
        if (pulse != null && !pulse.isStarted()) pulse.start();
        if (Prefs.hasAllFiles() && Prefs.p(this).getString("saveDir", "").length() == 0) {
            final String d = Prefs.saveDir(this);
            if (!d.equals(lastAppliedDir) && Rpc.ready()) { lastAppliedDir = d; bg(new Runnable() { public void run() { try { BittiService.applyPrefsTo(MainActivity.this); } catch (Throwable ignored) { } } }); }
        }
        ui.postDelayed(new Runnable() { public void run() { if (resumed) checkClipboard(); } }, 350);
        if (page == PAGE_SUB && settings != null) settings.open(currentSub);
    }
    @Override protected void onPause() { super.onPause(); resumed = false; ui.removeCallbacks(tick); if (pulse != null) pulse.cancel(); }
    /** Leaving the app commits a pending Undo removal (the torrent is only really removed when the snackbar expires or the app is backgrounded). */
    @Override protected void onStart() { super.onStart(); BittiService.uiVisible(true); }
    @Override protected void onStop() { super.onStop(); BittiService.uiVisible(false); flushRemoval(); }
    @Override public void onWindowFocusChanged(boolean has) { super.onWindowFocusChanged(has); if (has) checkClipboard(); }
    @Override public void onRequestPermissionsResult(int rc, String[] p, int[] r) { super.onRequestPermissionsResult(rc, p, r); refreshBanner(); HomeOnboard.onResume(this); }

    private final Runnable tick = new Runnable() {
        public void run() {
            if (!resumed) return;
            refreshList();
            if (page == PAGE_QUEUE) queue.refresh();
            if (page == PAGE_SESSION) session.refresh();
            ui.postDelayed(this, 1000);
        }
    };

    // ------------------------------------------------------------------ UI construction
    void buildUi() {
        root = new FrameLayout(this); root.setBackgroundColor(BG);
        UiInsets.apply(root, new UiInsets.Listener() {
            public void onInsets(int l, int t, int r, int b, boolean ime) { boolean was = imeVisible; imeVisible = ime; if (was != ime) updateFab(); }
        });
        pages = new FrameLayout(this);
        pageViews[PAGE_LIST] = buildListPage(); pageViews[PAGE_SEARCH] = buildSearchPage(); pageViews[PAGE_SETTINGS] = buildSettingsPage();
        pageViews[PAGE_SUB] = buildSubPage(); pageViews[PAGE_QUEUE] = buildQueuePage(); pageViews[PAGE_SESSION] = buildSessionPage();
        for (View v : pageViews) { v.setBackgroundColor(BG); pages.addView(v, new FrameLayout.LayoutParams(-1, -1)); }
        root.addView(pages, new FrameLayout.LayoutParams(-1, -1));
        snack = new HomeSnack(this);
        snack.setHeightListener(new HomeSnack.HeightListener() { public void onSnackHeight(int h) { liftFab(h); } });
        snackLp = new FrameLayout.LayoutParams(-1, -2, Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL); snackLp.setMargins(dp(12), 0, dp(12), dp(16));
        root.addView(snack, snackLp);
        setContentView(root);
        show(PAGE_LIST);
        try {
            int rs = uip.getInt("reopenSub", -1); long rt = uip.getLong("reopenSubAt", 0);
            uip.edit().remove("reopenSub").remove("reopenSubAt").apply();
            if (rs >= 0 && System.currentTimeMillis() - rt < 10000) openSettingsSub(rs);
        } catch (Throwable ignored) { }
        try { HomeAddSheet.cleanOrphans(this); } catch (Throwable ignored) { }
    }

    private int currentSub = -1;
    /** 0 = list, 1 = a page opened from the list, 2 = a page opened from a page. Going deeper slides in from the right, going back from the left. */
    private static int depthOf(int p) { return p == PAGE_LIST ? 0 : p == PAGE_SUB ? 2 : 1; }
    void show(int p) {
        if (p != PAGE_LIST && selecting) exitSelection();
        hideKeyboard(root);
        final int old = page;
        page = p;
        boolean animate = !suppressPageAnim && old != p && UiMotion.enabled() && pageViews[p] != null;
        for (int i = 0; i < pageViews.length; i++) {
            View v = pageViews[i]; v.animate().cancel();
            v.setTranslationX(0); v.setScaleX(1f); v.setScaleY(1f); v.setAlpha(1f);
            if (i != p && !(animate && i == old)) v.setVisibility(View.GONE);
        }
        pageViews[p].setVisibility(View.VISIBLE);
        if (p == PAGE_SETTINGS) settings.buildCategories();
        if (p == PAGE_QUEUE) queue.refresh();
        if (p == PAGE_SESSION) session.refresh();
        if (p == PAGE_LIST) { refreshBanner(); refreshList(); }
        if (animate) {
            int dir = depthOf(p) >= depthOf(old) ? 1 : -1;
            final View in = pageViews[p], out = pageViews[old];
            in.setAlpha(0f); in.setTranslationX(dir * dp(36));
            in.animate().alpha(1f).translationX(0).setInterpolator(UiMotion.EMPH_DECEL).setDuration(UiMotion.dur(this, 240)).start();
            out.animate().alpha(0f).translationX(-dir * dp(24)).setInterpolator(UiMotion.EMPH_ACCEL).setDuration(UiMotion.dur(this, 160))
                .withEndAction(new Runnable() { public void run() { if (page != old) { out.setVisibility(View.GONE); out.setAlpha(1f); out.setTranslationX(0); } } }).start();
        }
        updateBackCallback(); updateFab();
    }
    void openSettingsSub(int key) {
        currentSub = key; settings.open(key); tvSubTitle.setText(settings.titleOf(key)); subScroll.scrollTo(0, 0); show(PAGE_SUB);
    }

    LinearLayout pageBar(String title, final Runnable back) {
        LinearLayout bar = hbox(); bar.setPadding(dp(4), dp(4), dp(8), dp(4)); bar.setMinimumHeight(dp(56));
        UiIconView bk = new UiIconView(this, Ui.BACK, TXT, "Back"); bk.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { back.run(); } });
        bar.addView(bk, lp(-2, -2, 0, 0, 0, 4, 0));
        TextView t = tv(title, 20, TXT, true); t.setSingleLine(true); t.setEllipsize(TextUtils.TruncateAt.END);
        bar.addView(t, lp(0, -2, 1, 0, 0, 0, 0));
        return bar;
    }
    private final Runnable backToList = new Runnable() { public void run() { show(PAGE_LIST); } };

    // ---- list page
    LinearLayout buildListPage() {
        LinearLayout pg = vbox();
        // app bar: brand + live speeds, then Search and More only (the FAB is the one Add entry; Sort lives in the filter row and in More)
        appBar = hbox(); appBar.setPadding(dp(16), dp(4), dp(4), dp(4)); appBar.setMinimumHeight(dp(64));
        UiIconView logo = new UiIconView(this, Ui.LOGO, 0, "BITTI", 36, 28).plain();
        appBar.addView(logo, lp(-2, -2, 0, 0, 0, 10, 0));
        LinearLayout names = vbox();
        TextView brand = tv("BITTI", 24, TXT, true); names.addView(brand);
        tvSub = Ui.line(this, "", 11.5f, MUT, false); tvSub.setPadding(0, dp(2), 0, dp(6)); tvSub.setMinHeight(dp(32)); tvSub.setClickable(true);
        tvSub.setContentDescription("Current speeds. Tap to change speed limits");
        tvSub.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { UiHaptic.tap(v); settings.buildCategories(); openSettingsSub(HomeSettings.ST_BANDWIDTH); } });
        names.addView(tvSub);
        appBar.addView(names, lp(0, -2, 1, 0, 0, 4, 0));
        icSearch = new UiIconView(this, Ui.SEARCH, TXT, "Filter by name"); icSearch.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { toggleSearchRow(); } });
        icMore = new UiIconView(this, Ui.MORE, TXT, "More options"); icMore.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { overflowMenu(v); } });
        appBar.addView(icSearch); appBar.addView(icMore);
        // selection bar (top: close, count, select all) and action bar (bottom, one-hand reachable)
        selBar = hbox(); selBar.setPadding(dp(4), dp(4), dp(4), dp(4)); selBar.setMinimumHeight(dp(64)); selBar.setBackgroundColor(SURF); selBar.setVisibility(View.GONE);
        UiIconView sc = new UiIconView(this, Ui.CLOSE, TXT, "Exit selection"); sc.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { exitSelection(); } });
        selBar.addView(sc);
        tvSelCount = Ui.line(this, "0 selected", 18, TXT, true); tvSelCount.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE); selBar.addView(tvSelCount, lp(0, -2, 1, 4, 0, 4, 0));
        UiIconView sa = new UiIconView(this, Ui.SELECT_ALL, TXT, "Select all"); sa.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { selectAll(); } });
        selBar.addView(sa);
        pg.addView(appBar); pg.addView(selBar);
        // filter row: name filter, sort chip, close
        searchRow = hbox(); searchRow.setPadding(dp(12), dp(2), dp(4), dp(6)); searchRow.setVisibility(View.GONE);
        etFilter = field("Filter by name", "", false); etFilter.setImeOptions(EditorInfo.IME_ACTION_SEARCH);
        etFilter.addTextChangedListener(new TextWatcher() {
            public void beforeTextChanged(CharSequence s, int a, int b, int c) { }
            public void onTextChanged(CharSequence s, int a, int b, int c) { }
            public void afterTextChanged(Editable e) { query = e.toString().trim().toLowerCase(Locale.getDefault()); refreshList(); }
        });
        etFilter.setOnEditorActionListener(new TextView.OnEditorActionListener() { public boolean onEditorAction(TextView v, int a, android.view.KeyEvent e) { hideKeyboard(v); return true; } });
        searchRow.addView(etFilter, lp(0, -2, 1, 0, 0, 6, 0));
        chipSort = Ui.line(this, "", 13, TXT, false); chipSort.setMinHeight(dp(44)); chipSort.setGravity(Gravity.CENTER_VERTICAL); chipSort.setPadding(dp(12), 0, dp(12), 0);
        chipSort.setBackground(Ui.ripple(rounded(SURF2, 18), Theme.RIPPLE)); chipSort.setClickable(true);
        chipSort.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { sortMenu(v); } });
        updateSortChip();
        searchRow.addView(chipSort, lp(-2, -2, 0, 0, 0, 2, 0));
        UiIconView cl = new UiIconView(this, Ui.CLOSE, MUT, "Close filter"); cl.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { closeSearchRow(); } });
        searchRow.addView(cl);
        pg.addView(searchRow);
        // banners
        bannerBox = vbox(); bannerBox.setPadding(dp(12), dp(0), dp(12), dp(0));
        polBanner = makeBanner(AMB, true); tvPol = (TextView) ((LinearLayout) polBanner.getChildAt(0)).getChildAt(0);
        btnPol = (TextView) polBanner.getChildAt(1);
        btnPol.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { onPolicyAction(); } });
        permBanner = makeBanner(AMB, true); tvPerm = (TextView) ((LinearLayout) permBanner.getChildAt(0)).getChildAt(0); btnPerm = (TextView) permBanner.getChildAt(1);
        btnPerm.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { onBannerAction(); } });
        clipBanner = makeBanner(ACC, true); tvClip = (TextView) ((LinearLayout) clipBanner.getChildAt(0)).getChildAt(0); tvClipSub = (TextView) ((LinearLayout) clipBanner.getChildAt(0)).getChildAt(1);
        ((TextView) clipBanner.getChildAt(1)).setText("Add");
        ((TextView) clipBanner.getChildAt(1)).setOnClickListener(new View.OnClickListener() { public void onClick(View v) { addClipboard(); } });
        UiIconView clx = new UiIconView(this, Ui.CLOSE, MUT, "Dismiss clipboard suggestion", 40, 18);
        clx.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { dismissClip(); } });
        clipBanner.addView(clx);
        bannerBox.addView(polBanner, lp(-1, -2, 0, 0, 4, 0, 4)); bannerBox.addView(permBanner, lp(-1, -2, 0, 0, 4, 0, 4)); bannerBox.addView(clipBanner, lp(-1, -2, 0, 0, 4, 0, 4));
        polBanner.setVisibility(View.GONE); permBanner.setVisibility(View.GONE); clipBanner.setVisibility(View.GONE);
        pg.addView(bannerBox);
        // tabs
        HorizontalScrollView hs = new HorizontalScrollView(this); hs.setHorizontalScrollBarEnabled(false); hs.setFillViewport(true); hs.setOverScrollMode(View.OVER_SCROLL_NEVER);
        tabs = new HomeTabs(this, TAB_NAMES);
        tabs.setListener(new HomeTabs.Listener() { public void onTab(int i) { filter = i; refreshList(); lv.setSelection(0); } });
        hs.addView(tabs, new FrameLayout.LayoutParams(-2, -2)); pg.addView(hs, new LinearLayout.LayoutParams(-1, -2));
        // state frame
        FrameLayout sf = new FrameLayout(this);
        adapter = new TorrentAdapter();
        lv = new ListView(this); lv.setDivider(null); lv.setDividerHeight(0); lv.setClipToPadding(false); lv.setPadding(0, 0, 0, dp(96)); lv.setSelector(android.R.color.transparent);
        footerBox = new FrameLayout(this);
        noMatchBox = vbox(); noMatchBox.setGravity(Gravity.CENTER_HORIZONTAL); noMatchBox.setPadding(dp(32), dp(48), dp(32), dp(24)); noMatchBox.setVisibility(View.GONE);
        tvNoMatch = tv("", 15, MUT, false); tvNoMatch.setGravity(Gravity.CENTER); noMatchBox.addView(tvNoMatch);
        tvNoMatchLink = tv("Show all", 14, ACC, true); tvNoMatchLink.setGravity(Gravity.CENTER); tvNoMatchLink.setMinHeight(dp(48)); tvNoMatchLink.setPadding(dp(20), dp(12), dp(20), dp(12)); tvNoMatchLink.setClickable(true);
        tvNoMatchLink.setBackground(Ui.ripple(null, Theme.RIPPLE));
        tvNoMatchLink.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { clearFilters(); } });
        noMatchBox.addView(tvNoMatchLink, lp(-2, -2, 0, 0, 8, 0, 0));
        footerBox.addView(noMatchBox, new FrameLayout.LayoutParams(-1, -2)); lv.addFooterView(footerBox, null, false);
        lv.setAdapter(adapter); lv.setOverScrollMode(View.OVER_SCROLL_NEVER);
        listAnim = new HomeListAnim(lv);
        lv.setOnScrollListener(new android.widget.AbsListView.OnScrollListener() {
            int lastTop = 0, lastFirst = 0;
            public void onScrollStateChanged(android.widget.AbsListView v, int st) { }
            public void onScroll(android.widget.AbsListView v, int first, int vis, int total) {
                if (fab == null) return;
                View c0 = v.getChildAt(0); int top = c0 == null ? 0 : c0.getTop();
                if (first == 0 && top >= 0) fab.setExtended(true);
                else if (first > lastFirst || (first == lastFirst && top < lastTop - dp(6))) fab.setExtended(false);   // scrolling down: shrink
                else if (first < lastFirst || top > lastTop + dp(6)) fab.setExtended(true);                              // scrolling up: expand
                lastFirst = first; lastTop = top;
            }
        });
        sf.addView(lv, new FrameLayout.LayoutParams(-1, -1));
        buildEmptyView(); sf.addView(emptyScroll, new FrameLayout.LayoutParams(-1, -1));
        buildEngineView(); sf.addView(engineView, new FrameLayout.LayoutParams(-1, -1));
        fab = new HomeFab(this, "Add torrent"); fab.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { addSheet(); } });
        FrameLayout.LayoutParams fl = new FrameLayout.LayoutParams(-2, -2, Gravity.BOTTOM | Gravity.END); fl.setMargins(0, 0, dp(16), dp(16));
        sf.addView(fab, fl);
        pg.addView(sf, new LinearLayout.LayoutParams(-1, 0, 1));
        // bottom selection actions
        selActions = hbox(); selActions.setBackgroundColor(SURF); selActions.setPadding(dp(4), 0, dp(4), 0); selActions.setVisibility(View.GONE); selActions.setElevation(dp(6));
        selActions.addView(selAction(Ui.PAUSE, TXT, "Pause", new View.OnClickListener() { public void onClick(View v) { bulk("torrents.pause", "Paused"); } }), lp(0, dp(60), 1, 0, 0, 0, 0));
        selActions.addView(selAction(Ui.PLAY, TXT, "Resume", new View.OnClickListener() { public void onClick(View v) { bulk("torrents.resume", "Resumed"); } }), lp(0, dp(60), 1, 0, 0, 0, 0));
        selActions.addView(selAction(Ui.RECHECK, TXT, "Recheck", new View.OnClickListener() { public void onClick(View v) { bulk("torrents.recheck", "Rechecking"); } }), lp(0, dp(60), 1, 0, 0, 0, 0));
        selActions.addView(selAction(Ui.TRASH, RED, "Remove", new View.OnClickListener() { public void onClick(View v) { confirmRemove(new ArrayList<Integer>(selected)); } }), lp(0, dp(60), 1, 0, 0, 0, 0));
        selActions.addView(selAction(Ui.MORE, TXT, "More", new View.OnClickListener() { public void onClick(View v) { selMenu(v); } }), lp(0, dp(60), 1, 0, 0, 0, 0));
        pg.addView(selActions, new LinearLayout.LayoutParams(-1, dp(60)));
        return pg;
    }
    /** One bottom-bar action: icon over a small label, whole cell tappable (48 dp and up). */
    private View selAction(int icon, int color, String label, View.OnClickListener l) {
        LinearLayout c = vbox(); c.setGravity(Gravity.CENTER); c.setClickable(true); c.setContentDescription(label + " selected"); c.setBackground(Ui.ripple(null, Theme.RIPPLE));
        c.addView(new UiIconView(this, icon, color, null, 32, 22).plain());
        TextView t = Ui.line(this, label, 10.5f, color == TXT ? MUT : color, false); t.setGravity(Gravity.CENTER); c.addView(t);
        c.setOnClickListener(l); return c;
    }
    void updateSortChip() { if (chipSort != null) { chipSort.setText("Sort: " + SORT_NAMES[sort]); chipSort.setContentDescription("Sort by " + SORT_NAMES[sort].toLowerCase(Locale.US) + ". Change sort order"); } }
    void clearFilters() { filter = TAB_ALL; if (tabs != null) tabs.select(TAB_ALL, true); if (searchRow.getVisibility() == View.VISIBLE) closeSearchRow(); else { query = ""; refreshList(); } }

    /** A compact banner: [title / optional sub] [action pill]. Child 0 = text column, child 1 = action. */
    LinearLayout makeBanner(int accent, boolean withSub) {
        LinearLayout b = hbox(); b.setBackground(rounded(Ui.alpha(accent, 0x26), 14)); b.setPadding(dp(14), dp(8), dp(8), dp(8)); b.setMinimumHeight(dp(52));
        LinearLayout col = vbox();
        TextView t = tv("", 13, accent == AMB ? AMB : TXT, accent != AMB); t.setMaxLines(2); t.setEllipsize(TextUtils.TruncateAt.END); col.addView(t);
        TextView s = Ui.line(this, "", 12, MUT, false); s.setPadding(0, dp(1), 0, 0); s.setVisibility(View.GONE); col.addView(s);
        b.addView(col, lp(0, -2, 1, 0, 0, 8, 0));
        TextView a = tv("Allow", 13, onFill(accent), true); a.setGravity(Gravity.CENTER); a.setMinHeight(dp(48)); a.setPadding(dp(14), 0, dp(14), 0);
        a.setBackground(Ui.ripple(rounded(accent, 12), Theme.RIPPLE)); a.setClickable(true); b.addView(a);
        return b;
    }

    private LinearLayout emptyCol;
    void buildEmptyView() {
        emptyScroll = new ScrollView(this); emptyScroll.setFillViewport(true); emptyScroll.setVisibility(View.GONE);
        LinearLayout col = vbox(); emptyCol = col; col.setGravity(Gravity.CENTER_HORIZONTAL); col.setPadding(dp(24), dp(16), dp(24), dp(32));
        col.addView(new HomeEmptyArt(this), lp(-2, -2, 0, 0, 8, 0, 0));
        tvEmptyTitle = tv("No torrents yet", 20, TXT, true); tvEmptyTitle.setGravity(Gravity.CENTER); tvEmptyTitle.setAccessibilityHeading(true); col.addView(tvEmptyTitle, lp(-2, -2, 0, 0, 6, 0, 6));
        TextView sub = tv("Paste a magnet link, pick a .torrent file, or search the web. You can also tap a magnet link or a .torrent file in your browser or file manager and choose BITTI. Downloads are saved to your Downloads folder.", 14, MUT, false); sub.setGravity(Gravity.CENTER);
        col.addView(sub, lp(-2, -2, 0, 0, 0, 0, 20));
        btnPaste = bigAction(Ui.CLIPBOARD, "Paste magnet from clipboard", ACC, new View.OnClickListener() { public void onClick(View v) { emptyPaste(); } });
        col.addView(btnPaste, lp(-1, -2, 0, 0, 0, 0, 10));
        col.addView(bigAction(Ui.FILE, "Choose .torrent file", SURF2, new View.OnClickListener() { public void onClick(View v) { pickTorrent(); } }), lp(-1, -2, 0, 0, 0, 0, 10));
        col.addView(bigAction(Ui.GLOBE, "Search the web", SURF2, new View.OnClickListener() { public void onClick(View v) { show(PAGE_SEARCH); } }), lp(-1, -2, 0, 0, 0, 0, 0));
        FrameLayout.LayoutParams cp = new FrameLayout.LayoutParams(Math.min(dp(480), getResources().getDisplayMetrics().widthPixels), -2); cp.gravity = Gravity.CENTER_HORIZONTAL;
        emptyScroll.addView(col, cp);
    }
    /** Re-clamps the empty-state column to the current window width (rotation, unfold). */
    void sizeEmptyView() {
        if (emptyCol == null) return;
        FrameLayout.LayoutParams cp = (FrameLayout.LayoutParams) emptyCol.getLayoutParams();
        cp.width = Math.min(dp(480), getResources().getDisplayMetrics().widthPixels); emptyCol.setLayoutParams(cp);
    }
    TextView bigAction(final int icon, String label, int bg, View.OnClickListener l) {
        final int fg = onFill(bg);
        final TextView b = tv(label, 15, fg, true); b.setGravity(Gravity.CENTER_VERTICAL); b.setMinHeight(dp(56)); b.setPadding(dp(56), 0, dp(16), 0);
        final android.graphics.drawable.Drawable ic = new android.graphics.drawable.Drawable() {
            final android.graphics.Paint p = new android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG);
            public void draw(android.graphics.Canvas c) { Ui.icon(c, icon, getBounds().left + dp(28), getBounds().centerY(), dp(22), fg, p); }
            public void setAlpha(int a) { } public void setColorFilter(android.graphics.ColorFilter f) { } public int getOpacity() { return android.graphics.PixelFormat.TRANSLUCENT; }
        };
        android.graphics.drawable.LayerDrawable ld = new android.graphics.drawable.LayerDrawable(new android.graphics.drawable.Drawable[]{rounded(bg, 16), ic});
        b.setBackground(Ui.ripple(ld, Theme.RIPPLE)); b.setOnClickListener(l); b.setClickable(true); b.setContentDescription(label); return b;
    }

    void buildEngineView() {
        engineView = vbox(); engineView.setGravity(Gravity.CENTER); engineView.setPadding(dp(32), dp(32), dp(32), dp(64)); engineView.setVisibility(View.GONE);
        engineLogo = new UiIconView(this, Ui.LOGO, 0, "BITTI engine", 88, 72).plain();
        engineView.addView(engineLogo, lp(-2, -2, 0, 0, 0, 0, 16));
        tvEngine = tv("Starting engine…", 18, TXT, true); tvEngine.setGravity(Gravity.CENTER); tvEngine.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE); engineView.addView(tvEngine);
        tvEngineSub = tv("", 13, MUT, false); tvEngineSub.setGravity(Gravity.CENTER); tvEngineSub.setPadding(0, dp(8), 0, 0); engineView.addView(tvEngineSub);
        tvEngineLog = tv("", 11.5f, MUT, false); tvEngineLog.setTypeface(Typeface.MONOSPACE); tvEngineLog.setMaxLines(8); tvEngineLog.setEllipsize(TextUtils.TruncateAt.END);
        tvEngineLog.setBackground(rounded(SURF2, 12)); tvEngineLog.setPadding(dp(12), dp(10), dp(12), dp(10)); tvEngineLog.setVisibility(View.GONE);
        LinearLayout.LayoutParams ll = lp(-1, -2, 0, 0, 16, 0, 0); ll.width = Math.min(dp(420), getResources().getDisplayMetrics().widthPixels - dp(64)); engineView.addView(tvEngineLog, ll);
        engineBtns = hbox(); engineBtns.setVisibility(View.GONE);
        engineBtns.addView(btn("Restart engine", ACC, new View.OnClickListener() { public void onClick(View v) { restartEngine(); } }), lp(-2, -2, 0, 0, 0, 10, 0));
        engineBtns.addView(btn("Copy log", SURF2, new View.OnClickListener() { public void onClick(View v) {
            String lg = BittiService.lastLog == null ? "" : BittiService.lastLog;
            ((ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE)).setPrimaryClip(ClipData.newPlainText("BITTI log", (BittiService.status == null ? "" : BittiService.status) + "\n" + lg));
            UiHaptic.confirm(v); snack("Log copied");
        } }), lp(-2, -2, 0, 0, 0, 0, 0));
        engineView.addView(engineBtns, lp(-2, -2, 0, 0, 20, 0, 0));
        pulse = ObjectAnimator.ofFloat(engineLogo, "alpha", 0.45f, 1f); pulse.setDuration(900); pulse.setRepeatCount(ObjectAnimator.INFINITE); pulse.setRepeatMode(ObjectAnimator.REVERSE); pulse.setInterpolator(new LinearInterpolator());
    }

    // ---- search (web) page
    LinearLayout buildSearchPage() {
        LinearLayout p = vbox();
        p.addView(pageBar("Search the web", backToList));
        LinearLayout row = hbox(); row.setPadding(dp(16), dp(4), dp(16), dp(4));
        etSearch = field("Search the Internet Archive and your providers", "", false);
        etSearch.setImeOptions(EditorInfo.IME_ACTION_SEARCH);
        etSearch.setOnEditorActionListener(new TextView.OnEditorActionListener() { public boolean onEditorAction(TextView v, int a, android.view.KeyEvent e) { doSearch(); return true; } });
        row.addView(etSearch, lp(0, -2, 1, 0, 0, 8, 0));
        row.addView(btn("Go", ACC, new View.OnClickListener() { public void onClick(View v) { doSearch(); } }));
        p.addView(row);
        HorizontalScrollView hs = new HorizontalScrollView(this); hs.setHorizontalScrollBarEnabled(false);
        recentRow = hbox(); recentRow.setPadding(dp(12), dp(4), dp(12), dp(4)); hs.addView(recentRow); p.addView(hs);
        tvSearchStatus = tv("Results from the Internet Archive are free to download legally.", 13, MUT, false); tvSearchStatus.setPadding(dp(18), dp(8), dp(18), dp(8)); p.addView(tvSearchStatus);
        FrameLayout area = new FrameLayout(this);
        resAdapter = new ResultAdapter();
        lvRes = new ListView(this); lvRes.setDivider(null); lvRes.setDividerHeight(0); lvRes.setPadding(0, dp(2), 0, dp(24)); lvRes.setClipToPadding(false);
        lvRes.setSelector(android.R.color.transparent); lvRes.setAdapter(resAdapter); lvRes.setOverScrollMode(View.OVER_SCROLL_NEVER);
        area.addView(lvRes, new FrameLayout.LayoutParams(-1, -1));
        shimmer = new HomeShimmer(this); shimmer.setVisibility(View.GONE); area.addView(shimmer, new FrameLayout.LayoutParams(-1, -2));
        searchState = vbox(); searchState.setGravity(Gravity.CENTER_HORIZONTAL); searchState.setPadding(dp(32), dp(8), dp(32), dp(24)); searchState.setVisibility(View.GONE);
        searchArt = new HomeEmptyArt(this, HomeEmptyArt.SEARCH, 0.72f); searchState.addView(searchArt, lp(-2, -2, 0, 0, 0, 0, 4));
        tvSearchTitle = tv("", 18, TXT, true); tvSearchTitle.setGravity(Gravity.CENTER); tvSearchTitle.setAccessibilityHeading(true); searchState.addView(tvSearchTitle, lp(-2, -2, 0, 0, 0, 0, 6));
        tvSearchMsg = tv("", 14, MUT, false); tvSearchMsg.setGravity(Gravity.CENTER); searchState.addView(tvSearchMsg, lp(-2, -2, 0, 0, 0, 0, 14));
        tvSearchAction = tv("", 14, ACC, true); tvSearchAction.setGravity(Gravity.CENTER); tvSearchAction.setMinHeight(dp(48)); tvSearchAction.setPadding(dp(20), dp(12), dp(20), dp(12)); tvSearchAction.setClickable(true);
        tvSearchAction.setBackground(Ui.ripple(rounded(Ui.alpha(ACC, 0x26), 14), Theme.RIPPLE)); tvSearchAction.setVisibility(View.GONE);
        tvSearchAction.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { if (searchActionRun != null) searchActionRun.run(); } });
        searchState.addView(tvSearchAction);
        area.addView(searchState, new FrameLayout.LayoutParams(-1, -2, Gravity.TOP));
        p.addView(area, lp(-1, 0, 1, 0, 0, 0, 0));
        loadRecents();
        return p;
    }

    // ---- settings pages
    LinearLayout buildSettingsPage() {
        LinearLayout p = vbox();
        LinearLayout bar = hbox(); bar.setPadding(dp(4), dp(4), dp(8), dp(0)); bar.setMinimumHeight(dp(56));
        UiIconView bk = new UiIconView(this, Ui.BACK, TXT, "Back"); bk.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { show(PAGE_LIST); } });
        bar.addView(bk); p.addView(bar);
        p.addView(tv("Settings", 30, TXT, false), lp(-2, -2, 0, 20, 4, 20, 12));
        ScrollView sv = new ScrollView(this); sv.setOverScrollMode(View.OVER_SCROLL_NEVER);
        setCat = vbox(); setCat.setPadding(0, 0, 0, dp(32)); sv.addView(setCat);
        p.addView(sv, lp(-1, 0, 1, 0, 0, 0, 0));
        setSub = vbox(); setSub.setPadding(0, 0, 0, dp(32));
        settings = new HomeSettings(this, setCat, setSub);
        return p;
    }
    LinearLayout buildSubPage() {
        LinearLayout p = vbox();
        LinearLayout bar = hbox(); bar.setPadding(dp(4), dp(4), dp(8), dp(0)); bar.setMinimumHeight(dp(56));
        UiIconView bk = new UiIconView(this, Ui.BACK, TXT, "Back"); bk.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { handleBack(); } });
        bar.addView(bk); p.addView(bar);
        tvSubTitle = tv("", 28, TXT, false); tvSubTitle.setSingleLine(true); tvSubTitle.setEllipsize(TextUtils.TruncateAt.END); p.addView(tvSubTitle, lp(-1, -2, 0, 20, 4, 20, 8));
        subScroll = new ScrollView(this); subScroll.setOverScrollMode(View.OVER_SCROLL_NEVER); subScroll.addView(setSubHolder());
        p.addView(subScroll, lp(-1, 0, 1, 0, 0, 0, 0));
        return p;
    }
    private View setSubHolder() { if (setSub == null) { setSub = vbox(); setSub.setPadding(0, 0, 0, dp(32)); } return setSub; }

    LinearLayout buildQueuePage() {
        LinearLayout p = vbox();
        p.addView(pageBar("Modify queue", backToList));
        TextView hint = tv("Torrents run top to bottom, as many at a time as Active downloads allows. Move one up to start it sooner.", 12.5f, MUT, false); hint.setPadding(dp(18), dp(2), dp(18), dp(8)); p.addView(hint);
        FrameLayout f = new FrameLayout(this);
        ListView q = new ListView(this); q.setDivider(null); q.setDividerHeight(0); q.setSelector(android.R.color.transparent); q.setOverScrollMode(View.OVER_SCROLL_NEVER);
        TextView e = tv("Nothing waiting in the queue.", 14, MUT, false); e.setGravity(Gravity.CENTER); e.setPadding(dp(32), dp(48), dp(32), dp(32)); e.setVisibility(View.GONE);
        f.addView(q, new FrameLayout.LayoutParams(-1, -1)); f.addView(e, new FrameLayout.LayoutParams(-1, -2, Gravity.TOP));
        p.addView(f, lp(-1, 0, 1, 0, 0, 0, 0));
        queue = new HomeQueue(this, q, e);
        return p;
    }
    LinearLayout buildSessionPage() {
        LinearLayout p = vbox();
        p.addView(pageBar("Session status", backToList));
        ScrollView sv = new ScrollView(this); sv.setOverScrollMode(View.OVER_SCROLL_NEVER);
        LinearLayout body = vbox(); sv.addView(body);
        session = new HomeSession(this, body);
        p.addView(sv, lp(-1, 0, 1, 0, 0, 0, 0));
        return p;
    }

    // ------------------------------------------------------------------ search row (in-list filter)
    void toggleSearchRow() {
        if (searchRow.getVisibility() == View.VISIBLE) closeSearchRow();
        else { searchRow.setVisibility(View.VISIBLE); updateSortChip(); etFilter.requestFocus(); ((InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE)).showSoftInput(etFilter, 0); updateBackCallback(); }
    }
    void closeSearchRow() { hideKeyboard(etFilter); etFilter.setText(""); searchRow.setVisibility(View.GONE); query = ""; refreshList(); updateBackCallback(); }

    // ------------------------------------------------------------------ banners / permissions / policy / clipboard
    void refreshBanner() {
        if (permBanner == null) return;
        if (!Prefs.hasAllFiles()) { tvPerm.setText("Allow “All files access” so BITTI can save into your Downloads folder."); btnPerm.setText("Allow"); permAction = 1; permBanner.setVisibility(View.VISIBLE); }
        else if (Build.VERSION.SDK_INT >= 33 && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) { tvPerm.setText("Allow notifications to see progress and finished downloads."); btnPerm.setText("Allow"); permAction = 2; permBanner.setVisibility(View.VISIBLE); }
        else permBanner.setVisibility(View.GONE);
    }
    void onBannerAction() {
        if (permAction == 1) openAllFiles();
        else if (permAction == 2 && Build.VERSION.SDK_INT >= 33) requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, REQ_NOTIF);
    }
    private boolean policyIsWifi = false; private int polTarget = HomeSettings.ST_POWER;
    void refreshPolicy() {
        String r = BittiService.policyReason;
        if (r == null || r.length() == 0) { polBanner.setVisibility(View.GONE); return; }
        String lr = r.toLowerCase(Locale.US); policyIsWifi = lr.contains("wi-fi");
        polTarget = lr.contains("vpn") ? HomeSettings.ST_PRIVACY : lr.contains("schedule") ? HomeSettings.ST_SCHEDULE : lr.contains("storage") ? HomeSettings.ST_STORAGE : HomeSettings.ST_POWER;
        tvPol.setText(r + (policyIsWifi ? ". Downloads start on Wi-Fi." : ". Downloads are on hold."));
        btnPol.setText(policyIsWifi ? "Download anyway" : "Settings");
        polBanner.setVisibility(View.VISIBLE);
    }
    void onPolicyAction() {
        if (policyIsWifi) { Prefs.setWifiOnly(this, false); pushPrefs(); BittiService.kick(); polBanner.setVisibility(View.GONE); snack("Wi-Fi only turned off. Downloads will continue on mobile data."); }
        else { settings.buildCategories(); openSettingsSub(polTarget); }
    }

    static String extractLink(String s) {
        if (s == null) return null;
        s = s.trim(); if (s.length() < 8) return null;
        int m = s.toLowerCase(Locale.US).indexOf("magnet:?");
        if (m >= 0) { int e = m; while (e < s.length() && !Character.isWhitespace(s.charAt(e))) e++; String l = s.substring(m, e); return l.toLowerCase(Locale.US).contains("xt=urn:bt") ? l : null; }
        String low = s.toLowerCase(Locale.US);
        if ((low.startsWith("http://") || low.startsWith("https://")) && s.indexOf(' ') < 0 && s.indexOf('\n') < 0) {
            int q = low.indexOf('?'); String path = q >= 0 ? low.substring(0, q) : low;
            if (path.endsWith(".torrent")) return s;
        }
        return null;
    }
    static String hashOf(String link) {
        if (link == null) return null;
        Matcher m = Pattern.compile("xt=urn:btih:([0-9a-fA-F]{40})").matcher(link);
        return m.find() ? m.group(1).toLowerCase(Locale.US) : null;
    }
    static String nameOf(String link) {
        Matcher m = Pattern.compile("[?&]dn=([^&]+)").matcher(link);
        if (m.find()) { try { return Uri.decode(m.group(1).replace('+', ' ')); } catch (Throwable ignored) { } }
        String h = hashOf(link); if (h != null) return h.substring(0, 12) + "…";
        int s = link.lastIndexOf('/'); return s >= 0 ? link.substring(s + 1) : link;
    }
    boolean inList(String hash) {
        if (hash == null) return false;
        JSONArray ls = BittiService.list; if (ls == null) return false;
        for (int i = 0; i < ls.length(); i++) { JSONObject t = ls.optJSONObject(i); if (t != null && hash.equalsIgnoreCase(t.optString("hash"))) return true; }
        return false;
    }
    String readClipLink() {
        try {
            ClipboardManager cm = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
            if (cm == null || !cm.hasPrimaryClip()) return null;
            ClipData cd = cm.getPrimaryClip(); if (cd == null || cd.getItemCount() == 0) return null;
            CharSequence cs = cd.getItemAt(0).coerceToText(this); return cs == null ? null : extractLink(cs.toString());
        } catch (Throwable t) { return null; }
    }
    /** Reads the clipboard (needs window focus on API 29+) and offers an Add banner for a magnet or .torrent link not yet in the list. */
    void checkClipboard() {
        if (!resumed || clipBanner == null) return;
        String l = readClipLink(); clipLink = l;
        if (l == null || l.equals(uip.getString("clipDismissed", "")) || inList(hashOf(l))) { clipBanner.setVisibility(View.GONE); updateEmptyPaste(); return; }
        tvClip.setText(l.toLowerCase(Locale.US).startsWith("magnet:") ? "Add copied magnet?" : "Add copied link?"); tvClipSub.setText(nameOf(l)); tvClipSub.setVisibility(View.VISIBLE);
        if (clipBanner.getVisibility() != View.VISIBLE) { clipBanner.setVisibility(View.VISIBLE); clipBanner.setAlpha(0f); clipBanner.animate().alpha(1f).setDuration(160).start(); }
        updateEmptyPaste();
    }
    void dismissClip() { if (clipLink != null) uip.edit().putString("clipDismissed", clipLink).apply(); clipBanner.setVisibility(View.GONE); }
    void addClipboard() {
        final String l = clipLink; if (l == null) return;
        uip.edit().putString("clipDismissed", l).apply(); clipBanner.setVisibility(View.GONE);
        HomeAddSheet.open(this, l, null);
    }
    void updateEmptyPaste() { if (btnPaste != null) btnPaste.setText(clipLink != null ? "Paste magnet from clipboard" : "Add magnet or link"); }
    void emptyPaste() {
        String l = readClipLink();
        if (l != null) showAdd(l); else showAdd("");
    }

    // ------------------------------------------------------------------ list refresh
    static String cap(String s) { return s.length() == 0 ? s : s.charAt(0) + s.substring(1).toLowerCase(Locale.US); }
    /** The one tab (1..5) a torrent belongs to. Exclusive on purpose: the counts add up to ALL. */
    static int tabOf(JSONObject t) {
        String st = t.optString("state");
        if (st.equals("error")) return TAB_ERRORS;
        boolean full = st.equals("finished") || t.optDouble("progress", 0) >= 0.9999;
        if (st.equals("seeding")) return TAB_SEEDING;
        if (full) return TAB_DONE;   // a finished download never stays under ACTIVE (or PAUSED)
        if (st.equals("paused")) return TAB_PAUSED;
        return TAB_ACTIVE;
    }
    /** Single source of truth for the filter tabs. */
    boolean matches(JSONObject t) { return filter == TAB_ALL || tabOf(t) == filter; }
    private final Comparator<JSONObject> cmp = new Comparator<JSONObject>() {
        public int compare(JSONObject x, JSONObject y) {
            int r = 0;
            switch (sort) {
                case 1: r = x.optString("name").compareToIgnoreCase(y.optString("name")); break;
                case 2: r = Double.compare(y.optDouble("progress", 0), x.optDouble("progress", 0)); break;
                case 3: r = Double.compare(y.optDouble("dlRate", 0) + y.optDouble("ulRate", 0), x.optDouble("dlRate", 0) + x.optDouble("ulRate", 0)); break;
                case 4: r = Double.compare(y.optDouble("size", 0), x.optDouble("size", 0)); break;
                case 5: r = Double.compare(y.optDouble("ratio", 0), x.optDouble("ratio", 0)); break;
                default: r = Long.compare(y.optLong("addedTime", 0), x.optLong("addedTime", 0)); break;
            }
            return r != 0 ? r : y.optInt("id") - x.optInt("id");
        }
    };

    void refreshList() {
        JSONObject st = BittiService.stats; JSONArray ls = BittiService.list; boolean ready = BittiService.ready;
        applyPending(ls);
        // subtitle: compact speeds
        SpannableStringBuilder sb = new SpannableStringBuilder();
        if (ready && st != null) {
            int a = sb.length(); sb.append("↓ ").append(Fmt.speed(st.optDouble("dlRate"))); sb.setSpan(new ForegroundColorSpan(Theme.DL), a, sb.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            sb.append("   ");
            a = sb.length(); sb.append("↑ ").append(Fmt.speed(st.optDouble("ulRate"))); sb.setSpan(new ForegroundColorSpan(GRN), a, sb.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            if (currentTurtle()) { a = sb.length(); sb.append("   Turtle"); sb.setSpan(new ForegroundColorSpan(AMB), a, sb.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE); }
        } else sb.append(ready ? "" : "Starting…");
        tvSub.setText(sb);
        refreshPolicy();
        if (page != PAGE_LIST) return;
        // count every tab first (rows being removed with Undo are already gone), then fall back to ALL if the chosen tab emptied
        for (int i = 0; i < fcount.length; i++) fcount[i] = 0;
        int total = 0;
        if (ls != null) for (int i = 0; i < ls.length(); i++) {
            JSONObject t = ls.optJSONObject(i); if (t == null || removing.contains(t.optInt("id"))) continue;
            total++; fcount[0]++; fcount[tabOf(t)]++;
        }
        if (filter != TAB_ALL && fcount[filter] == 0) { filter = TAB_ALL; tabs.select(TAB_ALL, true); }
        shown.clear();
        if (ls != null) for (int i = 0; i < ls.length(); i++) {
            JSONObject t = ls.optJSONObject(i); if (t == null || removing.contains(t.optInt("id"))) continue;
            if (!matches(t)) continue;
            if (query.length() > 0 && !t.optString("name").toLowerCase(Locale.getDefault()).contains(query)) continue;
            shown.add(t);
        }
        Collections.sort(shown, cmp);
        tabs.setCounts(fcount);
        // selection can lose members that were removed
        if (selecting) { Set<Integer> alive = new HashSet<Integer>(); for (JSONObject t : shown) alive.add(t.optInt("id")); selected.retainAll(alive); if (selected.isEmpty()) exitSelection(); else tvSelCount.setText(selected.size() + " selected"); }
        boolean empty = ready && total == 0;
        lv.setVisibility(ready && total > 0 ? View.VISIBLE : View.GONE);
        tabs.setVisibility(ready && total > 0 ? View.VISIBLE : View.GONE); ((View) tabs.getParent()).setVisibility(tabs.getVisibility());
        emptyScroll.setVisibility(empty ? View.VISIBLE : View.GONE);
        updateFab();
        if (!ready) {
            if (engineWaitSince == 0) engineWaitSince = System.currentTimeMillis();
            engineView.setVisibility(View.VISIBLE);
            String s = BittiService.status; if (s == null) s = "";
            boolean slow = System.currentTimeMillis() - engineWaitSince > 15000, failed = s.startsWith("Engine");
            String log = BittiService.lastLog == null ? "" : BittiService.lastLog;
            tvEngine.setText(failed ? s : slow ? "The engine is taking too long" : s.startsWith("Starting") || s.length() == 0 ? "Starting the engine…" : s);
            tvEngineSub.setText(failed || slow ? "Restart it, or copy the log if it keeps failing." : "Hang on, this takes a few seconds.");
            boolean showLog = (failed || slow) && log.length() > 0;
            if (showLog) { String[] lines = log.trim().split("\n"); StringBuilder tail = new StringBuilder(); for (int i = Math.max(0, lines.length - 8); i < lines.length; i++) { if (tail.length() > 0) tail.append('\n'); tail.append(lines[i]); } tvEngineLog.setText(tail.toString()); }
            tvEngineLog.setVisibility(showLog ? View.VISIBLE : View.GONE);
            engineBtns.setVisibility(failed || slow ? View.VISIBLE : View.GONE);
            if (pulse != null && !pulse.isStarted() && resumed && !(failed || slow)) pulse.start();
            if ((failed || slow) && pulse != null) { pulse.cancel(); engineLogo.setAlpha(1f); }
        } else { engineWaitSince = 0; engineView.setVisibility(View.GONE); if (pulse != null) pulse.cancel(); }
        if (ready && total > 0 && shown.isEmpty()) {
            if (query.length() > 0) { tvNoMatch.setText("No torrents match “" + query + "”."); tvNoMatchLink.setText("Clear filter"); }
            else { tvNoMatch.setText(filter == TAB_ACTIVE ? "Nothing is downloading right now." : filter == TAB_SEEDING ? "Nothing is seeding right now." : filter == TAB_DONE ? "No completed downloads yet." : filter == TAB_PAUSED ? "Nothing is paused." : filter == TAB_ERRORS ? "No errors. Everything is running fine." : "Nothing here"); tvNoMatchLink.setText("Show all"); }
            noMatchBox.setVisibility(View.VISIBLE);
        } else noMatchBox.setVisibility(View.GONE);
        listAnim.run(new Runnable() { public void run() { adapter.notifyDataSetChanged(); } });
    }
    boolean currentTurtle() { return System.currentTimeMillis() < turtleHold ? turtleLocal : BittiService.effectiveTurtle(this); }
    void refreshNow() {
        bg(new Runnable() { public void run() {
            try { final JSONArray a = Rpc.array("torrents.list", null); BittiService.list = a; ui.post(new Runnable() { public void run() { refreshList(); } }); } catch (Throwable ignored) { }
        } });
    }

    private final RowView.Host rowHost = new RowView.Host() {
        public void onOpen(RowView r) { openDetails(r.id); }
        public void onToggle(RowView r) { toggleNow(r); }
        public void onMore(RowView r, float x, float y) { rowMenu(r.t, x, y); }
        public void onSelect(RowView r) { toggleSel(r.id); }
        public void onLongPress(RowView r) { enterSelection(r.id); }
        public void onHint(RowView r, String code) { hintAction(r.t, code); }
        /** RowView.SWIPE_RIGHT = pause or resume, RowView.SWIPE_LEFT = the Remove sheet (keep files = Undo, delete files = immediate) (also fired by the TalkBack Remove action). */
        public void onSwipe(RowView r, int dir) {
            if (r.t == null) return;
            if (dir == RowView.SWIPE_RIGHT) toggle(r.t);
            else if (dir == RowView.SWIPE_LEFT) { List<Integer> one = new ArrayList<Integer>(); one.add(r.id); confirmRemove(one); }
        }
    };
    final class TorrentAdapter extends BaseAdapter {
        public int getCount() { return shown.size(); }
        public Object getItem(int i) { return shown.get(i); }
        public long getItemId(int i) { return shown.get(i).optInt("id"); }
        public boolean hasStableIds() { return true; }
        public View getView(int i, View v, ViewGroup p) {
            RowView r = v instanceof RowView ? (RowView) v : new RowView(MainActivity.this, rowHost);
            JSONObject t = shown.get(i); r.bind(t, selecting, selected.contains(t.optInt("id"))); return r;
        }
    }

    // ------------------------------------------------------------------ torrent actions
    void openDetails(int id) { try { startActivity(new Intent(this, DetailsActivity.class).putExtra("id", id)); } catch (Throwable t) { toast("Could not open details"); } }
    static String nm(JSONObject t) { String n = t.optString("name"); return Fmt.shortName(n.length() > 0 ? n : t.optString("hash"), 34); }

    /** Runs one RPC off the UI thread, then refreshes and confirms with a snackbar. */
    void rpc(final String method, final int id, final String key, final Object val, final String okMsg) {
        bg(new Runnable() { public void run() {
            try { JSONObject p = Rpc.id(id); if (key != null) p.put(key, val); Rpc.call(method, p); if (okMsg != null) snack(okMsg); refreshNow(); }
            catch (Throwable e) { snackErr(errText(e)); }
        } });
    }
    /** Tap on a row's pause/play: the row flips on this very frame, the list and engine catch up afterwards. */
    void toggleNow(RowView r) {
        JSONObject t = r.t; if (t == null) return;
        int id = t.optInt("id"); String s = t.optString("state");
        boolean resume = s.equals("paused") || s.equals("error");
        try {
            pend.put(id, new Object[]{ resume ? "downloading" : "paused", android.os.SystemClock.uptimeMillis() + 4000, t });
            t.put("state", resume ? "downloading" : "paused"); t.put("dlRate", 0); t.put("ulRate", 0);
            r.rebind();
        } catch (Throwable ignored) { }
        ui.post(new Runnable() { public void run() { refreshList(); } });
        rpc(resume ? "torrents.resume" : "torrents.pause", id, null, null, null);
    }
    void toggle(JSONObject t) {
        int id = t.optInt("id"); String s = t.optString("state");
        boolean resume = s.equals("paused") || s.equals("error");
        UiHaptic.tap(root);
        optimistic(id, resume);
        rpc(resume ? "torrents.resume" : "torrents.pause", id, null, null, null);
    }
    private final java.util.HashMap<Integer, Object[]> pend = new java.util.HashMap<Integer, Object[]>();
    /** Keeps a just-tapped pause/resume on screen until the engine reports it (stale polls must not flip the row back). */
    private void applyPending(JSONArray ls) {
        if (pend.isEmpty() || ls == null) return;
        long now = android.os.SystemClock.uptimeMillis();
        java.util.HashSet<Integer> seen = new java.util.HashSet<Integer>();
        for (int i = 0; i < ls.length(); i++) {
            JSONObject t = ls.optJSONObject(i); if (t == null) continue;
            int id = t.optInt("id", -1);
            Object[] pd = pend.get(id); if (pd == null) continue;
            seen.add(id);
            if (t == pd[2]) { if (now > (Long) pd[1]) pend.remove(id); continue; } // our own edit, not an engine report yet
            boolean running = !t.optString("state").equals("paused");
            boolean wantRunning = !((String) pd[0]).equals("paused");
            if (running == wantRunning || now > (Long) pd[1]) pend.remove(id);
            else { try { t.put("state", pd[0]); t.put("dlRate", 0); t.put("ulRate", 0); pd[2] = t; } catch (Throwable ignored) { } }
        }
        pend.keySet().retainAll(seen);
    }
    /** Flips the row at once; the engine's next poll confirms or corrects it. */
    void optimistic(int id, boolean resume) {
        try {
            JSONObject live = BittiService.find(id);
            pend.put(id, new Object[]{ resume ? "downloading" : "paused", android.os.SystemClock.uptimeMillis() + 4000, live });
            if (live != null) { live.put("state", resume ? "downloading" : "paused"); live.put("dlRate", 0); live.put("ulRate", 0); refreshList(); }
        } catch (Throwable ignored) { }
    }
    /** Tap on the amber "why is this stuck" line under a row. */
    void hintAction(JSONObject t, String code) {
        int id = t.optInt("id");
        if ("reannounce".equals(code)) rpc("torrents.reannounce", id, null, null, "Asking trackers and DHT for peers again");
        else if ("recheck".equals(code)) rpc("torrents.recheck", id, null, null, "Rechecking  " + nm(t));
        else if ("allowMobile".equals(code)) { Prefs.setWifiOnly(this, false); BittiService.applyAsync(this); BittiService.kick(); snack("Wi-Fi only turned off. Downloads will continue on mobile data."); }
        else if ("checkVpn".equals(code)) snackErr("Reconnect your VPN and downloads will resume by themselves.");
    }
    void rowMenu(final JSONObject t, float x, float y) {
        final int id = t.optInt("id"); String s = t.optString("state");
        final boolean paused = s.equals("paused") || s.equals("error"), force = t.optBoolean("forceStart", false), seq = t.optBoolean("sequential", false);
        List<HomeMenu.Item> items = new ArrayList<HomeMenu.Item>();
        items.add(new HomeMenu.Item(1, paused ? Ui.PLAY : Ui.PAUSE, paused ? "Resume" : "Pause"));
        items.add(new HomeMenu.Item(2, Ui.RECHECK, "Force recheck"));
        items.add(new HomeMenu.Item(3, Ui.BOLT, force ? "Force start: turn off" : "Force start: turn on"));
        items.add(new HomeMenu.Item(4, Ui.SEQ, seq ? "Sequential: turn off" : "Sequential: turn on"));
        final boolean sup = t.optBoolean("superSeed", false);
        if (sup || t.optDouble("progress", 0) >= 1) items.add(new HomeMenu.Item(10, Ui.SHARE, sup ? "Super seeding: turn off" : "Super seeding: I have the only full copy"));
        items.add(new HomeMenu.Item(5, Ui.COPY, "Copy magnet"));
        items.add(new HomeMenu.Item(6, Ui.SHARE, "Share magnet"));
        items.add(new HomeMenu.Item(7, Ui.INFO, "Open details"));
        final boolean wifiOv = Prefs.wifiOverride(this).contains(rowKey(t));
        if (Prefs.wifiOnly(this)) items.add(new HomeMenu.Item(9, Ui.WIFI, wifiOv ? "Mobile data: turn off for this one" : "Allow on mobile data"));
        items.add(new HomeMenu.Item(8, Ui.TRASH, "Remove…").danger());
        HomeMenu.popup(this, root, x + dp(20), y - dp(10), items, new HomeMenu.Pick() { public void onPick(int w) {
            List<Integer> one = new ArrayList<Integer>(); one.add(id);
            switch (w) {
                case 1: toggle(t); break;
                case 2: rpc("torrents.recheck", id, null, null, "Rechecking  " + nm(t)); break;
                case 3: rpc("torrents.setForceStart", id, "on", !force, force ? "Force start off" : "Force start on  " + nm(t)); break;
                case 4: rpc("torrents.setSequential", id, "on", !seq, seq ? "Sequential off" : "Sequential on  " + nm(t)); break;
                case 10: rpc("torrents.setSuperSeed", id, "on", !sup, sup ? "Super seeding off" : "Super seeding on  " + nm(t)); break;
                case 5: magnet(id, false); break;
                case 6: magnet(id, true); break;
                case 7: openDetails(id); break;
                case 8: confirmRemove(one); break;
                case 9: { Set<String> ov = Prefs.wifiOverride(MainActivity.this); String k = rowKey(t); if (!ov.remove(k)) ov.add(k); Prefs.setWifiOverride(MainActivity.this, ov); snack(ov.contains(k) ? "This torrent may use mobile data" : "This torrent now waits for Wi-Fi"); break; }
                default: break;
            }
        } });
    }
    static String rowKey(JSONObject t) { String h = t.optString("hash"); return h.length() > 0 ? h : "id" + t.optInt("id"); }
    void magnet(final int id, final boolean share) {
        bg(new Runnable() { public void run() {
            try {
                final String m = String.valueOf(Rpc.call("torrents.magnet", Rpc.id(id)));
                ui.post(new Runnable() { public void run() {
                    if (share) { Intent i = new Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_TEXT, m); try { startActivity(Intent.createChooser(i, "Share magnet link")); } catch (Throwable e) { snackErr("Nothing to share with"); } }
                    else { ((ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE)).setPrimaryClip(ClipData.newPlainText("magnet", m)); snack("Magnet link copied"); }
                } });
            } catch (Throwable e) { snackErr(errText(e)); }
        } });
    }
    /** Name used in messages: the torrent's name for one, "N torrents" for several. */
    private String whatOf(List<Integer> ids) {
        if (ids.size() == 1) { JSONObject t = BittiService.find(ids.get(0)); return t == null ? "torrent" : Fmt.shortName(t.optString("name"), 30); }
        return ids.size() + " torrents";
    }
    /**
     * Optimistic removal (R4): the rows disappear at once, a snackbar offers Undo for 5 s, and torrents.remove is sent when it
     * expires, when another message needs the snackbar, or when the app goes to the background. Files are never deleted here.
     */
    void removeWithUndo(List<Integer> ids) {
        if (ids.isEmpty()) return;
        flushRemoval();
        undoIds.clear(); undoIds.addAll(ids); undoDeleteFiles = false; undoActive = true;
        removing.addAll(ids);
        UiHaptic.confirm(root);
        exitSelection(); refreshList();
        snack.showAction("Removed " + whatOf(ids), "Undo", new Runnable() { public void run() { undoRemoval(); } }, 5000);
        ui.removeCallbacks(commitRemoval); ui.postDelayed(commitRemoval, 5200);
    }
    private final Runnable commitRemoval = new Runnable() { public void run() { flushRemoval(); } };
    void undoRemoval() {
        ui.removeCallbacks(commitRemoval);
        removing.removeAll(undoIds); undoIds.clear(); undoActive = false;
        UiHaptic.tap(root); refreshList();
    }
    /** Sends the pending removal to the engine now (rows stay hidden until the engine confirms, then the list refreshes). */
    void flushRemoval() {
        ui.removeCallbacks(commitRemoval);
        if (!undoActive || undoIds.isEmpty()) { undoActive = false; return; }
        final List<Integer> ids = new ArrayList<Integer>(undoIds); undoIds.clear(); undoActive = false;
        if (snack != null && snack.actionVisible()) snack.dismiss();
        sendRemove(ids, false);
    }
    /** The one remove flow: a sheet with an "Also delete downloaded files" box and a warning. Files kept = 5 s undo; files deleted = immediate. */
    void confirmRemove(final List<Integer> ids) {
        if (ids.isEmpty()) return;
        flushRemoval();
        double bytes = 0;
        for (int id : ids) { JSONObject t = BittiService.find(id); if (t != null) bytes += t.optDouble("size", 0) * Math.min(1.0, t.optDouble("progress", 0)); }
        int[] ia = new int[ids.size()]; { int k = 0; for (int q : ids) ia[k++] = q; }
        RemoveSheet.show(this, ia, whatOf(ids), bytes > 0 ? Fmt.size(bytes) : null, new RemoveSheet.Done() { public void onConfirm(boolean files) {
            if (files) { removing.addAll(ids); exitSelection(); refreshList(); UiHaptic.confirm(root); sendRemove(ids, true); }
            else removeWithUndo(ids);
        } });
    }
    /** Background torrents.remove for each id; rows stay hidden while it runs and come back only if it failed. */
    private void sendRemove(final List<Integer> ids, final boolean files) {
        removing.addAll(ids);
        bg(new Runnable() { public void run() {
            int ok = 0; String err = null; final List<Integer> failed = new ArrayList<Integer>();
            for (int id : ids) { try { Rpc.call("torrents.remove", Rpc.id(id).put("deleteFiles", files)); ok++; } catch (Throwable e) { err = errText(e); failed.add(id); } }
            final String fe = err; final int fok = ok;
            ui.post(new Runnable() { public void run() {
                removing.removeAll(ids);
                if (fe != null) { snackErr(fok == 0 ? "Could not remove: " + fe : "Removed " + fok + ", some failed: " + fe); }
                else if (files) snack((fok == 1 ? "Removed 1 torrent" : "Removed " + fok + " torrents") + " and deleted files");
                refreshNow();
            } });
        } });
    }
    void bulk(final String method, final String verb) {
        final List<Integer> ids = new ArrayList<Integer>(selected); if (ids.isEmpty()) return;
        performHaptic();
        final boolean quiet = method.equals("torrents.pause") || method.equals("torrents.resume");
        if (quiet) { for (int id : ids) optimistic(id, method.equals("torrents.resume")); exitSelection(); }
        bg(new Runnable() { public void run() {
            int ok = 0; String err = null;
            for (int id : ids) { try { Rpc.call(method, Rpc.id(id)); ok++; } catch (Throwable e) { err = errText(e); } }
            if (ok == 0 && err != null) snackErr(err); else if (!quiet) snack(verb + " " + ok + (ok == 1 ? " torrent" : " torrents"));
            ui.post(new Runnable() { public void run() { exitSelection(); refreshNow(); } });
        } });
    }
    void performHaptic() { UiHaptic.tap(root); }

    // ------------------------------------------------------------------ selection
    void enterSelection(int id) {
        selecting = true; selected.clear(); selected.add(id);
        UiHaptic.gestureStart(root);
        appBar.setVisibility(View.GONE); selBar.setVisibility(View.VISIBLE); tvSelCount.setText("1 selected");
        showSelActions(true);
        adapter.notifyDataSetChanged(); updateBackCallback(); updateFab();
    }
    void toggleSel(int id) {
        if (!selected.remove(id)) selected.add(id);
        if (selected.isEmpty()) { exitSelection(); return; }
        tvSelCount.setText(selected.size() + " selected"); adapter.notifyDataSetChanged();
    }
    void exitSelection() {
        if (!selecting) return;
        selecting = false; selected.clear(); selBar.setVisibility(View.GONE); appBar.setVisibility(View.VISIBLE);
        showSelActions(false);
        adapter.notifyDataSetChanged(); updateBackCallback(); updateFab();
    }
    void selectAll() { for (JSONObject t : shown) selected.add(t.optInt("id")); tvSelCount.setText(selected.size() + " selected"); adapter.notifyDataSetChanged(); UiHaptic.tap(root); }
    /** Slides the bottom action bar in or out and keeps the snackbar above it. */
    private void showSelActions(boolean on) {
        selActions.animate().cancel();
        snackLp.bottomMargin = dp(16) + (on ? dp(60) : 0); snack.setLayoutParams(snackLp);
        if (on) {
            selActions.setVisibility(View.VISIBLE);
            long dur = UiMotion.dur(this, 240);
            if (dur > 0) { selActions.setTranslationY(dp(60)); selActions.animate().translationY(0).setInterpolator(UiMotion.EMPH_DECEL).setDuration(dur).start(); }
            else selActions.setTranslationY(0);
        } else {
            long dur = UiMotion.dur(this, 160);
            if (dur == 0) { selActions.setVisibility(View.GONE); return; }
            selActions.animate().translationY(dp(60)).setInterpolator(UiMotion.EMPH_ACCEL).setDuration(dur).withEndAction(new Runnable() { public void run() { if (!selecting) selActions.setVisibility(View.GONE); } }).start();
        }
    }
    void selMenu(View anchor) {
        List<HomeMenu.Item> items = new ArrayList<HomeMenu.Item>();
        items.add(new HomeMenu.Item(1, Ui.SELECT_ALL, "Select all"));
        int[] loc = new int[2]; anchor.getLocationInWindow(loc);
        HomeMenu.popup(this, root, loc[0] + anchor.getWidth(), loc[1] - dp(16) - dp(48) * items.size(), items, new HomeMenu.Pick() { public void onPick(int w) {
            if (w == 1) selectAll();
        } });
    }

    // ------------------------------------------------------------------ FAB (hidden while selecting, while the keyboard is up and on other pages; lifted above the snackbar)
    void updateFab() {
        if (fab == null) return;
        boolean want = !selecting && !imeVisible && page == PAGE_LIST && !HomeOnboard.visible();
        if (want == fabShown && (want ? fab.getVisibility() == View.VISIBLE : fab.getVisibility() != View.VISIBLE)) return;
        fabShown = want; fab.animate().cancel();
        long dur = UiMotion.dur(this, 200);
        if (want) {
            fab.setVisibility(View.VISIBLE);
            if (dur == 0) { fab.setAlpha(1f); fab.setScaleX(1f); fab.setScaleY(1f); return; }
            fab.setAlpha(0f); fab.setScaleX(0.8f); fab.setScaleY(0.8f);
            fab.animate().alpha(1f).scaleX(1f).scaleY(1f).setInterpolator(UiMotion.EMPH_DECEL).setDuration(dur).start();
        } else {
            if (dur == 0) { fab.setVisibility(View.GONE); return; }
            fab.animate().alpha(0f).scaleX(0.8f).scaleY(0.8f).setInterpolator(UiMotion.EMPH_ACCEL).setDuration(UiMotion.dur(this, 140)).withEndAction(new Runnable() { public void run() { if (!fabShown) fab.setVisibility(View.GONE); } }).start();
        }
    }
    /** HomeSnack reports its height: the FAB rises above it with an emphasised-decelerate slide (S12). */
    private void liftFab(int snackH) {
        if (fab == null) return;
        float ty = snackH <= 0 ? 0f : -(snackH + dp(8));
        fab.animate().translationY(ty).setInterpolator(UiMotion.EMPH_DECEL).setDuration(UiMotion.dur(this, 180)).start();
    }

    // ------------------------------------------------------------------ top bar menus
    void sortMenu(View anchor) {
        List<HomeMenu.Item> items = new ArrayList<HomeMenu.Item>();
        for (int i = 0; i < SORT_NAMES.length; i++) items.add(new HomeMenu.Item(i, -1, SORT_NAMES[i]).checked(i == sort));
        int[] loc = new int[2]; anchor.getLocationInWindow(loc);
        HomeMenu.popup(this, root, loc[0] + anchor.getWidth(), loc[1] + dp(8), items, new HomeMenu.Pick() { public void onPick(int w) { setSortMode(w); UiHaptic.tap(root); snack("Sorted by " + SORT_NAMES[w].toLowerCase(Locale.US)); } });
    }
    void overflowMenu(final View anchor) {
        List<HomeMenu.Item> items = new ArrayList<HomeMenu.Item>();
        items.add(new HomeMenu.Item(1, Ui.PLAY, "Resume all"));
        items.add(new HomeMenu.Item(2, Ui.PAUSE, "Pause all"));
        items.add(new HomeMenu.Item(3, Ui.TURTLE, currentTurtle() ? "Turtle mode: turn off" : "Turtle mode: turn on").checked(currentTurtle()));
        items.add(new HomeMenu.Item(4, Ui.QUEUE, "Modify queue"));
        items.add(new HomeMenu.Item(5, Ui.CHART, "Session status"));
        items.add(new HomeMenu.Item(6, Ui.GEAR, "Settings"));
        items.add(new HomeMenu.Item(7, Ui.GLOBE, "Search the web"));
        items.add(new HomeMenu.Item(9, Ui.SORT, "Sort: " + SORT_NAMES[sort]));
        items.add(new HomeMenu.Item(8, Ui.POWER, "Shutdown").danger());
        int[] loc = new int[2]; anchor.getLocationInWindow(loc);
        HomeMenu.popup(this, root, loc[0] + anchor.getWidth(), loc[1] + dp(8), items, new HomeMenu.Pick() { public void onPick(int w) {
            switch (w) {
                case 1: BittiService.resumeAll(MainActivity.this); snack("Resuming all torrents"); refreshLater(); break;
                case 2: BittiService.pauseAll(MainActivity.this); snack("Pausing all torrents"); refreshLater(); break;
                case 3: setTurtle(!currentTurtle()); break;
                case 4: show(PAGE_QUEUE); break;
                case 5: show(PAGE_SESSION); break;
                case 6: show(PAGE_SETTINGS); break;
                case 7: show(PAGE_SEARCH); break;
                case 8: confirmShutdown(); break;
                case 9: sortMenu(anchor); break;
                default: break;
            }
        } });
    }
    void refreshLater() { ui.postDelayed(new Runnable() { public void run() { refreshNow(); } }, 800); }
    void setTurtle(boolean on) {
        turtleLocal = on; turtleHold = System.currentTimeMillis() + 2500;
        Prefs.setTurtle(this, on);
        UiHaptic.toggle(root, on);
        snack(on ? "Turtle mode on: ↓ " + Prefs.turtleDl(this) + " KB/s, ↑ " + Prefs.turtleUl(this) + " KB/s" : "Turtle mode off");
        refreshList();
    }
    void confirmShutdown() {
        dlg().setTitle("Shut down BITTI?").setMessage("This stops the engine and all downloads until you open BITTI again.").setNegativeButton("Cancel", null)
            .setPositiveButton("Shut down", new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) { quitAll(); } }).show();
    }
    void quitAll() {
        startService(new Intent(this, BittiService.class).setAction(BittiService.ACTION_STOP));
        finishAndRemoveTask();
    }

    // ------------------------------------------------------------------ settings helpers (used by HomeSettings)
    void pushPrefs() { bg(new Runnable() { public void run() { try { BittiService.applyPrefsTo(MainActivity.this); } catch (Throwable ignored) { } } }); }
    void openAllFiles() {
        try { startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:" + getPackageName()))); }
        catch (Throwable t) { try { startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION)); } catch (Throwable t2) { toast("Open Settings > Apps > BITTI > Permissions"); } }
    }
    /** Explains why, then opens the system battery-optimisation list (no direct exemption request: that is policy-sensitive on Google Play). */
    void openBattery() {
        dlg().setTitle("Keep BITTI running in the background")
            .setMessage("Android may stop downloads when your screen is off. On the next screen, find BITTI and choose “Don’t optimise” (or “Unrestricted”) so downloads and seeding keep going.")
            .setNegativeButton("Not now", null)
            .setPositiveButton("Open settings", new DialogInterface.OnClickListener() { public void onClick(DialogInterface d, int w) {
                try { startActivity(new Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS)); }
                catch (Throwable t) { try { startActivity(new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.parse("package:" + getPackageName()))); } catch (Throwable t2) { toast("Open Settings > Battery"); } }
            } }).show();
    }

    // ------------------------------------------------------------------ add
    void addSheet() {
        List<HomeMenu.Item> items = new ArrayList<HomeMenu.Item>();
        items.add(new HomeMenu.Item(1, Ui.LINK, "Magnet or link"));
        items.add(new HomeMenu.Item(2, Ui.FILE, ".torrent file"));
        items.add(new HomeMenu.Item(3, Ui.GLOBE, "Search the web"));
        HomeMenu.sheet(this, "Add torrent", null, items, new HomeMenu.Pick() { public void onPick(int w) {
            if (w == 1) showAdd(clipLink != null ? clipLink : ""); else if (w == 2) pickTorrent(); else show(PAGE_SEARCH);
        } });
    }
    void pickTorrent() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT); i.addCategory(Intent.CATEGORY_OPENABLE); i.setType("*/*");
        i.putExtra(Intent.EXTRA_MIME_TYPES, new String[]{"application/x-bittorrent", "application/octet-stream", "*/*"}); i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        try { startActivityForResult(i, REQ_PICK); } catch (Throwable t) { toast("No file picker available"); }
    }
    /** 0 magnet, 1 web link, 2 bare info hash, 3 unrecognised. */
    static int kind(String l) {
        String low = l.toLowerCase(Locale.US);
        if (low.startsWith("magnet:?")) return low.contains("xt=urn:bt") ? 0 : 3;
        if (low.startsWith("http://") || low.startsWith("https://")) return l.indexOf(' ') < 0 ? 1 : 3;
        if (l.matches("[0-9a-fA-F]{40}") || l.matches("[A-Za-z2-7]{32}")) return 2;
        return 3;
    }
    /** Opens the add flow (the add sheet owned by WP-ADD). */
    void showAdd(String prefill) { HomeAddSheet.open(this, prefill == null ? "" : prefill, null); }
    /** The original text-box dialog. Kept as the fallback the add-sheet stub calls; the real add sheet does not use it. */
    void legacyAdd(String prefill) {
        LinearLayout box = vbox(); box.setPadding(dp(18), dp(8), dp(18), dp(0));
        final EditText et = field("Paste magnet links or .torrent web addresses, one per line", prefill, false);
        et.setSingleLine(false); et.setMinLines(3); et.setMaxLines(7); et.setGravity(Gravity.TOP); et.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_MULTI_LINE | InputType.TYPE_TEXT_VARIATION_URI);
        box.addView(et);
        final TextView hint = tv("", 12.5f, MUT, false); hint.setPadding(dp(2), dp(8), dp(2), dp(4)); box.addView(hint);
        LinearLayout acts = hbox();
        acts.addView(btn("Paste", SURF2, new View.OnClickListener() { public void onClick(View v) {
            try { ClipData cd = ((ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE)).getPrimaryClip();
                if (cd != null && cd.getItemCount() > 0) { CharSequence cs = cd.getItemAt(0).coerceToText(MainActivity.this); String cur = et.getText().toString(); et.setText(cur.length() == 0 ? cs : cur + "\n" + cs); et.setSelection(et.getText().length()); } } catch (Throwable ignored) { } } }), lp(-2, -2, 0, 0, 0, 8, 0));
        final android.widget.CheckBox paused = new android.widget.CheckBox(this); paused.setText("Add paused"); paused.setTextColor(MUT);
        acts.addView(btn("Choose file", SURF2, new View.OnClickListener() { public void onClick(View v) { pickPaused = paused.isChecked(); if (addDialog != null) addDialog.dismiss(); pickTorrent(); } }), lp(-2, -2, 0, 0, 0, 8, 0));
        acts.addView(paused);
        box.addView(acts, lp(-1, -2, 0, 0, 4, 0, 0));
        addDialog = dlg().setTitle("Add torrent").setView(box).setNegativeButton("Cancel", null).setPositiveButton("Add", new DialogInterface.OnClickListener() {
            public void onClick(DialogInterface d, int w) {
                final List<String> lines = new ArrayList<String>();
                for (String l : et.getText().toString().split("[\\r\\n]+")) { l = l.trim(); int k = l.length() == 0 ? 3 : kind(l); if (k == 2) l = "magnet:?xt=urn:btih:" + l; if (k != 3) lines.add(l); }
                final boolean pz = paused.isChecked(); if (lines.isEmpty()) return;
                bg(new Runnable() { public void run() {
                    int n = 0; for (String l : lines) if (addUri(l, pz)) n++;
                    if (n > 0) { snack(n == 1 ? "Added" + (pz ? " (paused)" : "") : n + " torrents added"); refreshNow(); }
                } });
            } }).create();
        final TextWatcher tw = new TextWatcher() {
            public void beforeTextChanged(CharSequence s, int a, int b, int c) { }
            public void onTextChanged(CharSequence s, int a, int b, int c) { }
            public void afterTextChanged(Editable e) {
                int m = 0, h = 0, hs = 0, bad = 0;
                for (String l : e.toString().split("[\\r\\n]+")) { l = l.trim(); if (l.length() == 0) continue; int k = kind(l); if (k == 0 || k == 2) m++; else if (k == 1) h++; else bad++; }
                int ok = m + h;
                StringBuilder sb = new StringBuilder();
                if (m > 0) sb.append(m).append(m == 1 ? " magnet link" : " magnet links"); if (h > 0) { if (sb.length() > 0) sb.append(", "); sb.append(h).append(h == 1 ? " web link" : " web links"); }
                if (ok > 0) sb.append(" ready"); if (bad > 0) { if (sb.length() > 0) sb.append(". "); sb.append(bad).append(bad == 1 ? " line is not a magnet or link" : " lines are not magnets or links"); }
                hint.setText(sb.length() == 0 ? "Paste a magnet link or a web address ending in .torrent." : sb.toString());
                hint.setTextColor(bad > 0 ? AMB : ok > 0 ? GRN : MUT);
                if (addDialog != null && addDialog.getButton(AlertDialog.BUTTON_POSITIVE) != null) addDialog.getButton(AlertDialog.BUTTON_POSITIVE).setEnabled(ok > 0);
            }
        };
        et.addTextChangedListener(tw);
        addDialog.show(); tw.afterTextChanged(et.getText());
    }
    boolean waitReady() { for (int i = 0; i < 60 && !Rpc.ready(); i++) { try { Thread.sleep(250); } catch (InterruptedException e) { return false; } } return Rpc.ready(); }
    private void afterAdd(Object r) {
        try {
            if (r instanceof JSONObject && uip.getBoolean("seqDefault", false)) { int id = ((JSONObject) r).optInt("id", -1); if (id >= 0) Rpc.call("torrents.setSequential", Rpc.id(id).put("on", true)); }
        } catch (Throwable ignored) { }
    }
    boolean addUri(String uri, boolean paused) {
        try {
            if (!waitReady()) { toast("The engine is still starting. Try again in a moment."); return false; }
            afterAdd(Rpc.call("torrents.add", new JSONObject().put("uri", uri).put("paused", paused), 60000)); return true;
        } catch (Throwable t) { toast("Could not add: " + errText(t)); return false; }
    }
    boolean addData(byte[] data, boolean paused) {
        try {
            if (!waitReady()) { toast("The engine is still starting. Try again in a moment."); return false; }
            afterAdd(Rpc.call("torrents.add", new JSONObject().put("torrentBase64", Base64.encodeToString(data, Base64.NO_WRAP)).put("paused", paused), 60000)); return true;
        } catch (Throwable t) { toast("Could not add: " + errText(t)); return false; }
    }
    static byte[] readAll(InputStream in) throws java.io.IOException { ByteArrayOutputStream bo = new ByteArrayOutputStream(); byte[] b = new byte[16384]; int n; while ((n = in.read(b)) > 0) { bo.write(b, 0, n); if (bo.size() > 12 << 20) break; } in.close(); return bo.toByteArray(); }

    void addFromUris(final List<Uri> us, final boolean paused) {
        bg(new Runnable() { public void run() {
            int n = 0;
            for (Uri u : us) { try { if (addData(readAll(getContentResolver().openInputStream(u)), paused)) n++; } catch (Throwable t) { snackErr("Could not read that file: " + errText(t)); } }
            if (n > 0) { snack(n == 1 ? "Added" : n + " torrents added"); refreshNow(); }
        } });
    }
    @Override protected void onActivityResult(int req, int res, Intent data) {
        super.onActivityResult(req, res, data);
        if (HomeBackup.onActivityResult(this, req, res, data)) return;   // request codes 21 (export) and 22 (import)
        if (req == REQ_PICK && res == RESULT_OK && data != null) {
            List<Uri> us = new ArrayList<Uri>();
            if (data.getClipData() != null) for (int i = 0; i < data.getClipData().getItemCount(); i++) us.add(data.getClipData().getItemAt(i).getUri());
            else if (data.getData() != null) us.add(data.getData());
            if (!us.isEmpty()) HomeAddSheet.open(this, null, us);
            pickPaused = false;
        }
    }
    void handleIntent(Intent i) {
        if (i == null) return;
        final String a = i.getAction(); final Uri u = i.getData();
        String open = i.getStringExtra("com.manojbhat.bitti.OPEN");
        if (open != null) {
            i.removeExtra("com.manojbhat.bitti.OPEN");
            final boolean add = open.equals("add"), search = open.equals("search");
            ui.post(new Runnable() { public void run() {
                if (add) showAdd(clipLink != null ? clipLink : "");
                else if (search) show(PAGE_SEARCH);
            } });
        }
        if (Intent.ACTION_VIEW.equals(a) && u != null) {
            String sch = u.getScheme();
            if ("http".equals(sch) || "https".equals(sch)) { final String s = u.toString(); ui.post(new Runnable() { public void run() { HomeAddSheet.open(MainActivity.this, s, null); } }); }
            else if ("magnet".equals(sch)) { final String s = u.toString(); ui.post(new Runnable() { public void run() { HomeAddSheet.open(MainActivity.this, s, null); } }); }
            else { final List<Uri> us = new ArrayList<Uri>(); us.add(u); ui.post(new Runnable() { public void run() { HomeAddSheet.open(MainActivity.this, null, us); } }); }
            i.setData(null); i.setAction(null);
        } else if (Intent.ACTION_SEND.equals(a)) {
            String t = i.getStringExtra(Intent.EXTRA_TEXT);
            Uri stream = null;
            try { stream = i.getParcelableExtra(Intent.EXTRA_STREAM); } catch (Throwable ignored) { }
            if (stream != null) { final List<Uri> us = new ArrayList<Uri>(); us.add(stream); ui.post(new Runnable() { public void run() { HomeAddSheet.open(MainActivity.this, null, us); } }); }
            else if (t != null) { int m = t.indexOf("magnet:?"); if (m >= 0) t = t.substring(m); final String fin = t.trim(); ui.post(new Runnable() { public void run() { HomeAddSheet.open(MainActivity.this, fin, null); } }); }
            i.setAction(null);
        }
    }

    // ------------------------------------------------------------------ web search
    void loadRecents() {
        recentRow.removeAllViews();
        String s = uip.getString("recents", ""); if (s.length() == 0) { ((View) recentRow.getParent()).setVisibility(View.GONE); return; }
        ((View) recentRow.getParent()).setVisibility(View.VISIBLE);
        for (final String q : s.split("\n")) {
            if (q.length() == 0) continue;
            TextView c = Ui.line(this, q, 13, TXT, false); c.setMaxWidth(dp(200)); c.setMinHeight(dp(36)); c.setGravity(Gravity.CENTER_VERTICAL); c.setPadding(dp(14), 0, dp(14), 0);
            c.setBackground(Ui.ripple(rounded(SURF2, 18), Theme.RIPPLE)); c.setClickable(true); c.setContentDescription("Search again: " + q);
            c.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { etSearch.setText(q); etSearch.setSelection(q.length()); doSearch(); } });
            recentRow.addView(c, lp(-2, -2, 0, 0, 0, 8, 0));
        }
        TextView clr = Ui.line(this, "Clear", 13, MUT, true); clr.setMinHeight(dp(36)); clr.setGravity(Gravity.CENTER_VERTICAL); clr.setPadding(dp(10), 0, dp(10), 0); clr.setClickable(true);
        clr.setOnClickListener(new View.OnClickListener() { public void onClick(View v) { uip.edit().remove("recents").apply(); loadRecents(); } });
        recentRow.addView(clr);
    }
    void rememberSearch(String q) {
        String s = uip.getString("recents", ""); StringBuilder sb = new StringBuilder(q); int n = 1;
        for (String o : s.split("\n")) { if (o.length() == 0 || o.equalsIgnoreCase(q) || n >= 8) continue; sb.append('\n').append(o); n++; }
        uip.edit().putString("recents", sb.toString()).apply(); loadRecents();
    }
    /** Distinct search states with the same art as the Home empty state. kind: HomeEmptyArt.SEARCH / OFFLINE / ERROR. action may be null. */
    void showSearchState(int kind, String title, String msg, String actionLabel, Runnable action) {
        ((LinearLayout) searchState).removeView(searchArt);
        searchArt = new HomeEmptyArt(this, kind, 0.72f); searchState.addView(searchArt, 0, lp(-2, -2, 0, 0, 0, 0, 4));
        tvSearchTitle.setText(title); tvSearchMsg.setText(msg);
        searchActionRun = action;
        if (actionLabel != null && action != null) { tvSearchAction.setText(actionLabel); tvSearchAction.setContentDescription(actionLabel); tvSearchAction.setVisibility(View.VISIBLE); }
        else tvSearchAction.setVisibility(View.GONE);
        searchState.setVisibility(View.VISIBLE);
    }
    boolean offline() {
        try {
            android.net.ConnectivityManager cm = (android.net.ConnectivityManager) getSystemService(Context.CONNECTIVITY_SERVICE);
            if (cm == null) return false;
            android.net.Network n = cm.getActiveNetwork(); if (n == null) return true;
            android.net.NetworkCapabilities nc = cm.getNetworkCapabilities(n);
            return nc == null || !nc.hasCapability(android.net.NetworkCapabilities.NET_CAPABILITY_INTERNET);
        } catch (Throwable t) { return false; }
    }
    void doSearch() {
        final String q = etSearch.getText().toString().trim().replace("\n", " "); if (q.length() == 0) return;
        hideKeyboard(etSearch); rememberSearch(q);
        final long seq = ++searchSeq;
        results.clear(); resAdapter.notifyDataSetChanged();
        searchState.setVisibility(View.GONE); shimmer.setVisibility(View.VISIBLE); tvSearchStatus.setText("Searching for “" + q + "”…");
        bg(new Runnable() { public void run() {
            try {
                if (!waitReady()) throw new Exception("The engine is still starting");
                final JSONObject r = Rpc.object("search", new JSONObject().put("query", q));
                final JSONArray a = r.optJSONArray("results"); final String err = r.optString("error", "").trim();
                ui.post(new Runnable() { public void run() {
                    if (seq != searchSeq) return;
                    shimmer.setVisibility(View.GONE); results.clear(); if (a != null) for (int i = 0; i < a.length(); i++) { JSONObject o = a.optJSONObject(i); if (o != null) results.add(o); }
                    resAdapter.notifyDataSetChanged(); lvRes.setSelection(0);
                    if (results.isEmpty()) {
                        tvSearchStatus.setText("");
                        if (offline()) showSearchState(HomeEmptyArt.OFFLINE, "You are offline", "Connect to Wi-Fi or mobile data, then search again.", "Try again", new Runnable() { public void run() { doSearch(); } });
                        else if (err.length() > 0) showSearchState(HomeEmptyArt.ERROR, "A provider had a problem", err, "Try again", new Runnable() { public void run() { doSearch(); } });
                        else showSearchState(HomeEmptyArt.SEARCH, "No results for “" + Fmt.shortName(q, 30) + "”", "Try different words, or a shorter name. The Internet Archive has free, legal downloads.", null, null);
                    }
                    else tvSearchStatus.setText(results.size() + (results.size() == 1 ? " result" : " results") + (err.length() > 0 ? "  ·  " + err : ""));
                } });
            } catch (final Throwable e) { ui.post(new Runnable() { public void run() {
                if (seq != searchSeq) return;
                shimmer.setVisibility(View.GONE); tvSearchStatus.setText("");
                if (offline()) showSearchState(HomeEmptyArt.OFFLINE, "You are offline", "Connect to Wi-Fi or mobile data, then search again.", "Try again", new Runnable() { public void run() { doSearch(); } });
                else showSearchState(HomeEmptyArt.ERROR, "Search failed", errText(e) + "\nCheck your connection and try again.", "Try again", new Runnable() { public void run() { doSearch(); } });
            } }); }
        } });
    }
    static String linkOf(JSONObject r) { String m = r.optString("magnet", ""); return m.length() > 0 ? m : r.optString("url", ""); }
    void addResult(final JSONObject r) {
        final String uri = linkOf(r);
        if (uri.length() == 0) { toast("This result has no download link"); return; }
        performHaptic();
        bg(new Runnable() { public void run() {
            if (addUri(uri, false)) { addedKeys.add(uri); snack("Added  " + Fmt.shortName(r.optString("title"), 34)); refreshNow(); ui.post(new Runnable() { public void run() { resAdapter.notifyDataSetChanged(); } }); }
        } });
    }
    final class ResultAdapter extends BaseAdapter {
        public int getCount() { return results.size(); }
        public Object getItem(int i) { return results.get(i); }
        public long getItemId(int i) { return i; }
        public View getView(int i, View v, ViewGroup p) {
            HomeResultView h = v instanceof HomeResultView ? (HomeResultView) v : new HomeResultView(MainActivity.this, new HomeResultView.OnAdd() { public void onAdd(JSONObject r) { addResult(r); } });
            JSONObject r = results.get(i); String l = linkOf(r);
            h.bind(r, l.length() > 0 && (addedKeys.contains(l) || inList(hashOf(l))), l.length() > 0); return h;
        }
    }
}
