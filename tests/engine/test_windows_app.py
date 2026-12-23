#!/usr/bin/env python3
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
"""The real Windows app (BITTI.exe) downloads from, and seeds to, the real WebTorrent client in Chromium. Runs on Windows, or on Linux with WINE set.
Usage: WT_DIR=... test_windows_app.py <BITTI.exe> <its APPDATA folder>"""
import asyncio, base64, hashlib, json, os, random, subprocess, sys, time, urllib.request
from playwright.async_api import async_playwright
EXE, APP = sys.argv[1], sys.argv[2]; WT = os.path.abspath(os.environ["WT_DIR"]); PORT = 21180; WS = f"ws://127.0.0.1:{PORT}"; KEY = "ci-only-key-0123456789"; res = []
def b(x):
    if isinstance(x, int): return b"i%de" % x
    if isinstance(x, str): x = x.encode()
    if isinstance(x, bytes): return b"%d:%s" % (len(x), x)
    return b"d" + b"".join(b(k) + b(x[k]) for k in sorted(x)) + b"e"
def check(n, ok, d=""): res.append(bool(ok)); print(("PASS " if ok else "FAIL ") + n + ("" if ok else "   " + str(d)), flush=True)
def call(m, p=None):
    r = urllib.request.Request("http://127.0.0.1:8765/rpc", json.dumps({"jsonrpc": "2.0", "id": 1, "method": m, "params": p or {}}).encode(), {"X-Api-Key": KEY, "Content-Type": "application/json"})
    j = json.loads(urllib.request.urlopen(r, timeout=20).read())
    if "error" in j: raise RuntimeError(j["error"])
    return j["result"]
JS_SEED = "async([b,t])=>{const u=Uint8Array.from(atob(b),c=>c.charCodeAt(0));window.c=new WebTorrent({dht:false,tracker:{rtcConfig:{iceServers:[]}}});return await new Promise(r=>c.seed(new File([u],'film.bin'),{announce:[t],name:'film.bin'},x=>r([x.magnetURI,btoa(String.fromCharCode(...x.torrentFile))])))}"
JS_GET = "async([m,t])=>{window.c=new WebTorrent({dht:false,tracker:{rtcConfig:{iceServers:[]}}});return await new Promise((r,j)=>{c.on('error',e=>j(e+''));c.add(Uint8Array.from(atob(m),x=>x.charCodeAt(0)),{announce:[t]},x=>{const f=async()=>{const b=await x.files[0].blob();const h=await crypto.subtle.digest('SHA-256',await b.arrayBuffer());r([...new Uint8Array(h)].map(v=>v.toString(16).padStart(2,'0')).join(''))};x.done?f():x.on('done',f)})})}"
async def main():
    os.makedirs(os.path.join(APP, "BITTI"), exist_ok=True); dl = os.environ.get("DL_WIN", os.path.join(APP, "dl"))
    open(os.path.join(APP, "BITTI", "settings.dat"), "wb").write(b({"dir": dl, "ask": 0, "rpc": 1, "rpcp": 8765, "apik": KEY, "dht": 0, "pubtr": 0, "lsd": 0, "upnp": 0, "natpmp": 0, "x": {"defapp_day": "1", "auto_update": "0"}}))
    tr = subprocess.Popen(["node", "--input-type=module", "-e", f"import {{Server}} from 'bittorrent-tracker';const s=new Server({{udp:false,http:false,ws:true,stats:false,interval:20000}});s.on('warning',()=>{{}});s.on('error',()=>{{}});s.listen({PORT},'127.0.0.1',()=>console.log('up'))"], cwd=WT, stdout=subprocess.PIPE, text=True); tr.stdout.readline()
    web = subprocess.Popen([sys.executable, "-m", "http.server", "21190", "--bind", "127.0.0.1", "-d", os.path.join(WT, "node_modules", "webtorrent", "dist")], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    cmd = ([os.environ["WINE"]] if os.environ.get("WINE") else []) + [EXE]; app = subprocess.Popen(cmd, env=dict(os.environ, BITTI_WS_TRACKER=WS, BITTI_RTC_NOSTUN="1"), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    for _ in range(80):
        try:
            if call("ping") == "pong": break
        except Exception: await asyncio.sleep(0.5)
    check("the app starts and answers", app.poll() is None and call("ping") == "pong"); print("  ", call("stats")["app"])
    data = random.Random(9).randbytes(6 * 1024 * 1024 + 321); sha = hashlib.sha256(data).hexdigest()
    async with async_playwright() as p:
        async def page():
            br = await p.chromium.launch(); g = await br.new_page(); await g.goto("http://127.0.0.1:21190/sw.min.js"); await g.evaluate("async()=>{const m=await import('/webtorrent.min.js');window.WebTorrent=m.default}"); return br, g
        b1, g1 = await page(); magnet, tor = await g1.evaluate(JS_SEED, [base64.b64encode(data).decode(), WS]); i = call("torrents.add", {"uri": magnet})["id"]; t0 = time.time(); x = {}
        while time.time() - t0 < 90:
            x = call("torrents.list")[0]
            if x["state"] == "seeding": break
            await asyncio.sleep(0.3)
        check("browser -> BITTI.exe", x["state"] == "seeding", {k: x[k] for k in ("state", "progress", "peers", "seeds", "error")}); print("   %.1f s" % (time.time() - t0))
        if os.environ.get("SHOT"): subprocess.run(os.environ["SHOT"], shell=True)
        await b1.close(); await asyncio.sleep(2); b2, g2 = await page(); t0 = time.time()
        try: h = await asyncio.wait_for(g2.evaluate(JS_GET, [tor, WS]), 120)
        except Exception as e: h = repr(e)[:200]
        check("BITTI.exe -> browser", h == sha, h); print("   %.1f s" % (time.time() - t0)); await b2.close()
    check("still running", app.poll() is None); app.kill(); tr.kill(); web.kill()
asyncio.run(main()); print("\n%d passed, %d failed" % (sum(res), len(res) - sum(res))); sys.exit(0 if all(res) else 1)
