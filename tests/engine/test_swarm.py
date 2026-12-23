#!/usr/bin/env python3
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
"""Real transfers between several engines on this PC (loopback only): finish line, speed doctor, parcels, fake guard, drive and space guards.
Usage: test_swarm.py build/linux/bittid"""
import base64, hashlib, os, random, shutil, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_daemon import Daemon

BIN = os.path.abspath(sys.argv[1]); ROOT = tempfile.mkdtemp(prefix="bitti-swarm-"); PL = 65536
random.seed(7); res = []; up = []


def check(name, ok, detail=""):
    res.append(bool(ok)); print(("PASS " if ok else "FAIL ") + name + ("" if ok else "   " + str(detail)), flush=True)


def benc(x):
    if isinstance(x, int): return b"i%de" % x
    if isinstance(x, str): x = x.encode()
    if isinstance(x, bytes): return b"%d:%s" % (len(x), x)
    if isinstance(x, list): return b"l" + b"".join(map(benc, x)) + b"e"
    return b"d" + b"".join(benc(k) + benc(x[k]) for k in sorted(x)) + b"e"


def make(name, files, base):
    d = os.path.join(base, name); data = b""; fl = []
    for n, b in files: os.makedirs(os.path.dirname(os.path.join(d, n)) or d, exist_ok=True); open(os.path.join(d, n), "wb").write(b); data += b; fl.append({"length": len(b), "path": n.split("/")})
    info = {"name": name, "piece length": PL, "files": fl, "pieces": b"".join(hashlib.sha1(data[i:i + PL]).digest() for i in range(0, len(data), PL))}
    return base64.b64encode(benc({"info": info})).decode(), hashlib.sha1(benc(info)).hexdigest(), d


def node(name, port, save=None):
    b = os.path.join(ROOT, name); s = save or os.path.join(b, "save"); os.makedirs(b + "/data", exist_ok=True); os.makedirs(s, exist_ok=True)
    d = Daemon(BIN, "", b + "/data", s, port); d.start(); up.append(d); d.call("settings.set", {"dht": False, "addPublicTrackers": False, "lsd": False, "minFreeMB": 0}); return d


def t(d, i): return next(x for x in d.call("torrents.list") if x["id"] == i)


def wait(f, secs=40):
    end = time.time() + secs
    while time.time() < end:
        try:
            if f(): return True
        except Exception: pass
        time.sleep(0.3)
    return False


def add(d, tor, **k): r = d.call("torrents.add", dict({"torrentBase64": tor, "paused": False}, **k)); return r["id"] if isinstance(r, dict) else r


blob = lambda n: random.Random(n).randbytes(n)
def tree(p): return {os.path.relpath(os.path.join(r, f), p): hashlib.sha256(open(os.path.join(r, f), "rb").read()).hexdigest() for r, _, fs in os.walk(p) for f in fs}
def link(a, i, port): a.call("torrents.addPeer", {"id": i, "addr": "127.0.0.1:%d" % (port + 1)})

try:
    files = [("one.bin", blob(20 * PL)), ("two.bin", blob(20 * PL + 777)), ("three.bin", blob(20 * PL))]
    tor, ih, src = make("Demo", files, ROOT + "/src")
    S = node("S", 21000); shutil.copytree(src, S.save + "/Demo"); s = add(S, tor); S.call("torrents.recheck", {"id": s})
    check("seed verifies existing data", wait(lambda: t(S, s)["state"] == "seeding"), t(S, s))

    A = node("A", 21010); a = add(A, tor); link(A, a, 21000)
    check("plain download completes", wait(lambda: t(A, a)["progress"] == 1), t(A, a)); time.sleep(1)
    check("downloaded files are identical", tree(A.save + "/Demo") == tree(src))

    # P: everything except pieces 25 and 26 (inside two.bin)
    P = node("P", 21020); shutil.copytree(src, P.save + "/Demo")
    with open(P.save + "/Demo/two.bin", "r+b") as f: f.seek(5 * PL); f.write(b"\0" * (2 * PL))
    p = add(P, tor); P.call("torrents.recheck", {"id": p}); wait(lambda: t(P, p)["havePieces"] == 59)
    check("partial copy misses exactly two pieces", t(P, p)["havePieces"] == t(P, p)["numPieces"] - 2, t(P, p)["havePieces"])
    L = node("L", 21030); l = add(L, tor); link(L, l, 21020)
    wait(lambda: t(L, l)["havePieces"] == t(L, l)["numPieces"] - 2); time.sleep(1.5); x = t(L, l)
    check("finish line: two pieces nobody has", x["missNobody"] == 2 and 0.9 < x["reach"] < 1, (x["missNobody"], x["reach"]))
    check("finish line: sentence", "2 pieces are with none" in x["finishText"], x["finishText"])
    check("finish line: map marks the gap", len(x["map"]) == 64 and any(c in "ABCDEFGHIJ" for c in x["map"]), x["map"])
    v = [f["verdict"] for f in L.call("torrents.files", {"id": l})]; check("finish line: per file verdict", v == [1, 3, 1], v)

    need = L.call("pieces.need", {"id": l}); par = ROOT + "/x.bittiparcel"
    check("parcel export writes the two pieces", S.call("pieces.export", {"need": need, "path": par})["pieces"] == 2)
    raw = bytearray(open(par, "rb").read()); raw[41 + 8 + 100] ^= 1; open(par + "2", "wb").write(raw)
    r = L.call("pieces.import", {"path": par + "2"}); check("parcel: damaged piece rejected, good one kept", r["pieces"] == 1 and "damaged" in r["note"], r)
    check("parcel completes the download", L.call("pieces.import", {"path": par})["pieces"] == 1 and wait(lambda: t(L, l)["progress"] == 1), t(L, l)); time.sleep(1)
    check("parcel result is identical", tree(L.save + "/Demo") == tree(src))
    check("rescued pieces reach the partial peer", wait(lambda: t(P, p)["progress"] == 1), t(P, p)["progress"])
    for bad in (b"", b"BITTIPARCEL1\n", bytes(raw[:60]), b"x" * 5000):
        open(par + "3", "wb").write(bad); 
        try: L.call("pieces.import", {"path": par + "3"}); ok = False
        except RuntimeError: ok = True
        check("parcel: junk of %d bytes refused" % len(bad), ok)

    big, _, bsrc = make("Big", [("big.bin", blob(400 * PL))], ROOT + "/src"); shutil.copytree(bsrc, S.save + "/Big"); b = add(S, big); S.call("torrents.recheck", {"id": b}); wait(lambda: t(S, b)["state"] == "seeding")
    g = add(A, big); A.call("torrents.setLimits", {"id": g, "dlKiB": 200}); link(A, g, 21000); time.sleep(36); q = A.call("torrents.doctor", {"id": g})
    check("speed doctor names the user's limit", q["cause"] == "limit" and q["mine"], q); check("speed doctor shares add up", 98 <= sum(z["pct"] for z in q["shares"]) <= 102, q["shares"])
    w = S.call("torrents.lastCopy", {"id": b}); check("last copy warning", w["warn"] and "full copy" in w["text"], w)
    G = node("G", 21040); gi = add(G, big); G.call("torrents.setLimits", {"id": gi, "dlKiB": 5}); time.sleep(31); q = G.call("torrents.doctor", {"id": gi}); check("speed doctor: no peers", q["cause"] == "no_peers", q)

    late, _, lsrc = make("Late", [("l.bin", blob(30 * PL))], ROOT + "/src"); H = node("H", 21060); shutil.copytree(lsrc, H.save + "/Late"); h = add(H, late); H.call("torrents.recheck", {"id": h}); wait(lambda: t(H, h)["state"] == "seeding"); H.stop()
    k = add(A, late); link(A, k, 21060); time.sleep(8); H.start(); t0 = time.time(); ok = wait(lambda: t(A, k)["progress"] == 1, 40); check("a peer that comes online late is found within 20 s", ok and time.time() - t0 < 20, round(time.time() - t0, 1))

    fake, _, fsrc = make("Film", [("film.mkv", b"MZ\x90\0" + blob(60 * PL))], ROOT + "/src"); shutil.copytree(fsrc, S.save + "/Film"); f = add(S, fake); S.call("torrents.recheck", {"id": f}); wait(lambda: t(S, f)["state"] == "seeding")
    k = add(A, fake); A.call("torrents.setLimits", {"id": k, "dlKiB": 400}); link(A, k, 21000); check("fake guard stops a program named .mkv", wait(lambda: t(A, k)["reality"] == 3 and t(A, k)["state"] == "paused"), t(A, k)["realityText"])
    A.call("torrents.resume", {"id": k}); check("fake guard respects the user's decision", wait(lambda: t(A, k)["progress"] == 1, 30), t(A, k)["state"])
    dbl, _, _ = make("Dbl", [("film.mp4.exe", blob(PL))], ROOT + "/src"); k = add(A, dbl); time.sleep(1.5); check("fake guard: film.mp4.exe stopped before any byte", t(A, k)["state"] == "paused" and t(A, k)["reality"] == 3, t(A, k))

    # super seeding: one full copy, four people who know each other, a slow uplink. Compare what the seed had to send with and without it.
    def spread(on, base):
        tr, _, src2 = make("Sup%d" % on, [("s.bin", blob(160 * PL + on))], ROOT + "/src"); Z = node("Z%d" % on, base); shutil.copytree(src2, Z.save + "/Sup%d" % on); z = add(Z, tr); Z.call("torrents.recheck", {"id": z}); wait(lambda: t(Z, z)["state"] == "seeding")
        if on: Z.call("torrents.setSuperSeed", {"id": z, "on": True})
        now = t(Z, z).get("superNow"); Z.call("torrents.setLimits", {"id": z, "ulKiB": 700}); N = [node("Z%d%d" % (on, k), base + 10 + 10 * k) for k in range(4)]; I = [add(n, tr) for n in N]
        for k in range(4): link(N[k], I[k], base); [link(N[k], I[k], base + 10 + 10 * j) for j in range(k)]
        done = wait(lambda: all(t(n, i)["progress"] == 1 for n, i in zip(N, I)), 120); time.sleep(1.5); same = all(tree(n.save + "/Sup%d" % on) == tree(src2) for n in N); x = t(Z, z); up_ = x["uploaded"] / (160 * PL); [n.stop() for n in N]; Z.stop(); return done and same, up_, now, x
    ok1, u1, n1, x1 = spread(1, 21100); ok0, u0, n0, _ = spread(0, 21200); print("     seed sent %.2f copies with super seeding, %.2f without" % (u1, u0))
    check("super seeding: everybody finishes, files identical", ok1 and ok0); check("super seeding: at work while it is the only full copy", n1 is True and not n0); check("super seeding: about one copy leaves the seed", u1 < 1.5 and u1 < u0 + 0.05, (u1, u0))
    check("super seeding: stops once another full copy exists", x1["superSeed"] and not x1["superNow"], (x1["superSeed"], x1["superNow"]))
    lone, _, lsrc = make("Lone", [("l.bin", blob(60 * PL))], ROOT + "/src"); shutil.copytree(lsrc, S.save + "/Lone"); q = add(S, lone); S.call("torrents.recheck", {"id": q}); wait(lambda: t(S, q)["state"] == "seeding"); S.call("torrents.setSuperSeed", {"id": q, "on": True}); g = add(A, lone); link(A, g, 21000); t0 = time.time()
    check("super seeding: a single downloader is not kept waiting", wait(lambda: t(A, g)["progress"] == 1, 30), t(A, g)["progress"])

    A.call("settings.set", {"excludeRegex": r"(?i)\.(txt|lnk)$|sample"}); ex, _, _ = make("Ex", [("a.bin", blob(PL)), ("READ.TXT", blob(500)), ("Sample/x.bin", blob(900))], ROOT + "/src"); k = add(A, ex)
    pr = [z["priority"] for z in A.call("torrents.files", {"id": k})]; check("exclude pattern with (?i) works", pr[0] > 0 and pr[1:] == [0, 0], pr)

    A.call("settings.set", {"minFreeMB": 1000000}); k = add(A, make("Sp", [("s.bin", blob(5 * PL))], ROOT + "/src")[0]); check("space guard holds and says why", wait(lambda: t(A, k)["state"] == "queued" and "more free space" in t(A, k)["waitWhy"], 12), t(A, k)["waitWhy"])
    A.call("settings.set", {"minFreeMB": 0}); check("space guard lets go", wait(lambda: t(A, k)["state"] == "downloading", 12), t(A, k)["state"])

    mnt = "/mnt/bitti-usb-%d" % os.getpid(); os.makedirs(mnt); D = node("D", 21050, mnt + "/dl"); d = add(D, tor); link(D, d, 21000); wait(lambda: t(D, d)["progress"] == 1); time.sleep(1); D.stop(); os.rename(mnt, mnt + "-away")
    D.start(); time.sleep(4); x = t(D, d); check("missing drive: map kept, reason shown", x["havePieces"] == x["numPieces"] and "Waiting for" in x["waitWhy"], (x["havePieces"], x["waitWhy"], x["state"]))
    os.rename(mnt + "-away", mnt); check("drive back: seeding again without a recheck", wait(lambda: t(D, d)["state"] == "seeding", 15), t(D, d)["state"])
    os.rename(mnt, mnt + "-away"); check("drive pulled while running", wait(lambda: "Waiting for" in t(D, d)["waitWhy"], 12)); os.rename(mnt + "-away", mnt); check("drive back again", wait(lambda: t(D, d)["state"] == "seeding", 15)); shutil.rmtree(mnt, True)
finally:
    for z in up: z.stop()
    shutil.rmtree(ROOT, True)
print("\n%d passed, %d failed" % (sum(res), len(res) - sum(res))); sys.exit(0 if all(res) else 1)
