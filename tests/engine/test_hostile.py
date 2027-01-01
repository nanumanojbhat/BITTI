#!/usr/bin/env python3
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
"""A hostile stranger against the running engine: messages built to crash it, fill its memory or point it at the home network.
Usage: test_hostile.py <daemon-binary>"""
import base64, hashlib, os, shutil, socket, struct, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_daemon import Daemon
u32 = lambda *a: struct.pack(">" + "I" * len(a), *a); bad = []
# AddressSanitizer reserves huge shadow memory and fattens every allocation, so a byte-for-byte RSS-growth limit is meaningless under it; the liveness checks below still run.
SAN = bool(os.environ.get("ASAN_OPTIONS")) or b"__asan_init" in open(os.path.abspath(sys.argv[1]), "rb").read()
def grew(before, cap): return True if SAN else (rss() - before < cap)
def check(name, ok, detail=""):
    print(("PASS " if ok else "FAIL ") + name + (" " + str(detail) if not ok else ""), flush=True)
    if not ok: bad.append(name)
def be(v):
    if isinstance(v, int): return b"i%de" % v
    if isinstance(v, str): v = v.encode()
    if isinstance(v, bytes): return b"%d:" % len(v) + v
    if isinstance(v, list): return b"l" + b"".join(map(be, v)) + b"e"
    return b"d" + b"".join(be(k) + be(v[k]) for k in sorted(v)) + b"e"
base = tempfile.mkdtemp(prefix="bitti-hostile-"); PORT = 23900; d = Daemon(os.path.abspath(sys.argv[1]), "", base + "/d", base + "/s", PORT); os.makedirs(base + "/s"); d.start(); d.call("settings.set", {"addPublicTrackers": False, "lsd": False, "minFreeMB": 0, "encryption": 1})
content = os.urandom(200000); open(base + "/s/a.bin", "wb").write(content); PL = 16384
info = be({"length": len(content), "name": "a.bin", "piece length": PL, "pieces": b"".join(hashlib.sha1(content[i:i + PL]).digest() for i in range(0, len(content), PL)), "x": b"m" * 300000}); ih = hashlib.sha1(info).digest()
i = d.call("torrents.add", {"torrentBase64": base64.b64encode(b"d4:info" + info + b"e").decode(), "paused": False}); i = i["id"] if isinstance(i, dict) else i
def alive():
    if d.p.poll() is not None: return False
    try: d.call("ping"); return True
    except Exception: return False
def rss(): return int(next(l for l in open(f"/proc/{d.p.pid}/status") if l.startswith("VmRSS")).split()[1]) // 1024
def peer(ext=True):
    s = socket.create_connection(("127.0.0.1", PORT + 1), 10); s.sendall(b"\x13BitTorrent protocol" + bytes([0, 0, 0, 0, 0, 16 if ext else 0, 0, 4]) + ih + os.urandom(20)); got = b""
    while len(got) < 68:
        x = s.recv(68 - len(got)); got += x
        if not x: raise SystemExit("FAIL the engine closed the door: " + str(d.call("torrents.list")[0]["state"]))
    s.sendall(msg(20, b"\0" + be({"m": {"ut_metadata": 1, "lt_donthave": 3, "lt_tex": 4}, "metadata_size": len(info)}))); return s
msg = lambda k, b=b"": u32(len(b) + 1) + bytes([k]) + b
def ready():
    for _ in range(150):
        if d.call("torrents.list")[0]["state"] == "seeding": return
        time.sleep(.1)
ready()
def send(s, b):
    try: s.sendall(b); return True
    except OSError: return False

s = peer(); send(s, msg(14))
for v in (0x80000000, 0xFFFFFFFF, 0xC0000123, 13): send(s, msg(20, b"\3" + u32(v)))
time.sleep(1); check("'I do not have piece -2147483648' does not crash the engine", alive()); s.close()
if not alive(): d.stop(); d.start(); ready()

u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); u.settimeout(3); node = os.urandom(20)
for n in (0, 1, 19, 21, 900): u.sendto(be({"t": "aa", "y": "q", "q": "find_node", "a": {"id": node, "target": b"t" * n}}), ("127.0.0.1", PORT + 1))
u.sendto(be({"t": "zz", "y": "q", "q": "find_node", "a": {"id": node, "target": b"t" * 20}}), ("127.0.0.1", PORT + 1))
try: r = u.recvfrom(4096)[0]
except OSError: r = b""
check("DHT: a find_node with a target of the wrong length gets no answer, a proper one does", b"1:t2:zz" in r, r[:60]); check("DHT: engine still up", alive())

s = peer(); before = rss(); ask = msg(20, b"\1" + be({"msg_type": 0, "piece": 0})) * 500; s.settimeout(20); t0 = time.time(); sent = 0 # never reads an answer
while time.time() - t0 < 8 and sent < 400 * 500 and send(s, ask): sent += 500
time.sleep(1); check("asking 200,000 times without reading the answers does not fill the memory", alive() and grew(before, 60), (before, rss(), sent, SAN)); s.close()

s = peer(); send(s, msg(20, b"\4" + be({"added": ["http://127.0.0.1:1/a", "http://192.168.1.1/reboot", "http://localhost/x", "http://[::1]/x", "http://router/x", "http://2130706433/x", "udp://tracker.example.org:80"]}))); time.sleep(1)
tr = str(d.call("torrents.trackers", {"id": i})) if alive() else ""; check("a peer cannot add trackers inside the home network", "tracker.example.org" in tr and not any(x in tr for x in ("127.0.0.1", "192.168.1.1", "localhost", "::1", "router", "2130706433")), tr[:300]); s.close()

s = peer(); send(s, msg(20, b"\2" + b"l" + b"0:" * 1000000 + b"e")); time.sleep(1); check("a two-million-item list is not even parsed", alive() and grew(before, 60), (rss(), SAN)); s.close()
# behind a proxy the first bytes to a stranger must not be the plain BitTorrent greeting (a watcher on the path reads those)
px = socket.create_server(("127.0.0.1", 0)); px.settimeout(25); first = []
def need(c, n):
    b = b""
    while len(b) < n:
        x = c.recv(n - len(b))
        if not x: raise OSError("closed")
        b += x
    return b
def proxy():
    while not first:
        try:
            c = px.accept()[0]; c.settimeout(5); need(c, need(c, 2)[1]); c.sendall(b"\5\0"); h = need(c, 4)
            if h[1] != 1 or h[3] != 1: c.close(); continue
            to = need(c, 6); c.sendall(b"\5\0\0\1" + bytes(6))
            if to[:4] == bytes([203, 0, 113, 7]): first.append(need(c, 20))
            c.close()
        except TimeoutError: return
        except OSError: pass
import threading
th = threading.Thread(target=proxy, daemon=True); th.start()
info2 = be({"length": 40000, "name": "b.bin", "piece length": PL, "pieces": b"y" * 60})
d.call("settings.set", {"proxyType": 1, "proxyHost": "127.0.0.1", "proxyPort": px.getsockname()[1], "proxyStrict": True}); j = d.call("torrents.add", {"torrentBase64": base64.b64encode(b"d4:info" + info2 + b"e").decode(), "paused": False}); j = j["id"] if isinstance(j, dict) else j
d.call("torrents.addPeer", {"id": j, "addr": "203.0.113.7:6881"}); th.join(30)
check("behind a proxy the first hello is encrypted", bool(first) and b"BitTorrent" not in first[0], first)
d.stop(); shutil.rmtree(base, ignore_errors=True); print(f"\n{len(bad)} failed"); sys.exit(1 if bad else 0)
