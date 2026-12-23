#!/usr/bin/env python3
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
"""More than 1,024 open connections: a crowd that says hello and stays, and a real download in the middle of it. test_many.py <engine>"""
import base64, hashlib, os, random, resource, shutil, socket, sys, tempfile, time
soft, hard = resource.getrlimit(resource.RLIMIT_NOFILE); resource.setrlimit(resource.RLIMIT_NOFILE, (min(hard, 8192), hard))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_daemon import Daemon
BIN = os.path.abspath(sys.argv[1]); ROOT = tempfile.mkdtemp(prefix="bitti-many-"); PL = 65536; res = []; up = []
def check(n, ok, d=""): res.append(bool(ok)); print(("PASS " if ok else "FAIL ") + n + ("" if ok else "   " + str(d)), flush=True)
def benc(x):
    if isinstance(x, int): return b"i%de" % x
    if isinstance(x, str): x = x.encode()
    if isinstance(x, bytes): return b"%d:%s" % (len(x), x)
    return b"d" + b"".join(benc(k) + benc(x[k]) for k in sorted(x)) + b"e"
def make(name, n):
    b = random.Random(name).randbytes(n * PL); i = {"name": name, "length": len(b), "piece length": PL, "pieces": b"".join(hashlib.sha1(b[k:k + PL]).digest() for k in range(0, len(b), PL))}
    return base64.b64encode(benc({"info": i})).decode(), hashlib.sha1(benc(i)).digest(), b
def node(n, port):
    b = os.path.join(ROOT, n); os.makedirs(b + "/data"); os.makedirs(b + "/save"); d = Daemon(BIN, "", b + "/data", b + "/save", port); d.start(); up.append(d)
    d.call("settings.set", {"dht": False, "addPublicTrackers": False, "lsd": False, "minFreeMB": 0, "maxPeersGlobal": 2000, "maxPeersPerTorrent": 400}); return d
def st(d, i): return next(x for x in d.call("torrents.list") if x["id"] == i)
def rid(r): return r["id"] if isinstance(r, dict) else r
def cpu(d): f = open("/proc/%d/stat" % d.p.pid).read().rsplit(")", 1)[1].split(); return (int(f[11]) + int(f[12])) / os.sysconf("SC_CLK_TCK")
crowd = []
try:
    S = node("S", 27000); tors = [make("crowd%d.bin" % k, 40) for k in range(4)]
    for tor, ih, data in tors:
        open(S.save + "/crowd%d.bin" % tors.index((tor, ih, data)), "wb").write(data); S.call("torrents.recheck", {"id": rid(S.call("torrents.add", {"torrentBase64": tor, "paused": False}))})
    end = time.time() + 30
    while time.time() < end and not all(x["state"] == "seeding" for x in S.call("torrents.list")): time.sleep(.3)
    for k in range(1400):
        s = socket.create_connection(("127.0.0.1", 27001), 5); s.sendall(b"\x13BitTorrent protocol" + bytes(5) + b"\x10\0\x05" + tors[k % 4][1] + b"-XX0001-%012d" % k + b"\0\0\0\1\x0f"); crowd.append(s)
        if k % 50 == 49: time.sleep(.05)
    ok = 0
    for s in crowd:
        s.settimeout(5)
        try: ok += s.recv(68)[:20] == b"\x13BitTorrent protocol"
        except OSError: pass
    fds = len(os.listdir("/proc/%d/fd" % S.p.pid)); check("1,400 people get an answer", ok == 1400, ok); check("the engine really holds more than 1,024 sockets", fds > 1400, fds)
    L = node("L", 27010); i = rid(L.call("torrents.add", {"torrentBase64": tors[0][0], "paused": False})); L.call("torrents.addPeer", {"id": i, "addr": "127.0.0.1:27001"}); end = time.time() + 40
    while time.time() < end and st(L, i)["progress"] < 1: time.sleep(.2)
    time.sleep(1); check("a newcomer downloads in the middle of the crowd", open(L.save + "/crowd0.bin", "rb").read() == tors[0][2], st(L, i)["progress"])
    c0 = cpu(S); time.sleep(10); print("     idle with 1,400 connections: %.1f%% of one core" % ((cpu(S) - c0) * 10))
    [s.close() for s in crowd]; time.sleep(4); fds = len(os.listdir("/proc/%d/fd" % S.p.pid)); check("everybody leaves, no socket is left behind", fds < 100, fds)
finally:
    for d in up: d.stop()
    shutil.rmtree(ROOT, True)
print("\n%d passed, %d failed" % (sum(res), len(res) - sum(res))); sys.exit(0 if res and all(res) else 1)
