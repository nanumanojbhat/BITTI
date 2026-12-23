#!/usr/bin/env python3
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
"""A pretend phone for ScreensTest: the engine with three torrents of random data, one empty, one half done, one complete. phone.py <engine> <port>; prints the key."""
import base64, os, random, shutil, sys, tempfile, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "engine")); sys.dont_write_bytecode = True
from test_daemon import Daemon
import hashlib
def benc(x):
    if isinstance(x, int): return b"i%de" % x
    if isinstance(x, str): x = x.encode()
    if isinstance(x, bytes): return b"%d:%s" % (len(x), x)
    return b"d" + b"".join(benc(k) + benc(x[k]) for k in sorted(x)) + b"e"
root = tempfile.mkdtemp(prefix="phone-"); save = root + "/save"; os.makedirs(root + "/data"); os.makedirs(save)
d = Daemon(sys.argv[1], "", root + "/data", save, int(sys.argv[2])); d.start(); d.call("settings.set", {"dht": False, "addPublicTrackers": False, "lsd": False, "minFreeMB": 0})
for name, part in (("debian-13.2.0-amd64-DVD-1.iso", 0), ("Big Buck Bunny (2008) 4K.mkv", .5), ("LibriVox - Walden by Henry David Thoreau.mp3", 1)):
    b = random.Random(name).randbytes(4 << 20); pl = 1 << 18
    if part: open(os.path.join(save, name), "wb").write(b[:int(len(b) * part)] + b"\0" * (len(b) - int(len(b) * part)))
    t = benc({"info": {"name": name, "length": len(b), "piece length": pl, "pieces": b"".join(hashlib.sha1(b[i:i + pl]).digest() for i in range(0, len(b), pl))}})
    r = d.call("torrents.add", {"torrentBase64": base64.b64encode(t).decode(), "paused": False}); d.call("torrents.recheck", {"id": r["id"] if isinstance(r, dict) else r})
time.sleep(3); print(open(root + "/data/rpc.key").read().strip(), flush=True)
while True: time.sleep(5)
