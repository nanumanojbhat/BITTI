// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.provider.DocumentsContract;
import android.widget.Toast;

/** Invisible trampoline for the "Pause all / Resume all" launcher shortcut and the "Show folder" notification button: does the action and finishes at once. */
public class SvcActionActivity extends Activity {
    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        String a = getIntent() == null ? null : getIntent().getAction();
        if (BittiService.ACTION_PAUSE_ALL.equals(a)) BittiService.pauseAll(this);
        else if (BittiService.ACTION_RESUME_ALL.equals(a)) BittiService.resumeAll(this);
        else if (BittiService.ACTION_TURTLE.equals(a)) Prefs.setTurtle(this, !Prefs.turtle(this));
        else if (BittiService.ACTION_FOLDER.equals(a)) showFolder(getIntent().getStringExtra("path"));
        finish();
    }
    /** Same order as DetailsActivity: the folder itself, then the Downloads app, then at least say where it is. */
    private void showFolder(String path) {
        if (path == null || path.length() == 0) { Toast.makeText(this, "Save folder unknown", Toast.LENGTH_LONG).show(); return; }
        String rel = DetailsActivity.storageRel(path);
        if (rel != null) {
            try {
                startActivity(new Intent(Intent.ACTION_VIEW).setDataAndType(DocumentsContract.buildDocumentUri("com.android.externalstorage.documents", "primary:" + rel), DocumentsContract.Document.MIME_TYPE_DIR)
                        .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_ACTIVITY_NEW_TASK)); return;
            } catch (Throwable ignored) { }
            if (rel.startsWith("Download")) try { startActivity(new Intent("android.intent.action.VIEW_DOWNLOADS").addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)); return; } catch (Throwable ignored) { }
        }
        Toast.makeText(this, "Saved in " + path, Toast.LENGTH_LONG).show();
    }
}
