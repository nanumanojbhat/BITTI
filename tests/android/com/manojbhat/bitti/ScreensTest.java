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
    @Test public void privacyWithProxy() throws Exception {
        c.getSharedPreferences("bitti", 0).edit().putInt("proxyType", 1).putString("proxyHost", "proxy.example").putString("proxyPass", "s3cret").commit();
        ActivityController<MainActivity> x = Robolectric.buildActivity(MainActivity.class).setup(); MainActivity a = x.get(); settle(4); a.openSettingsSub(HomeSettings.ST_PRIVACY); shot(a, "privacy-proxy"); android.widget.ScrollView sv = scroll(a.getWindow().getDecorView()); if (sv != null) { sv.scrollTo(0, 100000); shot(a, "privacy-proxy-2"); }
        String all = texts(a.getWindow().getDecorView()); assertTrue(all, all.contains("VPN lock") && all.contains("proxy.example") && all.contains("Offline mode") && all.contains("Public DNS")); assertFalse(all.contains("s3cret")); x.pause().stop().destroy();
        c.getSharedPreferences("bitti", 0).edit().clear().commit();
    }
    static String texts(View v) { StringBuilder b = new StringBuilder(); if (v instanceof android.widget.TextView) b.append(((android.widget.TextView) v).getText()).append('|'); if (v instanceof ViewGroup) for (int i = 0; i < ((ViewGroup) v).getChildCount(); i++) b.append(texts(((ViewGroup) v).getChildAt(i))); return b.toString(); }
    static android.widget.ScrollView scroll(View v) { if (v instanceof android.widget.ScrollView && v.isShown()) return (android.widget.ScrollView) v; if (v instanceof ViewGroup) for (int i = 0; i < ((ViewGroup) v).getChildCount(); i++) { android.widget.ScrollView r = scroll(((ViewGroup) v).getChildAt(i)); if (r != null) return r; } return null; }

    /** What the service tells the engine about the VPN: off, no VPN, a VPN, the same VPN after a reconnect, and a VPN that leaves BITTI out. */
    @Test public void vpnLockNamesTheVpn() throws Exception {
        android.net.ConnectivityManager cm = c.getSystemService(android.net.ConnectivityManager.class); org.robolectric.shadows.ShadowConnectivityManager sc = org.robolectric.Shadows.shadowOf(cm);
        assertEquals("", BittiService.vpnSpec(c)); c.getSharedPreferences("bitti", 0).edit().putBoolean("vpnBind", true).commit(); assertEquals("vpn=", BittiService.vpnSpec(c)); assertNull(BittiService.vpnNetwork(c));
        String a = vpn(sc, cm, "tun0", "10.8.0.2", "fe80::1", "fd00::2"); assertTrue(a, a.startsWith("tun0#") && a.endsWith("=10.8.0.2,fd00:0:0:0:0:0:0:2"));
        android.net.Network first = cm.getActiveNetwork(); String b = vpn(sc, cm, "tun0", "10.8.0.77"); assertNotEquals(a, b); assertTrue(b, b.endsWith("=10.8.0.77")); assertSame(first, cm.getActiveNetwork());
        sc.setNetworkCapabilities(cm.getActiveNetwork(), caps(android.net.NetworkCapabilities.TRANSPORT_WIFI)); assertEquals("vpn=", BittiService.vpnSpec(c));
        try { Updater.open(c, "https://example.org/x"); fail("must not go around the VPN"); } catch (Exception e) { assertTrue(e.getMessage(), e.getMessage().contains("VPN")); }
        c.getSharedPreferences("bitti", 0).edit().clear().putBoolean("offline", true).commit(); try { Updater.open(c, "https://example.org/x"); fail("offline mode"); } catch (Exception e) { assertTrue(e.getMessage().contains("Offline")); }
        c.getSharedPreferences("bitti", 0).edit().clear().commit();
    }
    static android.net.NetworkCapabilities caps(int transport) { android.net.NetworkCapabilities n = org.robolectric.shadows.ShadowNetworkCapabilities.newInstance(); org.robolectric.Shadows.shadowOf(n).addTransportType(transport); return n; }
    String vpn(org.robolectric.shadows.ShadowConnectivityManager sc, android.net.ConnectivityManager cm, String iface, String... ips) throws Exception {
        android.net.LinkProperties lp = new android.net.LinkProperties(); lp.setInterfaceName(iface); java.util.List<android.net.LinkAddress> l = new java.util.ArrayList<android.net.LinkAddress>();
        for (String ip : ips) l.add(android.net.LinkAddress.class.getConstructor(java.net.InetAddress.class, int.class).newInstance(java.net.InetAddress.getByName(ip), 24));
        android.net.LinkProperties.class.getMethod("setLinkAddresses", java.util.Collection.class).invoke(lp, l); sc.setLinkProperties(cm.getActiveNetwork(), lp); sc.setNetworkCapabilities(cm.getActiveNetwork(), caps(android.net.NetworkCapabilities.TRANSPORT_VPN)); return BittiService.vpnSpec(c);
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

    /** No notification button may bring BITTI to the front: they go to the service, or to the file manager through an invisible activity. */
    @Test public void notificationButtonsStayOutOfTheApp() throws Exception {
        ActivityController<MainActivity> x = Robolectric.buildActivity(MainActivity.class).setup(); settle(4);
        org.robolectric.android.controller.ServiceController<BittiService> sc = Robolectric.buildService(BittiService.class); BittiService s = sc.get();
        java.lang.reflect.Method bn = BittiService.class.getDeclaredMethod("baseNotification", String.class); bn.setAccessible(true); android.app.Notification n = (android.app.Notification) bn.invoke(s, "x");
        java.util.List<String> names = new java.util.ArrayList<String>(); for (android.app.Notification.Action a : n.actions) { names.add(a.title.toString()); assertTrue(a.title.toString(), org.robolectric.Shadows.shadowOf(a.actionIntent).isService()); }
        assertTrue(names.toString(), names.contains("Quit"));
        android.app.Notification.Action q = n.actions[names.indexOf("Quit")]; assertEquals(BittiService.ACTION_STOP, org.robolectric.Shadows.shadowOf(q.actionIntent).getSavedIntent().getAction());
        java.lang.reflect.Method pe = BittiService.class.getDeclaredMethod("postEvent", int.class, boolean.class, String.class, String.class, String.class, int.class, boolean.class); pe.setAccessible(true);
        pe.invoke(s, 1234, false, "Download finished", "Walden", "4 MB", find("Walden"), true);
        android.app.Notification d = org.robolectric.Shadows.shadowOf(c.getSystemService(android.app.NotificationManager.class)).getNotification(1234); assertEquals(1, d.actions.length); assertEquals("Show folder", d.actions[0].title.toString());
        Intent fi = org.robolectric.Shadows.shadowOf(d.actions[0].actionIntent).getSavedIntent(); assertEquals(SvcActionActivity.class.getName(), fi.getComponent().getClassName()); assertTrue(fi.getStringExtra("path").length() > 0);
        Intent go = new Intent(fi).putExtra("path", "/storage/emulated/0/Download/BITTI"); SvcActionActivity f = Robolectric.buildActivity(SvcActionActivity.class, go).create().get(); assertTrue(f.isFinishing());
        Intent out = org.robolectric.Shadows.shadowOf(f).getNextStartedActivity(); assertEquals("content://com.android.externalstorage.documents/document/primary%3ADownload%2FBITTI", out.getDataString());
        x.pause().stop().destroy();
    }
    /** Quit from the notification: the service ends by itself, no screen opens. */
    @Test public void quitFromTheNotification() throws Exception {
        org.robolectric.android.controller.ServiceController<BittiService> sc = Robolectric.buildService(BittiService.class); BittiService s = sc.get();
        s.onStartCommand(new Intent(c, BittiService.class).setAction(BittiService.ACTION_STOP), 0, 1);
        assertTrue(org.robolectric.Shadows.shadowOf(s).isStoppedBySelf()); assertTrue(org.robolectric.Shadows.shadowOf(s).isForegroundStopped());
        assertNull(org.robolectric.Shadows.shadowOf((android.app.Application) c).getNextStartedActivity()); BittiService.running = true; BittiService.ready = true;
    }
}
