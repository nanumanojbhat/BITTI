// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.RectF;
import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.animation.ValueAnimator;
import android.graphics.Shader;
import android.os.Bundle;
import android.os.SystemClock;
import android.text.Layout;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.text.TextUtils;
import android.view.HapticFeedbackConstants;
import android.view.ViewParent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.AbsListView;
import org.json.JSONObject;

/**
 * One torrent row, drawn by hand (no card boxes, thin divider): big round play/pause button with a progress ring, name (2 lines),
 * thin gradient progress bar, status line, metrics line, and a swarm line (seeds, leechers, ETA, badges).
 * Nothing is allocated in onDraw; text layouts and token arrays are rebuilt only in bind()/layout.
 */
final class RowView extends View {
    interface Host {
        void onOpen(RowView r);
        void onToggle(RowView r);
        void onMore(RowView r, float screenX, float screenY);
        void onSelect(RowView r);
        void onLongPress(RowView r);
        void onHint(RowView r, String code);
        /** dir = SWIPE_RIGHT (pause or resume, the host decides from r.t) or SWIPE_LEFT (remove, with undo). Also fired by the TalkBack "Remove" action (SWIPE_LEFT). */
        void onSwipe(RowView r, int dir);
    }
    static final int SWIPE_RIGHT = 1, SWIPE_LEFT = -1;
    static final int ACT_TOGGLE = 0x00BB0001, ACT_MORE = 0x00BB0002, ACT_REMOVE = 0x00BB0003;

    JSONObject t;
    int id = -1;
    private final Host host;
    private boolean selecting, selected;

    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG), stroke = new Paint(Paint.ANTI_ALIAS_FLAG), shim = new Paint(Paint.ANTI_ALIAS_FLAG), ico = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final TextPaint namePaint = new TextPaint(Paint.ANTI_ALIAS_FLAG), statePaint = new TextPaint(Paint.ANTI_ALIAS_FLAG),
            metPaint = new TextPaint(Paint.ANTI_ALIAS_FLAG), badgePaint = new TextPaint(Paint.ANTI_ALIAS_FLAG);
    private final RectF rf = new RectF(), arc = new RectF();
    private final Matrix mat = new Matrix();
    private final float d;
    private final float padX, btnR, gapX, barH, lineH, stateH, metH, badgeH, dotGap, minH;
    private final int slop;

    // data
    private String name = "", stLabel = "", stRest = "", state = "";
    private int col = MainActivity.MUT, glyph = Ui.PLAY, glyphCol = MainActivity.TXT;
    private float target, shownP, ringP;
    private long lastFrameNs;
    private int gradVer = -1;
    private String spoken = "";
    private boolean indeterminate, anim, errorLine, complete;
    // line 3 segments ("381 MB of 2.82 GB", "↓ 409 KB/s", "1h 51m left") and the percent shown right of the bar
    private static final int MAXS = 6;
    private final String[] sTxt = new String[MAXS]; private final int[] sCol = new int[MAXS]; private final boolean[] sBold = new boolean[MAXS];
    private int nSeg;
    private String pctText = "";
    private int barCol = MainActivity.ACC;
    private float pctW, barRowH;
    private String errText = "";
    private static final int MAXT = 16;
    private final String[] tTxt = new String[MAXT]; private final int[] tCol = new int[MAXT], tLine = new int[MAXT];
    private final boolean[] tBadge = new boolean[MAXT], tDot = new boolean[MAXT], tBreak = new boolean[MAXT];
    private final float[] tX = new float[MAXT], tW = new float[MAXT];
    private int nTok;

    // layout
    private StaticLayout nameLayout, hintLayout;
    private String hintTxt = "", hintCode = "none", map = "";
    private float hintTop, hintBottom;
    private final TextPaint hintPaint = new TextPaint(Paint.ANTI_ALIAS_FLAG);
    private boolean dirty = true;
    private int laidW = -1, totalH, flowLines;
    private float contentL, right, barY, barL, barR, stateBase, flowTop;
    private Shader gradBar, gradShim;
    private float shimW;

    // swipe (R4): swipeX is the content translation in px, positive = right
    private float swipeX, swipeLock;
    private boolean swipeOk, swiping, swipePast;
    private ValueAnimator swipeAnim;
    private final Runnable swipeReturn = new Runnable() { public void run() { if (swipeX != 0 && !swiping) animateSwipe(0, 220, null); } };

    // touch
    private int downRegion = -1; private float downX, downY; private boolean longFired, pressed;
    private final Runnable longRun = new Runnable() { public void run() {
        if ((downRegion == 0 || downRegion == 3) && pressed) { longFired = true; performHapticFeedback(HapticFeedbackConstants.LONG_PRESS); host.onLongPress(RowView.this); }
    } };

    RowView(Context c, Host h) {
        super(c);
        host = h; d = c.getResources().getDisplayMetrics().density; slop = ViewConfiguration.get(c).getScaledTouchSlop();
        namePaint.setTextSize(Ui.sp(c, 15)); namePaint.setFakeBoldText(true);
        statePaint.setTextSize(Ui.sp(c, 12.5f)); statePaint.setFakeBoldText(true);
        metPaint.setTextSize(Ui.sp(c, 11.5f));
        badgePaint.setTextSize(Ui.sp(c, 10)); badgePaint.setFakeBoldText(true);
        hintPaint.setTextSize(Ui.sp(c, 11.5f));
        applyColors();
        stroke.setStyle(Paint.Style.STROKE); stroke.setStrokeCap(Paint.Cap.ROUND);
        padX = 16 * d; btnR = 26 * d; gapX = 14 * d; barH = 7 * d; dotGap = 7 * d;
        lineH = h(metPaint) + 3 * d; stateH = h(statePaint) + 2 * d; badgeH = h(badgePaint) + 6 * d; metH = lineH;
        minH = 92 * d;
        setLayoutParams(new AbsListView.LayoutParams(AbsListView.LayoutParams.MATCH_PARENT, AbsListView.LayoutParams.WRAP_CONTENT));
        setClickable(true);
    }
    /** Palette is resolved at use (bind), never at class load, so a theme switch in the same process cannot leave stale colours. */
    private void applyColors() {
        namePaint.setColor(MainActivity.TXT); metPaint.setColor(MainActivity.MUT); hintPaint.setColor(MainActivity.AMB);
    }
    private static float h(TextPaint p) { Paint.FontMetrics m = p.getFontMetrics(); return m.descent - m.ascent; }
    private static float base(TextPaint p) { return -p.getFontMetrics().ascent; }

    static int colorFor(String s) {
        if ("downloading".equals(s)) return Theme.DL;
        if ("seeding".equals(s) || "finished".equals(s)) return MainActivity.GRN;
        if ("error".equals(s)) return MainActivity.RED;
        if ("checking".equals(s) || "metadata".equals(s)) return MainActivity.AMB;
        return MainActivity.MUT;   // paused, queued: grey (the words say which)
    }

    // ------------------------------------------------------------------ binding
    void bind(JSONObject o, boolean selecting, boolean selected) {
        boolean sameId = o.optInt("id", -2) == id;
        if (!sameId) cancelSwipe();
        applyColors();
        t = o; id = o.optInt("id", -2); this.selecting = selecting; this.selected = selected;
        String nm = o.optString("name", "");
        if (nm.length() == 0) nm = o.optString("hash", "(unnamed)");
        if (!nm.equals(name)) { name = nm; nameLayout = null; }
        state = o.optString("state");
        col = colorFor(state);
        boolean paused = state.equals("paused") || state.equals("error");
        glyph = paused ? Ui.PLAY : Ui.PAUSE;
        glyphCol = state.equals("paused") ? MainActivity.TXT : col;
        double p = o.optDouble("progress", 0);
        if (state.equals("checking")) p = o.optDouble("checkProgress", p);
        if (state.equals("seeding") || state.equals("finished")) p = 1;
        if (Double.isNaN(p) || p < 0) p = 0; if (p > 1) p = 1;
        map = o.optString("map", ""); complete = !state.equals("error") && !state.equals("checking") && !state.equals("metadata") && (state.equals("seeding") || state.equals("finished") || o.optDouble("progress", 0) >= 0.9999);
        if (complete) p = 1;
        barCol = complete ? MainActivity.GRN : col;
        target = (float) p;
        if (!sameId) shownP = target;
        indeterminate = state.equals("metadata") || (!o.optBoolean("hasMeta", true) && !state.equals("paused"));
        buildText(o, p);
        String[] ex; try { ex = BittiService.explain(o); } catch (Throwable x) { ex = new String[]{"", "none"}; }
        String ht = ex == null || ex.length < 2 || ex[0] == null ? "" : ex[0], hc = ex == null || ex.length < 2 || ex[1] == null ? "none" : ex[1];
        if (ht.length() == 0) { String npr = o.optString("noPeersText", ""); if (npr.length() > 0 && !npr.equals("null") && !complete && !state.equals("paused")) { ht = npr; hc = "none"; } }
        int real = o.optInt("reality", 0), nobody = o.optInt("missNobody", 0); String wait = o.optString("waitWhy", "");
        if (wait.length() > 0) { ht = wait; hc = "none"; }
        else if (real >= 3 && state.equals("paused")) { ht = "Stopped: " + o.optString("realityText"); hc = "none"; }
        else if (state.equals("downloading") && nobody > 0 && o.optDouble("reach", -1) >= 0) { ht = String.format(java.util.Locale.US, "Can reach %.1f%%. %d %s with nobody here", Math.floor(o.optDouble("reach") * 1000) / 10, nobody, nobody == 1 ? "piece is" : "pieces are"); hc = "none"; }
        else if (real == 2 && ht.length() == 0) { ht = o.optString("realityText"); hc = "none"; }
        if (errorLine && hc.equals("none")) ht = "";   // the red line already carries the reason
        hintPaint.setColor(state.equals("error") || real >= 3 && state.equals("paused") ? MainActivity.RED : complete || state.equals("queued") && wait.length() == 0 || state.equals("checking") ? MainActivity.MUT : MainActivity.AMB);
        if (!ht.equals(hintTxt) || !hc.equals(hintCode)) { hintTxt = ht; hintCode = hc; hintLayout = null; hintPaint.setUnderlineText(!hc.equals("none")); }
        String sp = buildSpoken(o, p);
        if (!sp.equals(spoken)) { spoken = sp; setContentDescription(sp); }
        dirty = true;
        if (laidW > 0) { int oh = totalH; layoutFor(laidW); if (totalH != oh) requestLayout(); }
        anim = true; invalidate();
    }

    /** Re-draws this row from its (just modified) JSON at once, without waiting for the list to refresh. */
    void rebind() { if (t != null) bind(t, selecting, selected); }

    private void tok(String s, int color, boolean badge, boolean dot, boolean brk) {
        if (nTok >= MAXT) return;
        tTxt[nTok] = s; tCol[nTok] = color; tBadge[nTok] = badge; tDot[nTok] = dot; tBreak[nTok] = brk; nTok++;
    }

    private void seg(String s, int color, boolean bold) {
        if (nSeg >= MAXS) return;
        sTxt[nSeg] = s; sCol[nSeg] = color; sBold[nSeg] = bold; nSeg++;
    }

    private void buildText(JSONObject o, double p) {
        double size = o.optDouble("size", 0), done = o.optDouble("downloaded", 0), dl = o.optDouble("dlRate", 0), ul = o.optDouble("ulRate", 0);
        String err = o.optString("error", "");
        errorLine = state.equals("error") && err.length() > 0; errText = errorLine ? err : "";
        stLabel = Fmt.state(state);
        pctText = state.equals("metadata") ? "" : Fmt.pct(p);
        boolean seeding = state.equals("seeding"), down = state.equals("downloading"), paused = state.equals("paused");
        String sizeOf = size > 0 ? Fmt.sizeCompact(Math.min(done, size)) + " of " + Fmt.sizeCompact(size) : "";
        nSeg = 0;
        if (state.equals("error")) {
            seg("Error", MainActivity.RED, true);
            if (errorLine) seg(err, MainActivity.RED, false); else if (sizeOf.length() > 0) seg(sizeOf, MainActivity.MUT, false);
        } else if (complete) {
            String w = seeding ? "Seeding" : paused ? "Seeding paused" : "Completed";
            seg(w, MainActivity.GRN, true);
            if (size > 0) seg(Fmt.sizeCompact(size), MainActivity.MUT, false);
            if (seeding && ul > 0) seg("↑ " + Fmt.speed(ul), MainActivity.GRN, false);
        } else if (state.equals("metadata")) {
            seg("Fetching metadata", MainActivity.AMB, true);
        } else if (state.equals("checking")) {
            seg("Checking files", MainActivity.AMB, true);
            if (sizeOf.length() > 0) seg(sizeOf, MainActivity.MUT, false);
        } else if (state.equals("queued")) {
            int qp = o.optInt("queuePos", -1);
            seg(qp >= 0 ? "Queued #" + (qp + 1) : "Queued", MainActivity.MUT, true);
            if (sizeOf.length() > 0) seg(sizeOf, MainActivity.MUT, false);
        } else if (paused) {
            seg("Paused", MainActivity.MUT, true);
            if (sizeOf.length() > 0) seg(sizeOf, MainActivity.MUT, false);
        } else {
            if (sizeOf.length() > 0) seg(sizeOf, MainActivity.TXT, false);
            if (down) {
                seg("↓ " + Fmt.speed(dl), dl > 0 ? Theme.DL : MainActivity.MUT, false);
                if (dl > 0) { String e = Fmt.eta((long) o.optDouble("eta", -1)); if (e.length() > 0) seg(e + " left", MainActivity.MUT, false); }
            } else if (ul > 0) seg("↑ " + Fmt.speed(ul), MainActivity.GRN, false);
        }
        // line 4: plain-word swarm counts, then ratio (seeding only) and badges
        nTok = 0;
        boolean live = !paused && !state.equals("queued") && !state.equals("error");
        int seeds = Math.max(0, o.optInt("seeds", 0)), peers = Math.max(0, o.optInt("peers", 0));
        int others = Math.max(0, peers - seeds);
        if (live) tok(Fmt.plural(seeds, "seed") + " · " + Fmt.plural(others, "peer") + (down && o.optDouble("reach", -1) >= 1 ? " · can finish" : ""), MainActivity.MUT, false, false, false);
        if (seeding) tok("Ratio " + Fmt.ratio(o.optDouble("ratio", 0)), MainActivity.MUT, false, nTok > 0, false);
        if (o.optBoolean("forceStart", false)) tok("Force", MainActivity.AMB, true, false, false);
        if (o.optBoolean("sequential", false)) tok("Seq", Theme.DL, true, false, false);
        if (o.optBoolean("superNow", false)) tok("Super", Theme.DL, true, false, false);
        if (o.optBoolean("moving", false)) tok("Moving", MainActivity.AMB, true, false, false);
    }

    /** "Ubuntu, downloading, 45 percent, 3.2 megabytes per second, 5 seeds, 12 minutes left" built from the same values as buildText. */
    private String buildSpoken(JSONObject o, double p) {
        StringBuilder b = new StringBuilder(name);
        b.append(", ").append(complete && state.equals("paused") ? "seeding paused" : complete && !state.equals("seeding") ? "completed" : Fmt.sayState(state));
        boolean down = state.equals("downloading") || state.equals("metadata");
        if (state.equals("queued")) { int qp = o.optInt("queuePos", -1); if (qp >= 0) b.append(", number ").append(qp + 1).append(" in queue"); }
        else if (!state.equals("metadata")) b.append(", ").append(Fmt.sayPct(p));
        if (errorLine) b.append(": ").append(errText);
        double dl = o.optDouble("dlRate", 0), ul = o.optDouble("ulRate", 0);
        if (down && dl > 0) b.append(", ").append(Fmt.saySpeed(dl)).append(" down");
        if (ul > 0) b.append(", ").append(Fmt.saySpeed(ul)).append(" up");
        int seeds = Math.max(0, o.optInt("seeds", 0)), peers = Math.max(0, o.optInt("peers", 0));
        if (!state.equals("paused") && !state.equals("queued") && !state.equals("error")) {
            b.append(", ").append(Fmt.plural(seeds, "seed"));
            int lc = Math.max(0, peers - seeds); if (lc > 0) b.append(", ").append(Fmt.plural(lc, "peer"));
        }
        if (down && dl > 0) { String e = Fmt.sayEta((long) o.optDouble("eta", -1)); if (e.length() > 0) b.append(", ").append(e); }
        if (state.equals("seeding")) b.append(", ratio ").append(Fmt.ratio(o.optDouble("ratio", 0)));
        if (o.optBoolean("forceStart", false)) b.append(", force started");
        if (o.optBoolean("sequential", false)) b.append(", sequential");
        return b.toString();
    }

    // ------------------------------------------------------------------ layout
    private void layoutFor(int w) {
        laidW = w;
        contentL = padX + btnR * 2 + gapX; right = w - padX;
        float nameW = Math.max(40 * d, w - 40 * d - contentL);
        if (nameLayout == null || nameLayout.getWidth() != (int) nameW) {
            nameLayout = StaticLayout.Builder.obtain(name, 0, name.length(), namePaint, (int) nameW).setMaxLines(2).setEllipsize(TextUtils.TruncateAt.END)
                    .setAlignment(Layout.Alignment.ALIGN_NORMAL).build();
        }
        float y = 12 * d + nameLayout.getHeight() + 8 * d;
        pctW = Math.max(statePaint.measureText("100%"), statePaint.measureText("99.9%")) + 4 * d;
        barRowH = stateH;
        barL = contentL; barR = right - pctW - 8 * d; barY = y + (barRowH - barH) / 2f; y += barRowH + 3 * d;
        stateBase = y + base(statePaint); y += stateH + 1 * d;
        flowTop = y;
        // flow tokens
        float x = 0, avail = right - contentL; int line = 0; boolean lineStart = true;
        for (int i = 0; i < nTok; i++) {
            TextPaint tp = tBadge[i] ? badgePaint : metPaint;
            float tw = tp.measureText(tTxt[i]) + (tBadge[i] ? 12 * d : 0);
            if (tBreak[i] && i > 0) { line++; x = 0; lineStart = true; }
            float gap = lineStart ? 0 : (tDot[i] ? dotGap * 2 : 10 * d);
            if (!lineStart && x + gap + tw > avail) { line++; x = 0; lineStart = true; gap = 0; }
            tX[i] = x + gap; tW[i] = tw; tLine[i] = line; x += gap + tw; lineStart = false;
        }
        flowLines = nTok == 0 ? 0 : tLine[nTok - 1] + 1;
        y += flowLines * metH;   // line 4 (swarm counts) and badges
        if (hintTxt.length() > 0) {
            int hw = (int) Math.max(40 * d, right - contentL);
            if (hintLayout == null || hintLayout.getWidth() != hw) hintLayout = StaticLayout.Builder.obtain(hintTxt, 0, hintTxt.length(), hintPaint, hw).setMaxLines(2).setEllipsize(TextUtils.TruncateAt.END).build();
            hintTop = y + 3 * d; y = hintTop + hintLayout.getHeight() + 2 * d; hintBottom = y;
        } else { hintLayout = null; hintTop = hintBottom = 0; }
        totalH = (int) Math.max(minH, y + 12 * d) + 1;
        if (gradBar == null || barR - barL != lastBarW || gradVer != Theme.version()) {
            lastBarW = barR - barL; gradVer = Theme.version();
            gradBar = new LinearGradient(barL, 0, barR, 0, MainActivity.ACC, MainActivity.ACC2, Shader.TileMode.CLAMP);
            shimW = 90 * d;
            // the moving highlight sits on the accent fill, so it is white on every theme (intentionally not a surface token)
            gradShim = new LinearGradient(0, 0, shimW, 0, new int[]{0x00FFFFFF, 0x55FFFFFF, 0x00FFFFFF}, null, Shader.TileMode.CLAMP);
            shim.setShader(gradShim);
        }
        dirty = false;
    }
    private float lastBarW = -1;

    @Override protected void onMeasure(int wSpec, int hSpec) {
        int w = MeasureSpec.getSize(wSpec);
        layoutFor(w);
        setMeasuredDimension(w, totalH);
    }

    // ------------------------------------------------------------------ drawing
    @Override protected void onDraw(Canvas c) {
        if (t == null || laidW <= 0) return;
        float w = getWidth(), h = getHeight();
        boolean motion = UiMotion.enabled();
        if (swipeX != 0) drawSwipeStrip(c, w, h);
        c.save();
        if (swipeX != 0) c.translate(swipeX, 0);
        if (selected) { fill.setStyle(Paint.Style.FILL); fill.setColor(Ui.alpha(MainActivity.ACC, 0x24)); c.drawRect(0, 0, w, h, fill); }
        else if (pressed && downRegion == 0) { fill.setStyle(Paint.Style.FILL); fill.setColor(Ui.alpha(Theme.RIPPLE, 0x14)); c.drawRect(0, 0, w, h, fill); }
        anim = false;
        // ease the displayed progress, frame-rate independent: 1 - exp(-dt/90ms)
        long nowNs = System.nanoTime();
        float dtMs = lastFrameNs == 0 ? 16f : Math.max(1f, Math.min(100f, (nowNs - lastFrameNs) / 1000000f));
        lastFrameNs = nowNs;
        float diff = target - shownP;
        if (!motion) shownP = target;
        else if (Math.abs(diff) > 0.0008f) { shownP += diff * (1f - (float) Math.exp(-dtMs / 90f)); anim = true; } else shownP = target;

        // button
        float bcx = padX + btnR, bcy = (h - 1) / 2f;
        boolean btnPressed = pressed && downRegion == 1;
        fill.setStyle(Paint.Style.FILL);
        if (selecting) {
            if (selected) { fill.setColor(MainActivity.ACC); c.drawCircle(bcx, bcy, btnR - 3 * d, fill); Ui.icon(c, Ui.CHECK, bcx, bcy, 26 * d, Theme.ON_ACC, ico); }
            else { stroke.setStrokeWidth(2 * d); stroke.setColor(MainActivity.MUT); c.drawCircle(bcx, bcy, btnR - 4 * d, stroke); }
        } else {
            fill.setColor(Ui.alpha(col, btnPressed ? 0x55 : 0x2A)); c.drawCircle(bcx, bcy, btnR - 3 * d, fill);
            Ui.icon(c, glyph, bcx, bcy, 28 * d, glyphCol, ico);
        }
        // name
        c.save(); c.translate(contentL, 12 * d); nameLayout.draw(c); c.restore();
        if (!selecting) Ui.icon(c, Ui.MORE, w - 26 * d, 12 * d + 10 * d, 22 * d, MainActivity.MUT, ico);
        // progress bar
        fill.setStyle(Paint.Style.FILL); fill.setShader(null); fill.setColor(MainActivity.SURF2);
        rf.set(barL, barY, barR, barY + barH); if (map.length() == 0 || complete || indeterminate) c.drawRoundRect(rf, barH / 2, barH / 2, fill);
        boolean downloading = state.equals("downloading");
        if (indeterminate) {
            float segW = (barR - barL) * 0.3f, span = (barR - barL) + segW;
            float x0 = motion ? barL - segW + span * ((SystemClock.uptimeMillis() % 1400) / 1400f) : barL + (barR - barL - segW) / 2f;
            rf.set(Math.max(barL, x0), barY, Math.min(barR, x0 + segW), barY + barH);
            if (rf.right > rf.left) { fill.setColor(MainActivity.AMB); c.drawRoundRect(rf, barH / 2, barH / 2, fill); }
            anim = motion;
        } else if (map.length() > 0 && !complete) {
            rf.set(barL, barY, barR, barY + barH); PieceMap.draw(c, rf, map, barCol, state.equals("paused") || state.equals("queued"), d, fill);
        } else if (shownP > 0.001f) {
            rf.set(barL, barY, barL + (barR - barL) * shownP, barY + barH);
            fill.setColor(barCol);
            c.drawRoundRect(rf, barH / 2, barH / 2, fill); fill.setShader(null);
            if (motion && downloading && target < 1f && t.optDouble("dlRate", 0) > 0) {
                float span = (rf.width() + shimW), x0 = rf.left - shimW + span * ((SystemClock.uptimeMillis() % 1600) / 1600f);
                mat.setTranslate(x0, 0); gradShim.setLocalMatrix(mat); c.drawRoundRect(rf, barH / 2, barH / 2, shim); anim = true;
            }
        }
        // percent, right of the bar
        if (pctText.length() > 0) {
            statePaint.setFakeBoldText(false); statePaint.setColor(complete ? MainActivity.GRN : MainActivity.TXT); statePaint.setTextAlign(Paint.Align.RIGHT);
            c.drawText(pctText, right, barY + barH / 2f + (statePaint.descent() - statePaint.ascent()) / 2f - statePaint.descent(), statePaint);
            statePaint.setTextAlign(Paint.Align.LEFT); statePaint.setFakeBoldText(true);
        }
        // line 3: status words and numbers; a green tick leads completed rows
        float sx = contentL, sy0 = stateBase, sAvail = right - contentL;
        if (complete) { Ui.icon(c, Ui.CHECK, sx + 7 * d, sy0 - statePaint.getTextSize() * 0.35f, 16 * d, MainActivity.GRN, ico); sx += 18 * d; sAvail -= 18 * d; }
        float used = 0;
        for (int i = 0; i < nSeg; i++) {
            String sep = i == 0 ? "" : "  ·  ";
            statePaint.setFakeBoldText(sBold[i]);
            float sw = statePaint.measureText(sep), tw = statePaint.measureText(sTxt[i]);
            String txt = sTxt[i];
            if (used + sw + tw > sAvail) {
                if (i == 0 || sAvail - used - sw < 40 * d) break;
                txt = TextUtils.ellipsize(txt, statePaint, sAvail - used - sw, TextUtils.TruncateAt.END).toString(); tw = statePaint.measureText(txt);
            }
            if (sep.length() > 0) { statePaint.setFakeBoldText(false); statePaint.setColor(MainActivity.MUT); c.drawText(sep, sx + used, sy0, statePaint); statePaint.setFakeBoldText(sBold[i]); }
            statePaint.setColor(sCol[i]); c.drawText(txt, sx + used + sw, sy0, statePaint);
            used += sw + tw;
        }
        statePaint.setFakeBoldText(true);
        // metric tokens
        for (int i = 0; i < nTok; i++) {
            float ty = flowTop + tLine[i] * metH, x = contentL + tX[i];
            if (tBadge[i]) {
                rf.set(x, ty + 1.5f * d, x + tW[i], ty + 1.5f * d + badgeH);
                fill.setColor(Ui.alpha(tCol[i], 0x33)); c.drawRoundRect(rf, badgeH / 2, badgeH / 2, fill);
                badgePaint.setColor(tCol[i]); c.drawText(tTxt[i], x + 6 * d, rf.top + 3 * d + base(badgePaint), badgePaint);
            } else {
                if (tDot[i] && tX[i] > 0) { fill.setColor(MainActivity.MUT); c.drawCircle(x - dotGap, ty + metH / 2 - 1 * d, 1.5f * d, fill); }
                metPaint.setColor(tCol[i]); c.drawText(tTxt[i], x, ty + base(metPaint) + 1 * d, metPaint);
            }
        }
        if (hintLayout != null) { c.save(); c.translate(contentL, hintTop); hintLayout.draw(c); c.restore(); }
        // divider
        fill.setColor(Theme.HAIR); c.drawRect(padX, h - 1, w, h, fill);
        c.restore();
        if (anim) postInvalidateOnAnimation(); else lastFrameNs = 0;
    }

    /** Action strip revealed behind the sliding row: right = pause or resume, left = remove. Colours come from the palette. */
    private void drawSwipeStrip(Canvas c, float w, float h) {
        boolean right = swipeX > 0;
        float amt = Math.min(1f, Math.abs(swipeX) / swipeThreshold());
        boolean resume = state.equals("paused") || state.equals("error");
        int base = right ? (resume ? MainActivity.GRN : MainActivity.AMB) : MainActivity.RED;
        fill.setStyle(Paint.Style.FILL); fill.setShader(null);
        fill.setColor(Ui.alpha(base, swipePast ? 0xFF : 0x99 + (int) (0x40 * amt)));
        if (right) c.drawRect(0, 0, swipeX, h, fill); else c.drawRect(w + swipeX, 0, w, h, fill);
        float room = Math.abs(swipeX);
        if (room > 18 * d) {
            float cx = Math.min(padX + btnR, room / 2f), sz = (22 + 6 * amt) * d;
            Ui.icon(c, right ? (resume ? Ui.PLAY : Ui.PAUSE) : Ui.CLOSE, right ? cx : w - cx, (h - 1) / 2f, sz, Theme.ON_ACC, ico);
        }
    }
    private float swipeThreshold() { return Math.max(88 * d, getWidth() * 0.28f); }
    private void setSwipe(float x) {
        float lim = getWidth() * 0.8f;
        swipeX = Math.max(-lim, Math.min(lim, x));
        boolean past = Math.abs(swipeX) >= swipeThreshold();
        if (past != swipePast) { swipePast = past; UiHaptic.threshold(this); }
        invalidate();
    }
    private void animateSwipe(float to, long ms, final Runnable end) {
        if (swipeAnim != null) { swipeAnim.removeAllListeners(); swipeAnim.cancel(); }
        long dur = UiMotion.dur(getContext(), ms);
        if (dur == 0) { swipeX = to; swipePast = false; invalidate(); if (end != null) end.run(); return; }
        swipeAnim = ValueAnimator.ofFloat(swipeX, to); swipeAnim.setDuration(dur);
        swipeAnim.setInterpolator(to == 0 ? UiMotion.EMPH_DECEL : UiMotion.EMPH_ACCEL);
        swipeAnim.addUpdateListener(new ValueAnimator.AnimatorUpdateListener() { public void onAnimationUpdate(ValueAnimator a) { swipeX = (Float) a.getAnimatedValue(); invalidate(); } });
        swipeAnim.addListener(new AnimatorListenerAdapter() {
            boolean cancelled;
            @Override public void onAnimationCancel(Animator a) { cancelled = true; }
            @Override public void onAnimationEnd(Animator a) { if (swipeX == 0) swipePast = false; if (!cancelled && end != null) end.run(); }
        });
        swipeAnim.start();
    }
    private void cancelSwipe() {
        removeCallbacks(swipeReturn);
        if (swipeAnim != null) { swipeAnim.removeAllListeners(); swipeAnim.cancel(); swipeAnim = null; }
        swiping = false; swipePast = false; swipeX = 0;
    }
    /** True when x (view coordinates) starts inside the system back-gesture strip plus 8 dp (S13). */
    private boolean inGestureZone(float x) {
        int[] loc = new int[2]; getLocationInWindow(loc);
        float sx = loc[0] + x, sw = getRootView().getWidth(), pad = 8 * d;
        return (UiInsets.gestureLeft > 0 && sx < UiInsets.gestureLeft + pad) || (UiInsets.gestureRight > 0 && sx > sw - UiInsets.gestureRight - pad);
    }

    // ------------------------------------------------------------------ touch
    private int region(float x, float y) {
        if (selecting) return 0;
        float bcx = padX + btnR, bcy = (getHeight() - 1) / 2f, r = btnR + 8 * d;
        if (Math.abs(x - bcx) <= r && Math.abs(y - bcy) <= r) return 1;
        if (x >= getWidth() - 52 * d && y <= 52 * d) return 2;
        if (hintLayout != null && x >= contentL - 8 * d && y >= hintTop - 8 * d && y <= hintBottom + 8 * d) return 3;
        return 0;
    }
    @Override public boolean onTouchEvent(MotionEvent e) {
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                downX = e.getX(); downY = e.getY(); downRegion = region(downX, downY); longFired = false; pressed = true; invalidate();
                removeCallbacks(swipeReturn);
                swipeOk = !selecting && (downRegion == 0 || downRegion == 3) && !inGestureZone(downX);
                if (swipeX != 0 && !swiping) cancelSwipe();
                if (downRegion == 0 || downRegion == 3) postDelayed(longRun, ViewConfiguration.getLongPressTimeout());
                return true;
            case MotionEvent.ACTION_MOVE: {
                float dx = e.getX() - downX, dy = e.getY() - downY;
                if (swiping) { setSwipe(dx - swipeLock); return true; }
                // lock to a horizontal swipe only after 2x slop and clearly more horizontal than vertical; otherwise the ListView keeps the gesture
                if (swipeOk && Math.abs(dx) > 2 * slop && Math.abs(dx) > 1.5f * Math.abs(dy)) {
                    swiping = true; swipeLock = Math.signum(dx) * 2 * slop; pressed = false; removeCallbacks(longRun);
                    ViewParent par = getParent(); if (par != null) par.requestDisallowInterceptTouchEvent(true);
                    UiHaptic.gestureStart(this); setSwipe(dx - swipeLock); return true;
                }
                if (pressed && (Math.abs(dx) > slop || Math.abs(dy) > slop)) { pressed = false; removeCallbacks(longRun); invalidate(); }
                return true; }
            case MotionEvent.ACTION_UP: {
                if (swiping) { swiping = false; finishSwipe(); return true; }
                boolean fire = pressed && !longFired; pressed = false; removeCallbacks(longRun); invalidate();
                if (fire) {
                    if (selecting) host.onSelect(this);
                    else if (downRegion == 1) { performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK); host.onToggle(this); }
                    else if (downRegion == 2) fireMore();
                    else if (downRegion == 3 && !hintCode.equals("none")) { performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK); host.onHint(this, hintCode); }
                    else performClick();
                }
                return true; }
            case MotionEvent.ACTION_CANCEL:
                pressed = false; removeCallbacks(longRun);
                if (swiping) { swiping = false; UiHaptic.gestureEnd(this); animateSwipe(0, 200, null); }
                invalidate(); return true;
            default: return super.onTouchEvent(e);
        }
    }
    private void finishSwipe() {
        pressed = false; removeCallbacks(longRun);
        if (swipePast && swipeX > 0) {
            UiHaptic.confirm(this); host.onSwipe(this, SWIPE_RIGHT); animateSwipe(0, 220, null);
        } else if (swipePast && swipeX < 0) {
            UiHaptic.confirm(this);
            animateSwipe(-getWidth(), 150, new Runnable() { public void run() {
                host.onSwipe(RowView.this, SWIPE_LEFT);
                postDelayed(swipeReturn, 700); // the host removes the row; if it does not (dialog, error) the row comes back
            } });
        } else { UiHaptic.gestureEnd(this); animateSwipe(0, 200, null); }
    }
    private void fireMore() {
        int[] loc = new int[2]; getLocationInWindow(loc);
        host.onMore(this, loc[0] + getWidth() - 26 * d, loc[1] + 22 * d);
    }
    @Override public boolean performClick() { super.performClick(); if (selecting) host.onSelect(this); else host.onOpen(this); return true; }
    @Override protected void onDetachedFromWindow() { removeCallbacks(longRun); removeCallbacks(swipeReturn); super.onDetachedFromWindow(); }

    @Override public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo info) {
        super.onInitializeAccessibilityNodeInfo(info);
        if (selecting) {
            info.setCheckable(true); info.setChecked(selected);
            info.addAction(new AccessibilityNodeInfo.AccessibilityAction(AccessibilityNodeInfo.ACTION_CLICK, selected ? "Deselect" : "Select"));
            return;
        }
        info.addAction(new AccessibilityNodeInfo.AccessibilityAction(AccessibilityNodeInfo.ACTION_CLICK, "Open details"));
        info.setLongClickable(true);
        info.addAction(new AccessibilityNodeInfo.AccessibilityAction(AccessibilityNodeInfo.ACTION_LONG_CLICK, "Select"));
        info.addAction(new AccessibilityNodeInfo.AccessibilityAction(ACT_TOGGLE, glyph == Ui.PAUSE ? "Pause" : "Resume"));
        info.addAction(new AccessibilityNodeInfo.AccessibilityAction(ACT_REMOVE, "Remove"));
        info.addAction(new AccessibilityNodeInfo.AccessibilityAction(ACT_MORE, "More actions"));
    }
    @Override public boolean performAccessibilityAction(int action, Bundle args) {
        if (action == ACT_TOGGLE) { host.onToggle(this); return true; }
        if (action == ACT_REMOVE) { host.onSwipe(this, SWIPE_LEFT); return true; }
        if (action == ACT_MORE) { fireMore(); return true; }
        if (action == AccessibilityNodeInfo.ACTION_LONG_CLICK && !selecting) { host.onLongPress(this); return true; }
        return super.performAccessibilityAction(action, args);
    }
}
