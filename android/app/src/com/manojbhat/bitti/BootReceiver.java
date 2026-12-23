// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;

/** Restores the engine (and with it the saved queue) after a reboot, only when "Start after restart" is on (default off). */
public final class BootReceiver extends BroadcastReceiver {
    @Override public void onReceive(Context c, Intent i) {
        String a = i == null ? null : i.getAction();
        if (Intent.ACTION_MY_PACKAGE_REPLACED.equals(a)) { // after an update: carry on if there was unfinished work
            if (Prefs.p(c).getBoolean("wasRunning", false)) try { c.startForegroundService(new Intent(c, BittiService.class)); } catch (Throwable ignored) { }
            return;
        }
        if (!Intent.ACTION_BOOT_COMPLETED.equals(a) && !"android.intent.action.QUICKBOOT_POWERON".equals(a)) return;
        if (!Prefs.autostart(c)) return;
        try { c.startForegroundService(new Intent(c, BittiService.class)); } catch (Throwable ignored) { /* the system may refuse; the next app open starts the engine */ }
    }
}
