// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Intent;
import android.graphics.drawable.Icon;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.service.quicksettings.Tile;
import android.service.quicksettings.TileService;
import org.json.JSONObject;

/** Quick Settings tile: tap toggles pause all / resume all; shows Active/Inactive and the current download speed. */
public class SvcTile extends TileService {
    private final Handler h = new Handler(Looper.getMainLooper());
    private boolean listening = false;
    private final Runnable tick = new Runnable() {
        public void run() {
            if (!listening) return;
            refresh();
            h.postDelayed(this, 1500);
        }
    };

    @Override public void onStartListening() { listening = true; refresh(); h.removeCallbacks(tick); h.postDelayed(tick, 1500); }
    @Override public void onStopListening() { listening = false; h.removeCallbacks(tick); }
    @Override public void onTileAdded() { refresh(); }

    @Override public void onClick() {
        Runnable r = new Runnable() { public void run() { toggle(); } };
        if (isLocked()) unlockAndRun(r); else r.run();
    }

    private void toggle() {
        if (!BittiService.running) {
            // start the engine (a tile tap is a user action, so a foreground service may be started from here)
            try { startForegroundService(new Intent(this, BittiService.class)); } catch (Throwable t) { BittiService.dlog(this, "tile start: " + t); }
        } else if (BittiService.anyRunning()) BittiService.pauseAll(this);
        else BittiService.resumeAll(this);
        h.postDelayed(new Runnable() { public void run() { refresh(); } }, 900);
    }

    /** {subtitle, "1" when the tile should look active}. Static so the service can compare it and only wake the tile on a change. No torrent names. */
    static String[] state() {
        boolean up = BittiService.running;
        boolean active = up && BittiService.anyRunning() && BittiService.policyReason.length() == 0;
        String sub;
        if (!up) sub = "Stopped";
        else if (BittiService.policyReason.length() > 0) sub = BittiService.policyReason;
        else if (!BittiService.ready) sub = "Starting";
        else if (active) {
            JSONObject st = BittiService.stats;
            sub = "↓ " + BittiService.speed(st == null ? 0 : st.optDouble("dlRate"));
        } else sub = BittiService.counts()[3] > 0 ? "Paused" : "Idle";
        return new String[] { sub, active ? "1" : "0" };
    }

    /** Asks the system to put the (active-tile) tile in the listening state for a moment so refresh() runs. Safe to call from any thread. */
    static void poke(android.content.Context c) {
        try { TileService.requestListeningState(c, new android.content.ComponentName(c, SvcTile.class)); } catch (Throwable ignored) { }
    }

    private void refresh() {
        Tile t = getQsTile();
        if (t == null) return;
        String[] st = state();
        boolean active = "1".equals(st[1]);
        t.setLabel("BITTI");
        t.setIcon(Icon.createWithResource(this, R.drawable.ic_stat));
        t.setState(active ? Tile.STATE_ACTIVE : Tile.STATE_INACTIVE);
        if (Build.VERSION.SDK_INT >= 29) t.setSubtitle(st[0]);
        t.updateTile();
    }
}
