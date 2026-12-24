#!/usr/bin/env python3
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
"""VPN binding, kill switch and proxy, with every packet on the wire counted. Needs root and iproute2; everything happens in two private network namespaces.
"phone" has a normal line (w0, 10.9.0.2) and a VPN (tun0); "world" is the other end of both, holds the peer, and records who talks to it.
Usage: test_network.py build/linux/bittid"""
import base64, hashlib, json, os, random, shutil, socket, socketserver, struct, subprocess, sys, tempfile, threading, time
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)


def world(root):  # runs in the "world" namespace: SOCKS5 + HTTP CONNECT proxies on one port, a web page, and a packet log
    log = open(root + "/wire.log", "a", buffering=1); plog = open(root + "/proxy.log", "a", buffering=1)
    def sniff():
        s = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(3))
        while True:
            d, a = s.recvfrom(2048)
            if a[2] == 4 or d[12:14] != b"\x08\x00": continue  # only what arrives
            ihl = (d[14] & 15) * 4; sp, dp = struct.unpack(">HH", d[14 + ihl:18 + ihl]) if d[23] in (6, 17) else (0, 0); fl = d[14 + ihl + 13] if d[23] == 6 else 0
            log.write("%.3f %s %s %s %d %d %d\n" % (time.time(), a[0], socket.inet_ntoa(d[26:30]), socket.inet_ntoa(d[30:34]), d[23], dp, fl))
    def pump(a, b):
        try:
            while True:
                d = a.recv(65536)
                if not d: break
                b.sendall(d)
        except OSError: pass
        for x in (a, b):
            try: x.shutdown(2)
            except OSError: pass
    class P(socketserver.BaseRequestHandler):
        def n(self, k):
            b = b""
            while len(b) < k:
                d = self.request.recv(k - len(b))
                if not d: raise OSError
                b += d
            return b
        def handle(self):
            s = self.request
            try:
                f = self.n(1)
                if f == b"\x05":
                    m = self.n(self.n(1)[0]); user = "-"
                    if 2 in m:
                        s.sendall(b"\x05\x02"); self.n(1); u = self.n(self.n(1)[0]).decode(); w = self.n(self.n(1)[0]).decode(); user = u + ":" + w; s.sendall(b"\x01\x00")
                    else: s.sendall(b"\x05\x00")
                    vcr = self.n(3); cmd = vcr[1]; at = self.n(1)[0]; host = socket.inet_ntoa(self.n(4)) if at == 1 else self.n(self.n(1)[0]).decode() if at == 3 else socket.inet_ntop(socket.AF_INET6, self.n(16)); port = struct.unpack(">H", self.n(2))[0]
                    if cmd == 3 and os.path.exists(root + "/no-udp"): s.sendall(b"\x05\x07\x00\x01" + bytes(6)); return  # command not supported
                    if cmd == 3:  # UDP ASSOCIATE: bind a relay socket, then forward wrapped datagrams both ways until the control connection closes
                        udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); udp.bind(("0.0.0.0", 0)); myip = s.getsockname()[0]; plog.write("udp %s associate %d\n" % (user, udp.getsockname()[1]))
                        s.sendall(b"\x05\x00\x00\x01" + socket.inet_aton(myip) + struct.pack(">H", udp.getsockname()[1]))
                        cli = [None]
                        def relay():
                            while True:
                                try: d, a = udp.recvfrom(65536)
                                except OSError: break
                                if cli[0] is None or a == cli[0]:
                                    cli[0] = a
                                    if len(d) < 10 or d[0:3] != b"\x00\x00\x00": continue
                                    ty = d[3]
                                    if ty == 1: dst = socket.inet_ntoa(d[4:8]); dp = struct.unpack(">H", d[8:10])[0]; pay = d[10:]
                                    elif ty == 4: dst = socket.inet_ntop(socket.AF_INET6, d[4:20]); dp = struct.unpack(">H", d[20:22])[0]; pay = d[22:]
                                    else: continue
                                    plog.write("udp %s %s:%d\n" % (user, dst, dp))
                                    try: udp.sendto(pay, (dst, dp))
                                    except OSError: pass
                                elif cli[0]:  # a reply from a peer: wrap it back to the client
                                    try: udp.sendto(b"\x00\x00\x00\x01" + socket.inet_aton(a[0]) + struct.pack(">H", a[1]) + d, cli[0])
                                    except OSError: pass
                        threading.Thread(target=relay, daemon=True).start()
                        s.settimeout(0.1)
                        while not os.path.exists(root + "/no-udp"):
                            try:
                                if not s.recv(1): break
                            except socket.timeout: pass
                            except OSError: break
                        udp.close(); return
                    plog.write("socks %s %s:%d\n" % (user, host, port))
                    up = socket.create_connection((host if host != "tracker.test" else "10.77.0.1", port), 5); s.sendall(b"\x05\x00\x00\x01\x00\x00\x00\x00\x00\x00")
                else:
                    h = f
                    while b"\r\n\r\n" not in h: h += self.n(1)
                    host, port = h.split()[1].decode().rsplit(":", 1); plog.write("http %s:%s\n" % (host, port)); up = socket.create_connection((host, int(port)), 5); s.sendall(b"HTTP/1.1 200 OK\r\n\r\n")
                threading.Thread(target=pump, args=(up, s), daemon=True).start(); pump(s, up)
            except (OSError, ValueError): pass
    class W(socketserver.StreamRequestHandler):
        def handle(self): r = self.rfile.readline(); plog.write("web %s %s\n" % (self.client_address[0], r.split()[1].decode()[:200] if r else "")); self.wfile.write(b"HTTP/1.0 200 OK\r\n\r\nd8:intervali60e5:peers0:e")
    def router():  # one of BITTI's built-in DHT routers lives in here and answers every query
        u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); u.bind(("67.215.246.10", 6881))
        while True:
            d, a = u.recvfrom(4096); i = d.rfind(b"1:t"); n = int(d[i + 3:d.index(b":", i + 3)]); k = d.index(b":", i + 3) + 1
            u.sendto(b"d1:rd2:id20:" + b"R" * 20 + b"5:nodes0:e1:t%d:" % n + d[k:k + n] + b"1:y1:re", a)
    threading.Thread(target=router, daemon=True).start()
    class T(socketserver.ThreadingTCPServer): allow_reuse_address = True; daemon_threads = True
    threading.Thread(target=sniff, daemon=True).start(); threading.Thread(target=T(("0.0.0.0", 1080), P).serve_forever, daemon=True).start(); threading.Thread(target=T(("0.0.0.0", 8000), W).serve_forever, daemon=True).start()
    print("up", flush=True); sys.stdin.read()


if sys.argv[1] == "--world": world(sys.argv[2]); sys.exit()
BIN = os.path.abspath(sys.argv[1])
def sh(c, ok=True): return subprocess.run(c, shell=True, check=ok, capture_output=True, text=True).stdout
if len(sys.argv) < 3:
    sh("ip netns del bt_phone; ip netns del bt_world", False); sh("ip netns add bt_phone && ip netns add bt_world")
    try: rc = subprocess.call(["ip", "netns", "exec", "bt_phone", sys.executable, os.path.abspath(__file__), BIN, "inside"])
    finally: sh("ip netns pids bt_phone | xargs -r kill -9; ip netns pids bt_world | xargs -r kill -9; ip netns del bt_phone; ip netns del bt_world", False)
    sys.exit(rc)

from test_daemon import Daemon
ROOT = tempfile.mkdtemp(prefix="bitti-net-"); res = []; up = []; random.seed(3); PL = 65536
def check(n, ok, d=""): res.append(bool(ok)); print(("PASS " if ok else "FAIL ") + n + ("" if ok else "   " + str(d)), flush=True)
def wait(f, secs=30):
    e = time.time() + secs
    while time.time() < e:
        try:
            if f(): return True
        except Exception: pass
        time.sleep(0.2)
    return False
def benc(x):
    if isinstance(x, int): return b"i%de" % x
    if isinstance(x, str): x = x.encode()
    if isinstance(x, bytes): return b"%d:%s" % (len(x), x)
    if isinstance(x, list): return b"l" + b"".join(map(benc, x)) + b"e"
    return b"d" + b"".join(benc(k) + benc(x[k]) for k in sorted(x)) + b"e"
def make(name, n):
    d = random.randbytes(n * PL); return base64.b64encode(benc({"announce": "http://10.77.0.1:8000/announce", "info": {"name": name, "piece length": PL, "length": len(d), "pieces": b"".join(hashlib.sha1(d[i:i + PL]).digest() for i in range(0, len(d), PL))}})).decode(), d
W = "ip netns exec bt_world "
def wire(since=0): return [l.split() for l in open(ROOT + "/wire.log") if float(l.split()[0]) >= since and l.split()[1] != "lo"]
def outside(since): return [l for l in wire(since) if l[1] == "w0p"]                   # anything at all on the normal line
def proxylog(): return open(ROOT + "/proxy.log").read()
def vpn(ip, name="tun0"): sh("ip link add %s type veth peer name tp && ip link set tp netns bt_world && ip addr add %s/24 dev %s && ip link set %s up && %s ip addr add 10.8.0.1/24 dev tp && %s ip link set tp up && ip route replace default via 10.8.0.1" % (name, ip, name, name, W, W))
def vpn_down(name="tun0"): sh("ip link del %s; ip route replace default via 10.9.0.1" % name)
def t(d, i): return next(x for x in d.call("torrents.list") if x["id"] == i)

try:
    sh("ip link set lo up; ip link add w0 type veth peer name w0p; ip link set w0p netns bt_world; ip addr add 10.9.0.2/24 dev w0; ip link set w0 up; ip route add default via 10.9.0.1; %s ip link set lo up; %s ip addr add 10.9.0.1/24 dev w0p; %s ip link set w0p up; %s ip addr add 10.77.0.1/32 dev lo; %s ip addr add 67.215.246.10/32 dev lo" % (W, W, W, W, W))
    wp = subprocess.Popen(W.split() + [sys.executable, os.path.abspath(__file__), "--world", ROOT], stdin=subprocess.PIPE, stdout=subprocess.PIPE); wp.stdout.readline()
    tor, data = make("Clip", 240); os.makedirs(ROOT + "/seed"); open(ROOT + "/seed/Clip", "wb").write(data); os.makedirs(ROOT + "/sd")
    # the peer in "world" is a BITTI too; its control port is only reachable in there, so it is driven through a tiny helper
    helper = "import sys,json;sys.path.insert(0,%r)\nfrom test_daemon import Daemon\nd=Daemon(%r,'',%r,%r,23000);d.start();d.call('settings.set',{'dht':False,'addPublicTrackers':False,'lsd':False,'minFreeMB':0});r=d.call('torrents.add',{'torrentBase64':open(%r).read(),'paused':False});d.call('torrents.recheck',{'id':r['id'] if isinstance(r,dict) else r});print('ok',flush=True);sys.stdin.read()" % (HERE, BIN, ROOT + "/sd", ROOT + "/seed", ROOT + "/t.b64")
    open(ROOT + "/t.b64", "w").write(tor); sp = subprocess.Popen(W.split() + [sys.executable, "-c", helper], stdin=subprocess.PIPE, stdout=subprocess.PIPE); sp.stdout.readline(); time.sleep(2)
    os.makedirs(ROOT + "/pd"); os.makedirs(ROOT + "/ps"); base = {"dht": True, "addPublicTrackers": False, "lsd": True, "minFreeMB": 0, "killSwitch": True}

    # ---- start-up: a VPN binding is on, the app has not sent its settings yet
    vpn("10.8.0.2"); os.environ["BITTI_HOLD"] = "1"; t0 = time.time(); P = Daemon(BIN, "", ROOT + "/pd", ROOT + "/ps", 23100); P.start(); up.append(P); time.sleep(6)
    check("start-up: nothing leaves before the VPN settings arrive", not wire(t0), wire(t0)[:5])
    P.call("settings.set", dict(base, bindAdapter="tun0#101=10.8.0.2")); r = P.call("torrents.add", {"torrentBase64": tor, "paused": False}); i = r["id"] if isinstance(r, dict) else r
    P.call("torrents.setLimits", {"id": i, "dlKiB": 700}); link = lambda: P.call("torrents.addPeer", {"id": i, "addr": "10.77.0.1:23001"}); link()
    check("downloads through the VPN", wait(lambda: t(P, i)["havePieces"] > 20), (t(P, i), P.call("settings.get")["networkStatus"])); check("and not one packet used the normal line", not outside(t0), outside(t0)[:5])
    check("only the VPN address was seen", {l[2] for l in wire(t0)} == {"10.8.0.2"}, {l[2] for l in wire(t0)})

    # ---- the VPN drops in the middle of a transfer; the app says nothing for a while (worst case)
    t1 = time.time(); vpn_down(); time.sleep(5); h1 = t(P, i)["havePieces"]
    check("VPN drop: nothing leaks to the normal line", not outside(t1), outside(t1)[:5]); check("VPN drop: transfers stop and the reason is shown", P.call("settings.get")["networkBlocked"] and "not available" in P.call("settings.get")["networkStatus"], P.call("settings.get")["networkStatus"])
    P.call("settings.set", {"bindAdapter": "vpn="}); link(); time.sleep(3); check("no VPN at all: still blocked", not outside(t1) and P.call("settings.get")["networkBlocked"])

    # ---- it comes back with another address
    t2 = time.time(); vpn("10.8.0.77"); P.call("settings.set", {"bindAdapter": "tun0#102=10.8.0.77"}); link()
    check("VPN back with a new address: downloading again within 10 s", wait(lambda: t(P, i)["havePieces"] > h1 + 5, 10), t(P, i)); check("every packet uses the new address", {l[2] for l in wire(t2)} == {"10.8.0.77"} and not outside(t1), {l[2] for l in wire(t2)})
    ls = sh("ss -Htunap 2>/dev/null | grep bittid | grep 10.8 || true"); check("no socket is left on the old address", "10.8.0.2:" not in ls, ls)
    fds = len(os.listdir("/proc/%d/fd" % P.p.pid))

    # ---- reconnect with the same name and the same address: the old connections must still be replaced
    t3 = time.time(); P.call("settings.set", {"bindAdapter": "tun0#103=10.8.0.77"}); time.sleep(0.7); link(); h3 = t(P, i)["havePieces"]
    fin = [l for l in wire(t3) if l[4] == "6" and int(l[6]) & 5 and l[5] == "23001"]; syn = lambda: [l for l in wire(t3) if l[4] == "6" and int(l[6]) & 18 == 2 and l[5] == "23001"]
    check("same address, new connection: old sockets are closed", fin, wire(t3)[:3]); check("and new ones are opened", wait(syn, 10)); check("and the download goes on", wait(lambda: t(P, i)["havePieces"] > h3 + 3, 15), t(P, i)["havePieces"])
    for k in range(6): P.call("settings.set", {"bindAdapter": "tun0#%d=10.8.0.77" % (200 + k)}); time.sleep(0.4)
    time.sleep(2); check("many reconnects leave no sockets behind", len(os.listdir("/proc/%d/fd" % P.p.pid)) <= fds + 12, (fds, len(os.listdir("/proc/%d/fd" % P.p.pid))))
    P.call("torrents.setLimits", {"id": i, "dlKiB": 0}); link(); check("download finishes", wait(lambda: t(P, i)["progress"] == 1), t(P, i)); time.sleep(1); check("file is identical", open(ROOT + "/ps/Clip", "rb").read() == data); check("the normal line stayed silent from start to finish", not outside(t0), outside(t0)[:5])

    # ---- binding off again: normal route
    P.stop(); os.environ.pop("BITTI_HOLD"); vpn_down(); shutil.rmtree(ROOT + "/ps"); shutil.rmtree(ROOT + "/pd"); os.makedirs(ROOT + "/pd"); os.makedirs(ROOT + "/ps"); P.start(); P.call("settings.set", dict(base, bindAdapter=""))
    check("binding off: not blocked", not P.call("settings.get")["networkBlocked"])

    # ---- SOCKS5 with a password, then HTTP
    def fresh(kind, **k):
        for x in P.call("torrents.list"): P.call("torrents.remove", {"id": x["id"], "deleteFiles": True})
        time.sleep(1.5); P.call("settings.set", dict({"proxyType": kind, "proxyHost": "10.9.0.1", "proxyPort": 1080, "proxyUser": "", "proxyPass": "", "proxyStrict": True}, **k)); time.sleep(1); a = time.time(); r = P.call("torrents.add", {"torrentBase64": tor, "paused": False}); n = r["id"] if isinstance(r, dict) else r; P.call("torrents.addPeer", {"id": n, "addr": "10.77.0.1:23001"}); return a, n
    def relays(): return {l.split()[3] for l in proxylog().splitlines() if " associate " in l}  # the UDP ports the proxy handed out
    def direct(since): return [l for l in wire(since) if l[4] != "2" and not  # 2 = IGMP: the kernel saying it left the local-discovery group, no BITTI data
                               (l[3] == "10.9.0.1" and (l[4] == "6" and l[5] == "1080" or l[4] == "17" and l[5] in relays()))]
    a, n = fresh(1, proxyUser="boss", proxyPass="s3cret"); check("SOCKS5: download completes", wait(lambda: t(P, n)["progress"] == 1), t(P, n)); check("SOCKS5: user and password are used", "socks boss:s3cret 10.77.0.1:23001" in proxylog(), proxylog()[-300:]); check("SOCKS5: the tracker is asked through it", "socks boss:s3cret 10.77.0.1:8000" in proxylog()); check("SOCKS5: nothing goes around the proxy", not direct(a), direct(a)[:5])
    g = P.call("settings.get"); check("the password is never sent back to the app", "s3cret" not in json.dumps(g) and g["proxyPassSet"])
    a, n = fresh(2); check("HTTP proxy: download completes", wait(lambda: t(P, n)["progress"] == 1), t(P, n)); check("HTTP proxy: nothing goes around it", "http 10.77.0.1:23001" in proxylog() and not direct(a), direct(a)[:5])

    # ---- the DHT through SOCKS5 UDP ASSOCIATE, in strict mode
    dht = lambda: P.call("session.stats")["dht"]
    def listening(): return [l for l in sh("ss -Hltnup").splitlines() if "bittid" in l and l.split()[4].rsplit(":", 1)[0] not in ("127.0.0.1", "[::1]") and not l.startswith("udp")]  # loopback = the control port of the app itself
    a, n = fresh(1, proxyUser="boss", proxyPass="s3cret", dht=True, utp=True); r0 = dht()["responses"]
    check("DHT over SOCKS5: queries reach the router through the proxy", wait(lambda: "udp boss:s3cret 67.215.246.10:6881" in proxylog(), 25), proxylog()[-300:])
    check("DHT over SOCKS5: the answers come back", wait(lambda: dht()["responses"] > r0, 25), dht())
    check("DHT over SOCKS5: the download still completes", wait(lambda: t(P, n)["progress"] == 1), t(P, n))
    check("DHT over SOCKS5: no port is open to the outside", not listening(), listening())
    check("DHT over SOCKS5: nothing goes around the proxy, no name lookups either", not direct(a), direct(a)[:5])
    b = time.time(); open(ROOT + "/no-udp", "w").close(); time.sleep(12)
    check("proxy stops relaying UDP: nothing falls back to the normal line", not direct(b), direct(b)[:5]); check("proxy stops relaying UDP: the UDP socket is closed", "bittid" not in sh("ss -Huanp"), sh("ss -Huanp"))
    os.remove(ROOT + "/no-udp"); r1 = dht()["responses"]; check("proxy relays again: the DHT comes back by itself", wait(lambda: dht()["responses"] > r1, 60), dht()); check("still nothing around the proxy", not direct(a), direct(a)[:5])
    # the same detector must be able to see a leak: without a proxy the DHT does use the normal line
    c = time.time(); P.call("settings.set", {"proxyType": 0}); check("control: with the proxy off, direct DHT traffic is seen", wait(lambda: [l for l in direct(c) if l[3] == "67.215.246.10"], 25))
    P.call("settings.set", {"proxyType": 2}); time.sleep(3)

    # ---- a magnet nobody has: which web servers does BITTI ask? The proxy sees every host name. Old settings and the magnet itself both point to the cache that was taken over.
    P.call("settings.set", {"metadataCache": True}); r = P.call("torrents.add", {"paused": False, "uri": "magnet:?xt=urn:btih:" + "ab" * 20 + "&xs=http%3A%2F%2Ftracker.test%3A8000%2Fown.torrent&xs=http%3A%2F%2Fitorrents.org%2Ftorrent%2FAB.torrent"}); time.sleep(24)
    check("magnet: its own source is still used", "tracker.test:8000" in proxylog(), proxylog()[-300:]); check("magnet: itorrents.org is never asked", "itorrents" not in proxylog(), [l for l in proxylog().splitlines() if "itorrents" in l])

    # ---- a proxy name that cannot be found must not freeze anything
    a = time.time(); P.call("settings.set", {"proxyType": 1, "proxyHost": "no-such-proxy.invalid"}); slow = 0
    for _ in range(25): b = time.time(); P.call("torrents.list"); slow = max(slow, time.time() - b); time.sleep(0.2)
    check("unknown proxy name: the app stays quick", slow < 0.5, slow); check("unknown proxy name: transfers wait, nothing goes direct", P.call("settings.get")["networkBlocked"] and not [l for l in direct(a) if l[4] == "6"], P.call("settings.get")["networkStatus"])
    P.call("settings.set", {"proxyType": 0}); check("proxy off: not blocked", wait(lambda: not P.call("settings.get")["networkBlocked"], 5))

    # ---- offline mode
    P.call("settings.set", {"offline": True})
    for m, q in (("trackers.refresh", {}), ("update.check", {"url": "https://10.77.0.1/x.json", "current": "2.1.0", "platform": "android"})):
        try: P.call(m, q); e = "allowed"
        except RuntimeError as x: e = str(x)
        check("offline mode refuses " + m, "Offline mode" in e, e)
finally:
    for z in up: z.stop()
    shutil.rmtree(ROOT, True)
print("\n%d passed, %d failed" % (sum(res), len(res) - sum(res))); sys.stdout.flush(); os._exit(0 if all(res) else 1)
