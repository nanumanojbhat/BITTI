// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.animation.ValueAnimator;
import android.content.Context;
import android.view.animation.PathInterpolator;

/** Material 3 motion tokens and the reduced-motion switch. */
final class UiMotion {
    private UiMotion() {}

    /** Enter / expand (emphasized decelerate). */
    static final PathInterpolator EMPH_DECEL = new PathInterpolator(0.05f, 0.7f, 0.1f, 1f);
    /** Exit / collapse (emphasized accelerate). */
    static final PathInterpolator EMPH_ACCEL = new PathInterpolator(0.3f, 0f, 0.8f, 0.15f);
    /** Standard easing for small state changes. */
    static final PathInterpolator STD = new PathInterpolator(0.2f, 0f, 0f, 1f);

    /** Duration in ms to use for an animation: 0 when the user disabled animations (Remove animations / animator scale 0), else ms. */
    static long dur(Context c, long ms) { return ValueAnimator.areAnimatorsEnabled() ? ms : 0L; }
    /** True when animations should run. */
    static boolean enabled() { return ValueAnimator.areAnimatorsEnabled(); }
}
