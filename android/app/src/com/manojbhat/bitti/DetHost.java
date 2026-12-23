// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.content.Context;
import android.view.View;
import org.json.JSONObject;

/** What the details pages need from DetailsActivity. */
interface DetHost {
    int torrentId();
    Context ctx();
    boolean alive();
    void bg(Runnable r);
    void ui(Runnable r);
    void snack(String msg, boolean error);
    void haptic(View v, boolean on);
    void copy(String label, String text, String confirm);
    /** Runs an RPC off the UI thread, shows okMsg (or the error) in the bottom bar, then refreshes the snapshot. */
    void rpc(String method, JSONObject params, String okMsg);
    void stream(int fileIndex, String path);
    void copyMagnet();
    void shareMagnet();
    void openFolder();
    /** Opens a finished file (path relative to the save folder) in another app; falls back to showing its folder. */
    void openFile(String relPath);
    /** Latest torrents.list item for this torrent, or null before the first snapshot. UI thread only. */
    JSONObject snapshot();
    /** Asks the trackers (and the DHT) for peers right now. */
    void reannounce();
    /** Dialog to add tracker URLs by hand (torrents.addTrackers). */
    void promptAddTracker();
    /** Dialog to add a peer by ip:port (torrents.addPeer). */
    void promptAddPeer();
    /** Copies the list of pieces still missing, to send to someone who has the data. */
    void parcelNeed();
    /** Picks a parcel file and adds its verified pieces. */
    void parcelOpen();
    /** Reads a need list from the clipboard, writes a parcel with those pieces and opens the share sheet. */
    void parcelMake();
}
