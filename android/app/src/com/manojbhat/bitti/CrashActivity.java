// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.app.Activity;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.graphics.Color;
import android.graphics.Typeface;
import android.os.Bundle;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

/** Shows the saved crash report (runs in its own process, so it opens even when the main process is down). */
public final class CrashActivity extends Activity {
    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        String t = getIntent() == null ? null : getIntent().getStringExtra("txt");
        if (t == null) t = "No crash text.";
        final String txt = t;
        float d = getResources().getDisplayMetrics().density;
        LinearLayout root = new LinearLayout(this); root.setOrientation(LinearLayout.VERTICAL); root.setBackgroundColor(Color.BLACK);
        int p = (int) (16 * d); root.setPadding(p, (int) (40 * d), p, p);
        TextView h = new TextView(this); h.setText("BITTI stopped unexpectedly"); h.setTextColor(0xFFF2F4F8); h.setTextSize(20); h.setTypeface(Typeface.DEFAULT_BOLD); root.addView(h);
        TextView s = new TextView(this); s.setText("Copy it, or Share to send it to the developer. Addresses and file names are removed when you share."); s.setTextColor(0xFF9AA3B2); s.setTextSize(13); s.setPadding(0, (int) (6 * d), 0, (int) (10 * d)); root.addView(s);
        LinearLayout row = new LinearLayout(this); row.setOrientation(LinearLayout.HORIZONTAL);
        Button copy = new Button(this); copy.setText("Copy"); Button share = new Button(this); share.setText("Share"); Button again = new Button(this); again.setText("Reopen");
        row.addView(copy); row.addView(share); row.addView(again); root.addView(row);
        ScrollView sv = new ScrollView(this); TextView body = new TextView(this); body.setText(txt); body.setTextColor(0xFFFFB547); body.setTextSize(11); body.setTypeface(Typeface.MONOSPACE); body.setTextIsSelectable(true);
        sv.addView(body); root.addView(sv, new LinearLayout.LayoutParams(-1, 0, 1f));
        setContentView(root);
        copy.setOnClickListener(new View.OnClickListener() { public void onClick(View v) {
            ((ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE)).setPrimaryClip(ClipData.newPlainText("BITTI crash", txt)); Toast.makeText(CrashActivity.this, "Copied", Toast.LENGTH_SHORT).show(); } });
        share.setOnClickListener(new View.OnClickListener() { public void onClick(View v) {
            Intent i = new Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_TEXT, Report.body("crash", txt)); startActivity(Intent.createChooser(i, "Share crash report")); } });
        again.setOnClickListener(new View.OnClickListener() { public void onClick(View v) {
            Intent i = getPackageManager().getLaunchIntentForPackage(getPackageName()); if (i != null) startActivity(i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)); finish(); } });
    }
}
