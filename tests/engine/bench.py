#!/usr/bin/env python3
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
"""Engine throughput on this PC: one download from N seeds over loopback, everything hashed and written. Usage: bench.py build/linux/bittid [MiB] [seeds]"""
import base64, hashlib, os, shutil, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_daemon import Daemon
B, MB, N = os.path.abspath(sys.argv[1]), int((sys.argv + ["", "1024"])[2] if len(sys.argv) > 2 else 1024), int(sys.argv[3]) if len(sys.argv) > 3 else 1
def benc(x):
    if isinstance(x, int): return b"i%de" % x
    if isinstance(x, str): x = x.encode()
    if isinstance(x, bytes): return b"%d:%s" % (len(x), x)
    return b"d" + b"".join(benc(k) + benc(x[k]) for k in sorted(x)) + b"e"
R = tempfile.mkdtemp(prefix="bitti-bench-"); PL = 1 << 20; h = b""; src = R + "/bench.bin"
with open(src, "wb") as f:
    for i in range(MB): d = os.urandom(PL); f.write(d); h += hashlib.sha1(d).digest()
T = base64.b64encode(benc({"info": {"name": "bench.bin", "piece length": PL, "length": MB * PL, "pieces": h}})).decode(); D = []
try:
    for i in range(N + 1):
        b = "%s/n%d" % (R, i); os.makedirs(b + "/data"); os.makedirs(b + "/save"); d = Daemon(B, "", b + "/data", b + "/save", 23000 + 10 * i); d.start(); D.append(d); d.call("settings.set", {"dht": False, "addPublicTrackers": False, "lsd": False, "minFreeMB": 0})
        if i < N: os.link(src, b + "/save/bench.bin")
        r = d.call("torrents.add", {"torrentBase64": T, "paused": i == N}); r = r["id"] if isinstance(r, dict) else r
        if i < N:
            d.call("torrents.recheck", {"id": r}); time.sleep(1)
            while d.call("torrents.list")[0]["state"] != "seeding": time.sleep(0.3)
    for i in range(N): d.call("torrents.addPeer", {"id": r, "addr": "127.0.0.1:%d" % (23001 + 10 * i)})
    d.call("torrents.resume", {"id": r}); t0 = time.time()
    while d.call("torrents.list")[0]["progress"] < 1: time.sleep(0.05)
    s = time.time() - t0; print("%d MiB from %d seed(s) in %.1f s = %.0f MiB/s (%d CPU cores for both sides)" % (MB, N, s, MB / s, os.cpu_count()))
finally:
    for d in D: d.stop()
    shutil.rmtree(R, True)
