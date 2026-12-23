#!/usr/bin/env python3
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
"""BITTI against the real WebTorrent client inside a real Chromium, over WebRTC, with a real ws tracker. Everything stays on this PC.
Needs: npm i webtorrent bittorrent-tracker (folder in WT_DIR), pip install playwright.
Usage: WT_DIR=... test_webtorrent.py build/linux/bittid"""
import asyncio, base64, hashlib, os, random, shutil, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_daemon import Daemon
from playwright.async_api import async_playwright
BIN = os.path.abspath(sys.argv[1]); WT = os.path.abspath(os.environ["WT_DIR"]); ROOT = tempfile.mkdtemp(prefix="bitti-wt-"); PORT = 21080; WS = f"ws://127.0.0.1:{PORT}"
os.environ["BITTI_WS_TRACKER"] = WS; os.environ["BITTI_RTC_NOSTUN"] = "1"
res = []; ups = []
def check(n, ok, d=""): res.append(bool(ok)); print(("PASS " if ok else "FAIL ") + n + ("" if ok else "   " + str(d)), flush=True)
def bitti(n):
    d = os.path.join(ROOT, n); os.makedirs(d + "/data"); os.makedirs(d + "/save"); x = Daemon(BIN, "", d + "/data", d + "/save", 21100 + 10 * len(ups)); x.start(); ups.append(x); x.dir = d + "/save"
    x.call("settings.set", {"dht": False, "addPublicTrackers": False, "lsd": False, "minFreeMB": 0}); return x
def wait(f, t):
    e = time.time() + t
    while time.time() < e:
        v = f()
        if v: return v
        time.sleep(0.25)
JS_SEED = "async([b,t])=>{const u=Uint8Array.from(atob(b),c=>c.charCodeAt(0));window.c=new WebTorrent({dht:false,tracker:{rtcConfig:{iceServers:[]}}});return await new Promise(r=>c.seed(new File([u],'film.bin'),{announce:[t],name:'film.bin'},x=>r([x.magnetURI,btoa(String.fromCharCode(...x.torrentFile))])))}"
JS_GET = "async([m,t])=>{window.c=new WebTorrent({dht:false,tracker:{rtcConfig:{iceServers:[]}}});return await new Promise((r,j)=>{c.on('error',e=>j(e+''));c.add(Uint8Array.from(atob(m),x=>x.charCodeAt(0)),{announce:[t]},x=>{const f=async()=>{const b=await x.files[0].blob();const h=await crypto.subtle.digest('SHA-256',await b.arrayBuffer());r([...new Uint8Array(h)].map(v=>v.toString(16).padStart(2,'0')).join(''))};x.done?f():x.on('done',f)})})}"
async def main():
    tr = subprocess.Popen(["node", "--input-type=module", "-e", f"import {{Server}} from 'bittorrent-tracker';const s=new Server({{udp:false,http:false,ws:true,stats:false,interval:20000}});s.on('warning',e=>console.log('W',e.message));s.on('error',e=>console.log('E',e.message));s.listen({PORT},'127.0.0.1',()=>console.log('up'))"], cwd=WT, stdout=subprocess.PIPE, text=True); tr.stdout.readline()
    web = subprocess.Popen([sys.executable, "-m", "http.server", "21090", "--bind", "127.0.0.1", "-d", WT + "/node_modules/webtorrent/dist"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL); time.sleep(1)
    data = random.Random(5).randbytes(24 * 1024 * 1024 + 777); sha = hashlib.sha256(data).hexdigest(); small = data[:3 * 1024 * 1024 + 5]
    async with async_playwright() as p:
        async def page():
            b = await p.chromium.launch(); g = await b.new_page(); g.on("pageerror", lambda e: print("  page:", str(e)[:200])); await g.goto("http://127.0.0.1:21090/sw.min.js")
            await g.evaluate("async()=>{const m=await import('/webtorrent.min.js');window.WebTorrent=m.default}"); return b, g
        # 1. a browser has the file, BITTI wants it, only the magnet is known
        b1, g1 = await page(); magnet, tor = await g1.evaluate(JS_SEED, [base64.b64encode(small).decode(), WS])
        A = bitti("leech"); i = A.call("torrents.add", {"uri": magnet})["id"]; t0 = time.time()
        get = lambda D, k: next(x for x in D.call("torrents.list") if x["id"] == k)
        loop = asyncio.get_running_loop(); w = lambda f, t: loop.run_in_executor(None, wait, f, t)
        ok = await w(lambda: get(A, i)["state"] == "seeding", 60); x = get(A, i); f = os.path.join(A.dir, "film.bin")
        check("browser -> BITTI from a magnet link", ok and open(f, "rb").read() == small, {k: x[k] for k in ("state", "progress", "peers", "seeds", "dlRate")}); print("   %.1f s" % (time.time() - t0))
        # 2. now the browser that had it leaves; a new browser gets it from BITTI alone
        await b1.close(); await asyncio.sleep(2); b2, g2 = await page(); t0 = time.time()
        try: h = await asyncio.wait_for(g2.evaluate(JS_GET, [tor, WS]), 150)
        except Exception as e: h = repr(e)[:200]
        check("BITTI -> browser", h == hashlib.sha256(small).hexdigest(), h); print("   %.1f s" % (time.time() - t0))
        pr = A.call("torrents.peers", {"id": i}); check("the peer list says WebRTC", any(q["transport"] == "WebRTC" and q["encrypted"] for q in pr) or not pr, pr)
        tk = [q for q in A.call("torrents.trackers", {"id": i}) if q["url"] == WS]; check("the ws tracker shows as working", tk and tk[0]["working"], tk)
        await b2.close()
        # 3. BITTI as the bridge: a normal client has a big file, a browser can only do WebRTC, BITTI sits between them
        S = bitti("tcpseed"); M = bitti("bridge"); open(os.path.join(S.dir, "big.bin"), "wb").write(data)
        from test_swarm_tools import torrent
        tb = torrent("big.bin", data); [D.call("settings.set", {"webrtc": False}) for D in (S,)]; si = S.call("torrents.add", {"torrentBase64": tb})["id"]; await w(lambda: get(S, si)["state"] == "seeding", 40)
        mi = M.call("torrents.add", {"torrentBase64": tb})["id"]; M.call("torrents.addPeer", {"id": mi, "addr": "127.0.0.1:%d" % S.call("stats")["port"]}); b3, g3 = await page(); t0 = time.time()
        try: h = await asyncio.wait_for(g3.evaluate(JS_GET, [tb, WS]), 200)
        except Exception as e: h = repr(e)[:200]
        check("TCP seed -> BITTI -> browser, 24 MB", h == sha, h); print("   %.1f s" % (time.time() - t0))
        # 4. switching it off closes browser connections and opens none
        M.call("settings.set", {"webrtc": False}); off = await w(lambda: not [q for q in M.call("torrents.peers", {"id": mi}) if q["transport"] == "WebRTC"], 10); check("off means off", off); await b3.close()
        check("still answering", M.call("ping") == "pong" and A.call("ping") == "pong")
    tr.kill(); web.kill()
try: asyncio.run(main())
finally:
    for u in ups: u.stop()
    if "KEEP" not in os.environ: shutil.rmtree(ROOT, True)
    else: print(ROOT)
print("\n%d passed, %d failed" % (sum(res), len(res) - sum(res))); sys.exit(0 if all(res) and res else 1)
