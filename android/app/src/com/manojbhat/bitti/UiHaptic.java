// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.os.Build;
import android.view.HapticFeedbackConstants;
import android.view.View;

/** Central haptic map. Every call is null-safe, API-guarded, and respects the system touch-feedback setting (performHapticFeedback). */
final class UiHaptic {
    private UiHaptic() {}

    private static void go(View v, int c) {
        if (v == null) return;
        try { v.performHapticFeedback(c); } catch (RuntimeException e) { /* never let feedback break a click */ }
    }

    /** Plain button / row tap. */
    static void tap(View v) { go(v, HapticFeedbackConstants.CLOCK_TICK); }
    /** Pause/resume button, settings switch. on = new state. */
    static void toggle(View v, boolean on) {
        if (Build.VERSION.SDK_INT >= 34) go(v, on ? HapticFeedbackConstants.TOGGLE_ON : HapticFeedbackConstants.TOGGLE_OFF);
        else go(v, HapticFeedbackConstants.CLOCK_TICK);
    }
    /** Torrent added, copied, backup saved. */
    static void confirm(View v) { go(v, Build.VERSION.SDK_INT >= 30 ? HapticFeedbackConstants.CONFIRM : HapticFeedbackConstants.VIRTUAL_KEY); }
    /** Error shown, add rejected, remove cancelled. */
    static void reject(View v) { go(v, Build.VERSION.SDK_INT >= 30 ? HapticFeedbackConstants.REJECT : HapticFeedbackConstants.LONG_PRESS); }
    /** Light detent: queue reorder slot, swipe threshold deactivation. */
    static void tick(View v) { go(v, HapticFeedbackConstants.CLOCK_TICK); }
    /** Strong: long-press into selection, destructive confirm. */
    static void heavy(View v) { go(v, HapticFeedbackConstants.LONG_PRESS); }

    /** Long-press entering selection: LONG_PRESS (the caller may follow with gestureStart). */
    static void longPress(View v) { go(v, HapticFeedbackConstants.LONG_PRESS); }
    /** Start of a drag/swipe gesture (API 30+, otherwise nothing). */
    static void gestureStart(View v) { if (Build.VERSION.SDK_INT >= 30) go(v, HapticFeedbackConstants.GESTURE_START); }
    /** Release of a gesture (API 30+, otherwise nothing). */
    static void gestureEnd(View v) { if (Build.VERSION.SDK_INT >= 30) go(v, HapticFeedbackConstants.GESTURE_END); }
    /** Swipe crossed the action threshold (API 34, fallback CLOCK_TICK). */
    static void threshold(View v) { go(v, Build.VERSION.SDK_INT >= 34 ? HapticFeedbackConstants.GESTURE_THRESHOLD_ACTIVATE : HapticFeedbackConstants.CLOCK_TICK); }
    /** Queue drag lifted (API 25+ DRAG_START, fallback LONG_PRESS). */
    static void dragStart(View v) { go(v, Build.VERSION.SDK_INT >= 25 ? HapticFeedbackConstants.DRAG_START : HapticFeedbackConstants.LONG_PRESS); }
    /** Per-slot tick during drag (API 34 SEGMENT_TICK, fallback CLOCK_TICK). */
    static void dragSlot(View v) { go(v, Build.VERSION.SDK_INT >= 34 ? HapticFeedbackConstants.SEGMENT_TICK : HapticFeedbackConstants.CLOCK_TICK); }
    /** Time picker / stepper tick (API 34 SEGMENT_TICK, no fallback). */
    static void segment(View v) { if (Build.VERSION.SDK_INT >= 34) go(v, HapticFeedbackConstants.SEGMENT_TICK); }
}
