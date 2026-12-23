#!/usr/bin/env python3
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
"""One minute in the real world: BITTI joins the public swarm of Sintel (Blender Foundation, CC BY 3.0). Usage: real_swarm.py <bittid or BITTI.exe> [appdata]
A report, not a pass/fail test: the public internet has good and bad days."""
import collections, json, os, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
M = "magnet:?xt=urn:btih:08ada5a7a6183aae1e09d831df6748d566095a10&dn=Sintel"
if sys.argv[1].lower().endswith(".exe"):
    import urllib.request
    def b(x): return b"i%de" % x if isinstance(x, int) else b"%d:%s" % (len(x.encode()), x.encode()) if isinstance(x, str) else b"d" + b"".join(b(k) + b(x[k]) for k in sorted(x)) + b"e"
    d = os.path.join(sys.argv[2], "BITTI"); os.makedirs(d, exist_ok=True); open(os.path.join(d, "settings.dat"), "wb").write(b({"dir": tempfile.mkdtemp(), "ask": 0, "rpc": 1, "rpcp": 8765, "apik": "ci-only", "x": {"defapp_day": "1", "auto_update": "0"}})); p = subprocess.Popen([sys.argv[1]])
    def call(m, a=None): r = json.loads(urllib.request.urlopen(urllib.request.Request("http://127.0.0.1:8765/rpc", json.dumps({"jsonrpc": "2.0", "id": 1, "method": m, "params": a or {}}).encode(), {"X-Api-Key": "ci-only"}), timeout=20).read()); return r["result"]
else:
    from test_daemon import Daemon
    r = tempfile.mkdtemp(); os.makedirs(r + "/d"); os.makedirs(r + "/s"); D = Daemon(os.path.abspath(sys.argv[1]), "", r + "/d", r + "/s", 21700); D.start(); p = D.p; call = D.call
for _ in range(60):
    try: call("ping"); break
    except Exception: time.sleep(0.5)
i = call("torrents.add", {"uri": M})["id"]; t0 = time.time(); meta = None; best = 0; seen = collections.Counter()
while time.time() - t0 < 75:
    time.sleep(3); x = call("torrents.list")[0]; best = max(best, x["dlRate"]); meta = meta or (x["state"] != "metadata" and time.time() - t0)
    for q in call("torrents.peers", {"id": i}): seen[(q["transport"], q["addr"])] += 1
    if x["progress"] >= 0.9999: break
x = call("torrents.list")[0]; print("file list after %s, %.1f%% of %.0f MB in %.0f s, best %.1f MB/s" % ("%.0f s" % meta if meta else "never", x["progress"] * 100, x["size"] / 1e6, time.time() - t0, best / 1e6)); print("peers by transport:", dict(collections.Counter(k[0] for k in seen)))
for t in call("torrents.trackers", {"id": i}):
    if t["url"].startswith("ws"): print(t["url"], "|", t["status"], "| working" if t["working"] else "", t["seeds"], t["leechers"])
print("doctor:", json.dumps(call("torrents.doctor", {"id": i}))[:300]); p.kill()
