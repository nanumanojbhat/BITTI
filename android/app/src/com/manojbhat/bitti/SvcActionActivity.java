// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.app.Activity;
import android.os.Bundle;

/** Invisible trampoline for the dynamic "Pause all / Resume all" launcher shortcut: does the action and finishes at once. */
public class SvcActionActivity extends Activity {
    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        String a = getIntent() == null ? null : getIntent().getAction();
        if (BittiService.ACTION_PAUSE_ALL.equals(a)) BittiService.pauseAll(this);
        else if (BittiService.ACTION_RESUME_ALL.equals(a)) BittiService.resumeAll(this);
        else if (BittiService.ACTION_TURTLE.equals(a)) Prefs.setTurtle(this, !Prefs.turtle(this));
        finish();
    }
}
