#!/usr/bin/env python3
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
"""Quit in the middle of work, many times: lookups, announces and requests are still running. Best with a sanitizer build. test_restart.py <engine> [times]"""
import os, random, sys, tempfile, threading, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_daemon import Daemon
r = tempfile.mkdtemp(prefix="bitti-restart-"); os.makedirs(r + "/d"); os.makedirs(r + "/s"); n = int(sys.argv[2]) if len(sys.argv) > 2 else 30; bad = 0
for i in range(n):
    d = Daemon(os.path.abspath(sys.argv[1]), "", r + "/d", r + "/s", 25800); d.start(); p = d.p; go = [1]
    if i == 0:
        for _ in range(4): d.call("torrents.add", {"uri": "magnet:?xt=urn:btih:%040x&tr=http://127.0.0.1:1/announce&tr=udp://127.0.0.1:2/announce" % random.getrandbits(160)})
    def hit():
        while go[0]:
            try: d.call(random.choice(["stats", "torrents.list", "settings.get"]))
            except Exception: return
    t = [threading.Thread(target=hit) for _ in range(4)]; [x.start() for x in t]; time.sleep(random.random() * 1.2); d.stop(); go[0] = 0; [x.join() for x in t]
    if p.returncode != 0: bad += 1; print("exit", i, "code", p.returncode)
print("%d restarts, %d bad" % (n, bad)); sys.exit(1 if bad else 0)
