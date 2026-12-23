#!/usr/bin/env python3
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
"""Hybrid (v1 + v2) torrents against another engine: libtorrent (pip install libtorrent). Loopback only.
Usage: test_hybrid.py build/linux/bittid"""
import base64, binascii, http.server, os, random, shutil, socket, struct, sys, tempfile, threading, time, urllib.parse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import libtorrent as lt
from test_daemon import Daemon

BIN = os.path.abspath(sys.argv[1]); ROOT = tempfile.mkdtemp(prefix="bitti-hybrid-"); res = []; up = []; random.seed(5)
seen, answer = [], {}          # announces the tracker got: (hash, port, event); peers it hands out per hash


def check(name, ok, detail=""): res.append(bool(ok)); print(("PASS " if ok else "FAIL ") + name + ("" if ok else "   " + str(detail)), flush=True)
def wait(f, secs=40):
    end = time.time() + secs
    while time.time() < end:
        try:
            if f(): return True
        except Exception: pass
        time.sleep(0.25)
    return False


class Tracker(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        q = {k: urllib.parse.unquote_to_bytes(v) for k, v in (x.split("=", 1) for x in self.path.split("?", 1)[1].split("&") if "=" in x)}
        h = q["info_hash"].hex(); seen.append((h, int(q["port"]), q.get("event", b"").decode())); p = b"".join(socket.inet_aton("127.0.0.1") + struct.pack(">H", x) for x in answer.get(h, []))
        self.send_response(200); self.end_headers(); self.wfile.write(b"d8:intervali60e5:peers%d:%se" % (len(p), p))
    def log_message(self, *a): pass


def node(name, port):
    b = os.path.join(ROOT, name); os.makedirs(b + "/data"); os.makedirs(b + "/save"); d = Daemon(BIN, "", b + "/data", b + "/save", port); d.start(); up.append(d)
    d.call("settings.set", {"dht": False, "addPublicTrackers": False, "lsd": False, "minFreeMB": 0}); return d
def t(d, i): return next(x for x in d.call("torrents.list") if x["id"] == i)
def add(d, **k): r = d.call("torrents.add", dict({"paused": False}, **k)); return r["id"] if isinstance(r, dict) else r
def same(p): return all(open(os.path.join(p, n), "rb").read() == b for n, b in files)
def session(port): return lt.session({"listen_interfaces": "127.0.0.1:%d" % port, "enable_dht": False, "enable_lsd": False, "enable_upnp": False, "enable_natpmp": False, "allow_multiple_connections_per_ip": True})


try:
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Tracker); threading.Thread(target=srv.serve_forever, daemon=True).start(); turl = "http://127.0.0.1:%d/announce" % srv.server_port
    src = ROOT + "/src/Mix"; os.makedirs(src); files = [("a.bin", random.randbytes(900001)), ("b.txt", b"hello"), ("c.bin", random.randbytes(2500000))]
    for n, b in files: open(os.path.join(src, n), "wb").write(b)
    fs = lt.file_storage(); lt.add_files(fs, src); ct = lt.create_torrent(fs, 65536); ct.add_tracker(turl); lt.set_piece_hashes(ct, ROOT + "/src"); raw = lt.bencode(ct.generate())
    ti = lt.torrent_info(lt.bdecode(raw)); v1 = str(ti.info_hashes().v1); v2 = str(ti.info_hashes().v2); v2s = v2[:40]; check("test torrent is a hybrid", ti.info_hashes().has_v1() and ti.info_hashes().has_v2())
    S = session(24901); hs = S.add_torrent({"ti": ti, "save_path": ROOT + "/src", "trackers": []}); wait(lambda: hs.status().is_seeding)

    answer[v2s] = [24901]          # the other engine can only be found in the v2 swarm
    A = node("A", 24910); a = add(A, torrentBase64=base64.b64encode(raw).decode())
    check("announces to both swarms", wait(lambda: {h for h, p, e in seen if p == 24911} == {v1, v2s}), seen)
    check("a peer found only in the v2 swarm delivers everything", wait(lambda: t(A, a)["progress"] == 1), t(A, a)); time.sleep(1); check("files are identical", same(A.save + "/Mix"))
    m = A.call("torrents.magnet", {"id": a}); m = m if isinstance(m, str) else m.get("magnet", str(m)); check("magnet link carries both hashes", "urn:btih:" + v1 in m.lower() and "urn:btmh:1220" + v2 in m.lower(), m)

    L = session(24902); p = lt.parse_magnet_uri("magnet:?xt=urn:btmh:1220" + v2); p.save_path = ROOT + "/lt"; os.makedirs(p.save_path); hl = L.add_torrent(p); hl.connect_peer(("127.0.0.1", 24911))
    check("serves a peer that only knows the v2 hash", wait(lambda: hl.status().is_seeding), str(hl.status().state)); check("its files are identical", same(ROOT + "/lt/Mix"))

    B = node("B", 24920); b = add(B, uri="magnet:?xt=urn:btmh:1220" + v2 + "&x.pe=127.0.0.1:24901")
    check("v2-only magnet of a hybrid torrent completes", wait(lambda: t(B, b)["progress"] == 1 and t(B, b)["state"] == "seeding"), t(B, b)); time.sleep(1); check("its files are identical too", same(B.save + "/Mix"))
    check("and it is listed under the v1 hash from then on", t(B, b)["hash"].lower() == v1, t(B, b)["hash"])
    B.stop(); B.start(); check("it is still complete after a restart", wait(lambda: len(B.call("torrents.list")) == 1 and B.call("torrents.list")[0]["progress"] == 1, 15), B.call("torrents.list"))
    same_id = lambda **k: B.call("torrents.add", dict({"paused": False}, **k)); same_id(uri="magnet:?xt=urn:btmh:1220" + v2); same_id(uri="magnet:?xt=urn:btih:" + v1); same_id(torrentBase64=base64.b64encode(raw).decode()); check("the same torrent under either hash is one entry", len(B.call("torrents.list")) == 1)

    C = node("C", 24930); c = add(C, uri="magnet:?xt=urn:btih:" + v1 + "&xt=urn:btmh:1220" + v2 + "&tr=" + urllib.parse.quote(turl, "")); check("magnet with both hashes completes through the v2 swarm", wait(lambda: t(C, c)["progress"] == 1), t(C, c))
    D = node("D", 24940); d = add(D, uri="magnet:?xt=urn:btih:" + v1 + "&xt=urn:btmh:1220" + "ab" * 32 + "&x.pe=127.0.0.1:24901"); check("a false v2 hash in a magnet is dropped", wait(lambda: t(D, d)["progress"] == 1) and "abab" not in str(D.call("torrents.magnet", {"id": d})))

    pv = lt.create_torrent(fs, 65536); pv.add_tracker(turl); pv.set_priv(True); lt.set_piece_hashes(pv, ROOT + "/src"); praw = lt.bencode(pv.generate()); pi = lt.torrent_info(lt.bdecode(praw)); pv2 = str(pi.info_hashes().v2)[:40]
    add(D, torrentBase64=base64.b64encode(praw).decode()); check("a private hybrid announces only its v1 hash", wait(lambda: any(h == str(pi.info_hashes().v1) for h, _, _ in seen)) and not time.sleep(2) and not any(h == pv2 for h, _, _ in seen))
finally:
    for z in up: z.stop()
    shutil.rmtree(ROOT, True)
print("\n%d passed, %d failed" % (sum(res), len(res) - sum(res))); sys.stdout.flush(); os._exit(0 if all(res) else 1)
