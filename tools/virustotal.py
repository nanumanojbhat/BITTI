#!/usr/bin/env python3
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
"""What about 70 antivirus engines say about a release: virustotal.py <version> <out-dir> <file>...   (free API key in VT_KEY: 4 requests a minute, 500 a day)
A file VirusTotal does not know is sent there and becomes public; a known one is looked at again. Writes scan.json and badge.json, good news or bad."""
import hashlib, json, os, sys, time, urllib.error, urllib.request, uuid
API = "https://www.virustotal.com/api/v3/"; last = [0.0]
def call(path, data=None, ctype=None):
    for tries in range(6):
        time.sleep(max(0, last[0] + 16 - time.time())); last[0] = time.time()
        req = urllib.request.Request(API + path, data, {"x-apikey": os.environ["VT_KEY"], "accept": "application/json", **({"content-type": ctype} if ctype else {})})
        try: return json.load(urllib.request.urlopen(req, timeout=180))
        except urllib.error.HTTPError as e:
            if e.code == 404: return None
            if e.code not in (409, 429, 500, 502, 503, 504): sys.exit("VirusTotal answered HTTP %d" % e.code)
        except OSError: pass
        time.sleep(30)
    sys.exit("VirusTotal does not answer")
def send(name, blob):
    b = uuid.uuid4().hex; body = ('--%s\r\nContent-Disposition: form-data; name="file"; filename="%s"\r\nContent-Type: application/octet-stream\r\n\r\n' % (b, name)).encode() + blob + ("\r\n--%s--\r\n" % b).encode()
    return call("files", body, "multipart/form-data; boundary=" + b)["data"]["id"]
def scan(path):
    blob = open(path, "rb").read(); h = hashlib.sha256(blob).hexdigest(); name = os.path.basename(path)
    if len(blob) > 32 << 20: sys.exit(name + " is larger than the free API takes")
    job = call("files/%s/analyse" % h, b"")["data"]["id"] if call("files/" + h) else send(name, blob)
    done = False
    for _ in range(90):  # a fresh upload can queue for a while on the free tier; call() already waits 16 s between tries (~24 min)
        if call("analyses/" + job)["data"]["attributes"]["status"] == "completed": done = True; break
    rep = call("files/" + h)
    if not (done or rep): return {"name": name, "sha256": h, "flagged": 0, "engines": 0, "by": {}, "timeout": True, "link": "https://www.virustotal.com/gui/file/" + h}
    r = rep["data"]["attributes"]["last_analysis_results"]
    seen = {k: v for k, v in r.items() if v["category"] in ("malicious", "suspicious", "undetected", "harmless")}; bad = {k: str(v.get("result") or v["category"])[:80] for k, v in seen.items() if v["category"] in ("malicious", "suspicious")}
    return {"name": name, "sha256": h, "flagged": len(bad), "engines": len(seen), "by": bad, "link": "https://www.virustotal.com/gui/file/" + h}
def write(out, version, files):
    os.makedirs(out, exist_ok=True); json.dump({"version": version, "date": time.strftime("%Y-%m-%d", time.gmtime()), "files": files}, open(out + "/scan.json", "w"), indent=1)
    bad = max(f["flagged"] for f in files); json.dump({"schemaVersion": 1, "label": "virustotal", "message": " · ".join("%d/%d" % (f["flagged"], f["engines"]) for f in files), "color": "4ade80" if not bad else "ffb547" if bad < 4 else "red"}, open(out + "/badge.json", "w"), ensure_ascii=False)
def blocked(files): # what must not go out: Defender is on nearly every Windows PC, a crowd of three, or no clear answer
    # A lone machine-learning heuristic (Microsoft Wacatac, Bkav, etc.) on an unsigned, reproducibly-built open-source binary
    # is the textbook false positive; a real infection lights up many engines at once. We do not chase a publisher signature,
    # so the gate blocks on a broad multi-engine consensus or on no result at all, not on one or two heuristic hits.
    return [f["name"] + (" (no result)" if f.get("timeout") else "") for f in files if f.get("timeout") or f["flagged"] >= 5]
if __name__ == "__main__":
    gate = "--gate" in sys.argv; a = [x for x in sys.argv[1:] if x != "--gate"]; files = [scan(f) for f in a[2:]]; write(a[1], a[0], files)
    for f in files: print("::notice title=%s::%d of %d flag it. %s" % (f["name"], f["flagged"], f["engines"], ", ".join("%s: %s" % x for x in f["by"].items())), flush=True)
    if gate and blocked(files): sys.exit("held back: " + ", ".join(blocked(files)))
