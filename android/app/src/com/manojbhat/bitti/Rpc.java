// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
package com.manojbhat.bitti;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetSocketAddress;
import java.net.Socket;

/** Minimal JSON-RPC client for the BITTI engine's loopback server (plain sockets, so Android's cleartext policy never applies). */
final class Rpc {
    static volatile int port = 0;
    static volatile String key = "";

    static boolean ready() { return port > 0 && key.length() > 0; }

    static Object call(String method, JSONObject params, int timeoutMs) throws IOException, JSONException {
        if (!ready()) throw new IOException("Engine is not running yet");
        JSONObject req = new JSONObject();
        req.put("jsonrpc", "2.0"); req.put("id", 1); req.put("method", method); req.put("params", params == null ? new JSONObject() : params);
        byte[] body = req.toString().getBytes("UTF-8");
        final long t0 = android.os.SystemClock.uptimeMillis();
        Socket s = new Socket();
        try {
            s.connect(new InetSocketAddress("127.0.0.1", port), 3000);
            s.setSoTimeout(timeoutMs);
            String head = "POST /rpc HTTP/1.1\r\nHost: 127.0.0.1:" + port + "\r\nX-Api-Key: " + key + "\r\nContent-Type: application/json\r\nContent-Length: " + body.length + "\r\nConnection: close\r\n\r\n";
            OutputStream o = s.getOutputStream();
            o.write(head.getBytes("US-ASCII")); o.write(body); o.flush();
            ByteArrayOutputStream bo = new ByteArrayOutputStream();
            byte[] buf = new byte[16384]; int n; InputStream in = s.getInputStream();
            while ((n = in.read(buf)) > 0) bo.write(buf, 0, n);
            String all = bo.toString("UTF-8");
            int he = all.indexOf("\r\n\r\n");
            if (he < 0) throw new IOException("No response from engine");
            JSONObject r = new JSONObject(all.substring(he + 4));
            if (r.has("error")) {
                Object e = r.get("error");
                if (e instanceof JSONObject) throw new RpcError(((JSONObject) e).optInt("code", 0), ((JSONObject) e).optString("message", "RPC error"));
                throw new RpcError(0, String.valueOf(e));
            }
            long dt = android.os.SystemClock.uptimeMillis() - t0;
            if (dt > 120) android.util.Log.w("BITTI-RPC", method + " took " + dt + " ms");
            return r.get("result");
        } finally {
            try { s.close(); } catch (Exception ignored) { }
        }
    }
    static Object call(String method, JSONObject params) throws IOException, JSONException { return call(method, params, 20000); }
    static JSONArray array(String method, JSONObject params) throws IOException, JSONException { return (JSONArray) call(method, params, 20000); }
    static JSONObject object(String method, JSONObject params) throws IOException, JSONException { return (JSONObject) call(method, params, 40000); }
    /** Fire-and-forget style call: true when the engine accepted it, false on any failure (unknown method, engine down). */
    static boolean tryCall(String method, JSONObject params) {
        try { call(method, params, 12000); return true; } catch (Throwable t) { return false; }
    }
    /** An error answered by the engine (as opposed to a socket failure). code -32601 = unknown method, -32602 = bad parameter, -32001 = no such torrent. */
    static final class RpcError extends IOException {
        final int code;
        RpcError(int code, String msg) { super(msg); this.code = code; }
    }
    static boolean isUnknownMethod(Throwable t) {
        if (t instanceof RpcError) return ((RpcError) t).code == -32601;
        String m = t == null || t.getMessage() == null ? "" : t.getMessage().toLowerCase(java.util.Locale.US);
        return m.contains("method") || m.contains("not found") || m.contains("unknown") || m.contains("unsupported");
    }
    static JSONObject id(int id) throws JSONException { return new JSONObject().put("id", id); }

    // ------------------------------------------------------------------------------------------------------------------
    // Typed wrappers (SOURCES_PLAN WP9 Java half). All of them BLOCK, so call them off the UI thread. They never throw:
    // "String" results are null on success and a short plain-words message on failure; object results are null on failure.
    // The engine agent adds the tracker methods; until then they answer UNSUPPORTED, which the UI can show as is.
    static final String UNSUPPORTED = "This engine version does not support that yet";

    static String errorText(Throwable t) {
        if (t == null) return "Failed";
        if (isUnknownMethod(t)) return UNSUPPORTED;
        String m = t.getMessage();
        return m == null || m.length() == 0 ? "Failed" : m;
    }

    private static JSONObject withId(int id) throws JSONException { return new JSONObject().put("id", id); }

    /** True for udp://, http:// and https:// URLs without spaces, at most 512 chars. WSS and anything else is refused. */
    static boolean isTrackerUrl(String u) {
        if (u == null) return false;
        u = u.trim();
        if (u.length() < 10 || u.length() > 512 || u.indexOf(' ') >= 0) return false;
        String l = u.toLowerCase(java.util.Locale.US);
        int h = l.indexOf("://") + 3;
        return (l.startsWith("udp://") || l.startsWith("http://") || l.startsWith("https://")) && l.length() > h && l.charAt(h) != '/';
    }
    /** ip:port, [v6]:port or host:port with a port 1..65535. */
    static boolean isPeerAddr(String a) {
        if (a == null) return false;
        a = a.trim();
        int c = a.lastIndexOf(':');
        if (c <= 0 || c == a.length() - 1 || a.length() > 260 || a.indexOf(' ') >= 0) return false;
        try { int p = Integer.parseInt(a.substring(c + 1)); if (p < 1 || p > 65535) return false; } catch (NumberFormatException e) { return false; }
        String host = a.substring(0, c);
        if (host.startsWith("[")) return host.endsWith("]") && host.length() > 3;
        return host.indexOf(':') < 0 && host.length() > 0;
    }
    /** Splits pasted text on whitespace, commas and semicolons; trims, drops duplicates, keeps order. */
    static java.util.List<String> splitList(String text) {
        java.util.LinkedHashSet<String> out = new java.util.LinkedHashSet<String>();
        if (text != null) for (String s : text.split("[\\s,;]+")) { s = s.trim(); if (s.length() > 0) out.add(s); }
        return new java.util.ArrayList<String>(out);
    }

    /** torrents.addTrackers {id, urls[]}. Invalid URLs are filtered out first; returns null on success. Private torrents ignore extra trackers (BEP 27). */
    static String addTrackers(int id, java.util.List<String> urls) {
        try {
            JSONArray a = new JSONArray();
            if (urls != null) for (String u : urls) if (isTrackerUrl(u)) a.put(u.trim());
            if (a.length() == 0) return "No valid tracker URL (use udp://, http:// or https://)";
            call("torrents.addTrackers", withId(id).put("urls", a), 15000);
            return null;
        } catch (Throwable t) { return errorText(t); }
    }
    /** torrents.removeTracker {id, url}. Returns null on success. */
    static String removeTracker(int id, String url) {
        try { call("torrents.removeTracker", withId(id).put("url", url), 15000); return null; }
        catch (Throwable t) { return errorText(t); }
    }
    /** Trackers of one torrent: [{url,status,seeds,leechers,peersGot,nextIn,working,isDefault}] or null on failure. Uses torrents.trackers, then torrents.listTrackers if an engine names it that way. */
    static JSONArray listTrackers(int id) {
        String[] names = { "torrents.trackers", "torrents.listTrackers" };
        for (int i = 0; i < names.length; i++) {
            try { Object r = call(names[i], withId(id), 15000); if (r instanceof JSONArray) return (JSONArray) r; }
            catch (Throwable t) { if (!isUnknownMethod(t)) return null; }
        }
        return null;
    }
    /** torrents.addPeer {id, addr}. Returns null on success. */
    static String addPeer(int id, String addr) {
        if (!isPeerAddr(addr)) return "Use ip:port, [ipv6]:port or host:port";
        try { call("torrents.addPeer", withId(id).put("addr", addr.trim()), 15000); return null; }
        catch (Throwable t) { return errorText(t); }
    }
    /** Adds several peers: tries one torrents.addPeers call, falls back to addPeer per address. Returns null when all were accepted, else the first error. */
    static String addPeers(int id, java.util.List<String> addrs) {
        java.util.ArrayList<String> ok = new java.util.ArrayList<String>();
        if (addrs != null) for (String a : addrs) if (isPeerAddr(a)) ok.add(a.trim());
        if (ok.isEmpty()) return "Use ip:port, [ipv6]:port or host:port";
        try {
            JSONArray a = new JSONArray(); for (String s : ok) a.put(s);
            call("torrents.addPeers", withId(id).put("addrs", a), 15000);
            return null;
        } catch (Throwable t) {
            if (!isUnknownMethod(t)) return errorText(t);
        }
        String first = null;
        for (String s : ok) { String e = addPeer(id, s); if (e != null && first == null) first = e; }
        return first;
    }
    /** torrents.diagnose {id}: see RPC_API.md (peers, trackers, dht, candidates, connections, hints[]). Null on failure. */
    static JSONObject diagnose(int id) {
        try { Object r = call("torrents.diagnose", withId(id), 15000); return r instanceof JSONObject ? (JSONObject) r : null; }
        catch (Throwable t) { return null; }
    }
    /** session.stats: engine-wide counters (dht, trackers, dns, connections, upnp, natpmp, ...). Null on failure. */
    static JSONObject sessionStats() {
        try { Object r = call("session.stats", null, 8000); return r instanceof JSONObject ? (JSONObject) r : null; }
        catch (Throwable t) { return null; }
    }
}
