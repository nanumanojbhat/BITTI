// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.app.Application;
import android.content.Context;
import android.content.Intent;
import android.os.Build;
import android.os.Process;
import java.io.File;
import java.io.FileOutputStream;
import java.io.PrintWriter;
import java.io.StringWriter;

/** Catches any uncaught crash in the app process, saves the stack trace and shows it on a screen of its own (separate process) so a failure is never silent. */
public final class App extends Application {
    @Override protected void attachBaseContext(Context base) {
        super.attachBaseContext(base);
        final Context app = base;
        final Thread.UncaughtExceptionHandler prev = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler(new Thread.UncaughtExceptionHandler() {
            public void uncaughtException(Thread t, Throwable e) {
                try {
                    StringWriter sw = new StringWriter(); e.printStackTrace(new PrintWriter(sw));
                    String txt = "BITTI crash\nThread: " + t.getName() + "\nAndroid " + Build.VERSION.RELEASE + " (API " + Build.VERSION.SDK_INT + ")  " + Build.MANUFACTURER + " " + Build.MODEL
                            + "\nTime: " + new java.util.Date() + "\n\n" + sw;
                    if (txt.length() > 40000) txt = txt.substring(0, 40000);
                    try { FileOutputStream f = new FileOutputStream(new File(app.getFilesDir(), "last-crash.txt")); f.write(txt.getBytes("UTF-8")); f.close(); } catch (Throwable ignored) { }
                    Intent i = new Intent(app, CrashActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK).putExtra("txt", txt);
                    app.startActivity(i);
                    try { Thread.sleep(700); } catch (Throwable ignored) { }
                } catch (Throwable ignored) { }
                try { Process.killProcess(Process.myPid()); System.exit(10); } catch (Throwable ignored) { }
                if (prev != null) prev.uncaughtException(t, e);
            }
        });
    }
}
