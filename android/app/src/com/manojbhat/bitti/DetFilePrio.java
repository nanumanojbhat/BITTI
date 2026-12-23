// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.app.AlertDialog;
import android.content.Context;
import android.content.DialogInterface;
import android.graphics.drawable.InsetDrawable;
import android.graphics.Typeface;
import android.view.Gravity;
import android.widget.TextView;
import java.util.Locale;

/**
 * Per-file download priority for the Files tab: three levels (Skip, Normal, High), the chip that shows and changes
 * them, the picker dialog, and the file-type glyph chooser.
 *
 * Engine mapping (read from engine_core.cpp, the same values the Windows app sends): 0 = skip, 1 = normal, 2 = high.
 * The engine stores any integer and picks pieces of the higher value first, so High is sent as 2. The RPC contract
 * only documents 0 and 1; if an engine ever answers 1 for a file that was set to 2, DetFilesPage calls markNoHigh()
 * and High disappears from the picker for the rest of the process.
 */
final class DetFilePrio {
    private DetFilePrio() { }

    static final int SKIP = 0, NORMAL = 1, HIGH = 2, MIXED = -1;
    /** Set when the engine proved it ignores a priority above 1. */
    private static volatile boolean noHigh;

    static boolean highSupported() { return !noHigh; }
    static void markNoHigh() { noHigh = true; }

    /** Engine priority -> UI level. */
    static int level(int enginePrio) { return enginePrio <= 0 ? SKIP : enginePrio >= 2 ? HIGH : NORMAL; }
    /** UI level -> engine priority. */
    static int engine(int level) { return level <= SKIP ? 0 : level >= HIGH ? 2 : 1; }

    static String label(int level) { return level == SKIP ? "Skip" : level == HIGH ? "High" : level == MIXED ? "Mixed" : "Normal"; }
    static String say(int level) { return level == SKIP ? "skipped" : level == HIGH ? "high priority" : level == MIXED ? "mixed priority" : "normal priority"; }

    interface Pick { void onPick(int level); }

    /** Dialog with the available levels. current is MIXED when a folder holds several levels. */
    static void choose(Context c, String title, int current, final Pick pick) {
        final boolean high = highSupported();
        final String[] items = high ? new String[]{"Skip (do not download)", "Normal", "High (download first)"} : new String[]{"Skip (do not download)", "Normal"};
        int checked = current == MIXED ? -1 : Math.min(items.length - 1, current);
        new AlertDialog.Builder(c, Theme.dialogTheme()).setTitle(title)
            .setSingleChoiceItems(items, checked, new DialogInterface.OnClickListener() {
                public void onClick(DialogInterface d, int which) { d.dismiss(); pick.onPick(which); }
            }).setNegativeButton("Cancel", null).show();
    }

    /** A 48 dp tall touch target that is drawn about 32 dp tall. Call style() to set its text and colours. */
    static TextView chip(Context c) {
        TextView t = new TextView(c);
        t.setTextSize(android.util.TypedValue.COMPLEX_UNIT_SP, 11); t.setTypeface(Typeface.DEFAULT_BOLD); t.setIncludeFontPadding(false);
        t.setGravity(Gravity.CENTER); t.setSingleLine(true);
        t.setMinHeight(DetUi.dp(c, 48)); t.setMinWidth(DetUi.dp(c, 58));
        t.setPadding(DetUi.dp(c, 10), 0, DetUi.dp(c, 10), 0);
        t.setClickable(true); t.setFocusable(true);
        DetUi.asButton(t);
        return t;
    }

    /** Colours and text of a priority chip for the given level (SKIP, NORMAL, HIGH or MIXED). */
    static void style(TextView t, int level) {
        Context c = t.getContext();
        int fill, text;
        if (level == HIGH) { fill = DetUi.alpha(MainActivity.ACC, 0x38); text = MainActivity.ACC; }
        else if (level == SKIP) { fill = MainActivity.SURF2; text = MainActivity.MUT; }
        else if (level == MIXED) { fill = DetUi.alpha(MainActivity.AMB, 0x30); text = MainActivity.AMB; }
        else { fill = MainActivity.SURF2; text = MainActivity.TXT; }
        t.setText(label(level)); t.setTextColor(text);
        t.setBackground(new InsetDrawable(DetUi.ripple(c, DetUi.rounded(c, fill, 10), 10), 0, DetUi.dp(c, 8), 0, DetUi.dp(c, 8)));
        t.setContentDescription("Priority: " + say(level) + ". Tap to change.");
    }

    /** Glyph for a file name: video, audio, archive, document, image or a plain page. */
    static int glyphFor(String path) {
        if (path == null) return DetGlyph.FILE;
        String s = path.toLowerCase(Locale.US);
        if (DetUi.isVideo(s)) return DetGlyph.FILE_VIDEO;
        if (DetUi.isAudio(s)) return DetGlyph.FILE_AUDIO;
        if (endsAny(s, ".zip", ".rar", ".7z", ".tar", ".gz", ".tgz", ".bz2", ".xz", ".iso", ".img", ".apk", ".zst")) return DetGlyph.FILE_ARCHIVE;
        if (endsAny(s, ".jpg", ".jpeg", ".png", ".gif", ".webp", ".bmp", ".heic", ".svg", ".tif", ".tiff")) return DetGlyph.FILE_IMAGE;
        if (endsAny(s, ".pdf", ".doc", ".docx", ".txt", ".epub", ".mobi", ".azw3", ".odt", ".rtf", ".xls", ".xlsx", ".csv", ".ppt", ".pptx", ".nfo", ".srt", ".sub", ".md")) return DetGlyph.FILE_DOC;
        return DetGlyph.FILE;
    }
    private static boolean endsAny(String s, String... ext) { for (String e : ext) if (s.endsWith(e)) return true; return false; }
}
