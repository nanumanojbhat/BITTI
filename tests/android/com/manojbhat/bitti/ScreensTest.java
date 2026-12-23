// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.view.View;
import android.view.ViewGroup;
import java.io.File;
import java.io.FileOutputStream;
import org.json.JSONObject;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;
import org.robolectric.shadows.ShadowLooper;
import static org.junit.Assert.*;

/** Real screens against a real engine: BITTI_RPC_PORT / BITTI_RPC_KEY point at a running daemon. Every screen is opened and saved as a picture. */
@RunWith(RobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = 35, qualifiers = "w412dp-h892dp-xxhdpi")
public class ScreensTest {
    static final String OUT = System.getenv().getOrDefault("BITTI_SHOTS", "/tmp/shots");
    Context c;
    @Before public void setUp() throws Exception {
        c = RuntimeEnvironment.getApplication(); new File(OUT).mkdirs(); Rpc.port = Integer.parseInt(System.getenv("BITTI_RPC_PORT")); Rpc.key = System.getenv("BITTI_RPC_KEY");
        c.getSharedPreferences("bitti_ui", 0).edit().putBoolean("onboarded", true).putInt("themeMode", Integer.getInteger("theme", Theme.DARK)).commit();
        android.app.AppOpsManager ops = c.getSystemService(android.app.AppOpsManager.class); org.robolectric.Shadows.shadowOf(ops).setMode("android:manage_external_storage", android.os.Process.myUid(), c.getPackageName(), android.app.AppOpsManager.MODE_ALLOWED);
        org.robolectric.Shadows.shadowOf(c.getSystemService(android.os.PowerManager.class)).setIgnoringBatteryOptimizations(c.getPackageName(), true);
        org.robolectric.Shadows.shadowOf((android.app.Application) c).grantPermissions("android.permission.POST_NOTIFICATIONS");
        BittiService.list = Rpc.array("torrents.list", null); BittiService.stats = Rpc.object("stats", null); BittiService.running = true; BittiService.ready = true; BittiService.status = "";
    }
    static void settle(int n) { for (int i = 0; i < n; i++) { ShadowLooper.idleMainLooper(120, java.util.concurrent.TimeUnit.MILLISECONDS); try { Thread.sleep(40); } catch (InterruptedException e) { } } }
    static void shot(Activity a, String name) throws Exception {
        View v = a.getWindow().getDecorView(); settle(12); Bitmap b = Bitmap.createBitmap(v.getWidth(), v.getHeight(), Bitmap.Config.ARGB_8888); v.draw(new Canvas(b));
        FileOutputStream f = new FileOutputStream(OUT + "/" + name + ".png"); b.compress(Bitmap.CompressFormat.PNG, 100, f); f.close();
    }
    static int find(String part) { for (int i = 0; i < BittiService.list.length(); i++) { JSONObject o = BittiService.list.optJSONObject(i); if (o.optString("name").contains(part)) return o.optInt("id"); } return -1; }
    static int walk(View v) { int n = 1; if (v instanceof ViewGroup) for (int i = 0; i < ((ViewGroup) v).getChildCount(); i++) n += walk(((ViewGroup) v).getChildAt(i)); return n; }

    @Test public void list() throws Exception {
        ActivityController<MainActivity> x = Robolectric.buildActivity(MainActivity.class).setup(); MainActivity a = x.get(); settle(10); shot(a, "list"); assertTrue(walk(a.getWindow().getDecorView()) > 20); x.pause().stop().destroy();
    }
    @Test public void pages() throws Exception {
        ActivityController<MainActivity> x = Robolectric.buildActivity(MainActivity.class).setup(); MainActivity a = x.get(); settle(4);
        for (int p = 1; p <= 5; p++) if (p != MainActivity.PAGE_SUB) { a.show(p); shot(a, "page" + p); }
        for (int k = 0; k <= 12; k++) { a.openSettingsSub(k); shot(a, "sub" + k); a.show(MainActivity.PAGE_SETTINGS); settle(3); }
        x.pause().stop().destroy();
    }
    void details(String part, String name) throws Exception {
        int id = find(part); assertTrue(part, id >= 0); Intent i = new Intent(c, DetailsActivity.class).putExtra("id", id); ActivityController<DetailsActivity> x = Robolectric.buildActivity(DetailsActivity.class, i).setup(); settle(40); shot(x.get(), name); x.pause().stop().destroy();
    }
    @Test public void detailsBlocked() throws Exception { details("debian", "det-blocked"); }
    @Test public void detailsHealthy() throws Exception { details("Big Buck", "det-healthy"); }
    @Test public void detailsSeeding() throws Exception { details("Walden", "det-seeding"); }
    @Test public void emptyAndFirstRun() throws Exception {
        org.json.JSONArray keep = BittiService.list; BittiService.list = new org.json.JSONArray(); ActivityController<MainActivity> x = Robolectric.buildActivity(MainActivity.class).setup(); shot(x.get(), "empty"); x.pause().stop().destroy();
        c.getSharedPreferences("bitti_ui", 0).edit().putBoolean("onboarded", false).commit(); x = Robolectric.buildActivity(MainActivity.class).setup(); shot(x.get(), "first-run"); x.pause().stop().destroy(); BittiService.list = keep;
    }
    @Test public void light() throws Exception { c.getSharedPreferences("bitti_ui", 0).edit().putInt("themeMode", Theme.LIGHT).commit(); ActivityController<MainActivity> x = Robolectric.buildActivity(MainActivity.class).setup(); settle(8); shot(x.get(), "light"); x.pause().stop().destroy(); details("debian", "light-det"); }
    @Test @Config(sdk = 35, qualifiers = "w360dp-h640dp-hdpi", fontScale = 1.5f) public void smallBigText() throws Exception { ActivityController<MainActivity> x = Robolectric.buildActivity(MainActivity.class).setup(); settle(8); shot(x.get(), "small"); x.pause().stop().destroy(); details("debian", "small-det"); }
    @Test @Config(sdk = 35, qualifiers = "w892dp-h412dp-land-xhdpi") public void landscape() throws Exception { ActivityController<MainActivity> x = Robolectric.buildActivity(MainActivity.class).setup(); settle(8); shot(x.get(), "land"); x.pause().stop().destroy(); details("debian", "land-det"); }
    @Test public void removeSheet() throws Exception {
        ActivityController<MainActivity> x = Robolectric.buildActivity(MainActivity.class).setup(); settle(4); RemoveSheet.show(x.get(), new int[]{find("Walden")}, "Walden", "23 MB", new RemoveSheet.Done() { public void onConfirm(boolean f) { } }); settle(10);
        assertNotNull(org.robolectric.shadows.ShadowDialog.getLatestDialog()); x.pause().stop().destroy();
    }
}
