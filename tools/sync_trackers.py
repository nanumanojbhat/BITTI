#!/usr/bin/env python3
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
"""Collect public tracker lists from other projects, knock on every door, and write the ones that answer: sync_trackers.py <out-dir>
Only a protocol greeting is sent (BEP 15 connect, or an announce for a random hash without a port). Output: trackers.txt (fastest first), report.json."""
import asyncio, json, os, random, re, ssl, struct, sys, time, urllib.parse, urllib.request
R = "https://raw.githubusercontent.com/"
SOURCES = {
    "ngosang/trackerslist": [R + "ngosang/trackerslist/master/trackers_all.txt"],
    "XIU2/TrackersListCollection": [R + "XIU2/TrackersListCollection/master/all.txt"],
    "hezhijie0327/Trackerslist": [R + "hezhijie0327/Trackerslist/main/trackerslist_tracker.txt"],
    "DeSireFire/animeTrackerList": [R + "DeSireFire/animeTrackerList/master/AT_all.txt"],
    "newtrackon.com": ["https://newtrackon.com/api/stable"],
    "cf.trackerslist.com": ["https://cf.trackerslist.com/all.txt"],
}
here = os.path.dirname(os.path.abspath(__file__)); out = sys.argv[1]; os.makedirs(out, exist_ok=True)
OK = re.compile(r"^(udp|https?)://(\[[0-9a-f:]+\]|[a-z0-9.-]+)(:\d{1,5})?/announce$", re.I)
def clean(u):
    u = u.strip().strip('"').lower() if len(u) < 200 else ""
    if not OK.match(u): return None  # no passkeys, no odd paths
    h = urllib.parse.urlsplit(u).hostname or ""
    if h in ("localhost",) or re.match(r"^(0|10|127|169\.254|192\.168|172\.(1[6-9]|2\d|3[01]))\.", h): return None
    return u
def get(u): return urllib.request.urlopen(urllib.request.Request(u, headers={"User-Agent": "BITTI tracker sync"}), timeout=30).read(4 << 20).decode("utf-8", "replace")
found, report = {}, {"sources": {}}
for name, urls in SOURCES.items():
    n = 0
    for u in urls:
        try:
            for x in re.split(r"[\s,]+", get(u)):
                c = clean(x)
                if c: found.setdefault(c, set()).add(name); n += 1
        except Exception as e: report["sources"][name] = "failed: " + str(e)[:80]
    if n: report["sources"][name] = n
for x in re.findall(r'"([a-z]+://[^"]+)"', open(os.path.join(here, "..", "engine", "trackers_builtin.inc")).read() + open(os.path.join(here, "..", "engine", "engine_extra.cpp")).read()):
    c = clean(x)
    if c: found.setdefault(c, set()).add("built in")
class U(asyncio.DatagramProtocol):
    def __init__(s): s.f = asyncio.get_running_loop().create_future()
    def datagram_received(s, d, a):
        if not s.f.done(): s.f.set_result(d)
    def error_received(s, e):
        if not s.f.done(): s.f.set_exception(e)
async def udp(h, p):
    t, pr = await asyncio.wait_for(asyncio.get_running_loop().create_datagram_endpoint(U, remote_addr=(h, p)), 8)
    try:
        for wait in (2.5, 4):
            tid = random.getrandbits(32); t.sendto(struct.pack(">QII", 0x41727101980, 0, tid))
            try: d = await asyncio.wait_for(asyncio.shield(pr.f), wait)
            except asyncio.TimeoutError: continue
            return len(d) >= 16 and struct.unpack(">I", d[:4])[0] == 0
        return False
    finally: t.close()
def http(u):
    q = u + "?info_hash=" + urllib.parse.quote(os.urandom(20)) + "&peer_id=-BZ0000-" + "".join(random.choices("0123456789", k=12)) + "&port=1&uploaded=0&downloaded=0&left=0&compact=1&numwant=0&event=stopped"
    b = urllib.request.urlopen(urllib.request.Request(q, headers={"User-Agent": "BITTI tracker sync"}), timeout=8).read(4096); return b[:1] == b"d" and (b"interval" in b or b"failure reason" in b)
async def probe(u, sem):
    async with sem:
        t0 = time.time(); x = urllib.parse.urlsplit(u)
        try: ok = await udp(x.hostname, x.port or 80) if x.scheme == "udp" else await asyncio.wait_for(asyncio.to_thread(http, u), 12)
        except Exception: ok = False
        return u, ok, time.time() - t0
async def main():
    sem = asyncio.Semaphore(150); return await asyncio.gather(*(probe(u, sem) for u in found))
got = asyncio.run(main()); alive = sorted(((t, u) for u, ok, t in got if ok)); report.update(checked=len(got), alive=len(alive), at=time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()))
print(json.dumps(report, indent=1))
if len(alive) < 20: sys.exit("too few answers: keeping yesterday's list")
# trackers that several projects list come first, then by answer time
alive.sort(key=lambda x: (-min(3, len(found[x[1]] - {"built in"})), x[0]))
open(os.path.join(out, "trackers.txt"), "w").write("".join(u + "\n" for _, u in alive)); json.dump(report, open(os.path.join(out, "report.json"), "w"), indent=1)
