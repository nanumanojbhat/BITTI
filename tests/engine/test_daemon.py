#!/usr/bin/env python3
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
"""BITTI engine integration tests: drives the daemon over its JSON-RPC interface.

Usage: test_daemon.py <daemon-binary> [--runner "qemu-aarch64-static"]
The daemon exits when its stdin closes, so each instance is started with a held-open pipe.
"""
import argparse, json, os, shutil, signal, subprocess, sys, tempfile, time, urllib.request

HASH_A = "0123456789abcdef0123456789abcdef01234567"
HASH_B = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"


class Daemon:
    def __init__(self, binary, runner, data, save, port):
        self.binary, self.runner, self.data, self.save, self.port = binary, runner, data, save, port
        self.p = None

    def start(self):
        cmd = (self.runner.split() if self.runner else []) + [self.binary, "--data", self.data, "--save", self.save,
               "--rpc", str(self.port), "--port", str(self.port + 1), "--dns", "127.0.0.1:5353", "--no-upnp"]
        env = dict(os.environ, GLIBC_TUNABLES="glibc.pthread.rseq=0")
        self.p = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=open(os.environ["BITTI_TEST_LOG"], "a") if os.environ.get("BITTI_TEST_LOG") else subprocess.DEVNULL, env=env)
        key = os.path.join(self.data, "rpc.key")
        for _ in range(100):
            if os.path.exists(key) and open(key).read().strip():
                try:
                    self.call("ping"); return
                except Exception:
                    pass
            time.sleep(0.1)
        raise RuntimeError("daemon did not come up")

    def call(self, method, params=None, key=None):
        k = key if key is not None else open(os.path.join(self.data, "rpc.key")).read().strip()
        body = json.dumps({"jsonrpc": "2.0", "id": 1, "method": method, "params": params or {}}).encode()
        req = urllib.request.Request("http://127.0.0.1:%d/rpc" % self.port, body, {"X-Api-Key": k, "Content-Type": "application/json"})
        with urllib.request.urlopen(req, timeout=15) as r:
            j = json.loads(r.read())
        if "error" in j and j["error"]:
            raise RuntimeError(j["error"].get("message", "rpc error"))
        return j.get("result")

    def stop(self, kill=False):
        if not self.p: return
        try:
            if kill: self.p.send_signal(signal.SIGKILL)
            else: self.p.stdin.close()
            self.p.wait(timeout=15)
        except Exception:
            self.p.kill()
        self.p = None


results = []


def check(name, cond, detail=""):
    results.append((name, bool(cond), detail))
    print(("PASS " if cond else "FAIL ") + name + (("  " + detail) if detail and not cond else ""))


def ids(d):
    return {t.get("hash", "").lower(): t for t in d.call("torrents.list")}


def main():
    ap = argparse.ArgumentParser(); ap.add_argument("binary"); ap.add_argument("--runner", default="")
    a = ap.parse_args()
    root = tempfile.mkdtemp(prefix="bitti-test-")
    data, save = os.path.join(root, "data"), os.path.join(root, "save")
    os.makedirs(data); os.makedirs(save)
    d = Daemon(a.binary, a.runner, data, save, 46100)
    try:
        d.start(); check("starts and answers ping", True)

        try:
            d.call("ping", key="wrong"); check("rejects wrong API key", False)
        except Exception:
            check("rejects wrong API key", True)

        check("empty list at first start", d.call("torrents.list") == [])
        s = d.call("settings.get"); check("settings.get returns an object", isinstance(s, dict) and len(s) > 5)

        r1 = d.call("torrents.add", {"uri": "magnet:?xt=urn:btih:%s&dn=one" % HASH_A, "savePath": save})
        r2 = d.call("torrents.add", {"uri": "magnet:?xt=urn:btih:%s&dn=two" % HASH_B, "savePath": save})
        check("add magnet returns ids", r1.get("id", 0) > 0 and r2.get("id", 0) > 0)
        time.sleep(1)
        l = d.call("torrents.list"); check("both torrents listed", len(l) == 2)

        id1 = r1["id"]
        d.call("torrents.pause", {"id": id1})
        for _ in range(12):  # the engine applies it on its next one-second round
            time.sleep(0.25); t = [x for x in d.call("torrents.list") if x["id"] == id1][0]
            if str(t.get("state", "")).lower().startswith("paus"): break
        check("pause takes effect", str(t.get("state", "")).lower().startswith("paus"), str(t.get("state")))
        d.call("torrents.resume", {"id": id1}); time.sleep(3)
        t = [x for x in d.call("torrents.list") if x["id"] == id1][0]
        check("resume takes effect", not str(t.get("state", "")).lower().startswith("paus"), str(t.get("state")))

        snap = d.call("diagnostics.snapshot", {"id": id1})
        check("diagnostics.snapshot works", isinstance(snap, dict))
        d.call("network_changed"); check("network_changed accepted", True)

        d.call("settings.set", {"dlLimit": 777}); time.sleep(0.3)
        check("settings round-trip", d.call("settings.get").get("dlLimit") == 777, str(d.call("settings.get").get("dlLimit")))

        # graceful restart keeps state
        d.stop(); d.start()
        check("graceful restart keeps both torrents", len(d.call("torrents.list")) == 2)
        check("graceful restart keeps settings", d.call("settings.get").get("dlLimit") == 777)

        # hard kill keeps state (resume is saved periodically and on add)
        d.stop(kill=True); d.start()
        check("kill -9 then restart keeps torrents", len(d.call("torrents.list")) == 2)

        # corrupt settings.dat must fall back to the .bak copy
        d.call("settings.set", {"dlLimit": 888}); time.sleep(0.5); d.call("settings.set", {"dlLimit": 889}); time.sleep(0.5)
        d.stop()
        sp = os.path.join(data, "settings.dat")
        check("settings.dat.bak is written", os.path.exists(sp + ".bak"))
        open(sp, "wb").write(b"\x00broken")
        d.start()
        check("damaged settings.dat recovered from .bak", d.call("settings.get").get("dlLimit") in (777, 888, 889), str(d.call("settings.get").get("dlLimit")))

        # corrupt resume files must not lose the torrent list
        for dp, _, fs in os.walk(data):
            for f in fs:
                if f.endswith(".resume"):
                    open(os.path.join(dp, f), "wb").write(b"\x00garbage\xff" * 8)
        d.stop(); d.start()
        check("corrupt resume files do not crash the engine", d.call("ping") is not None)
        check("torrents still listed after resume corruption", len(d.call("torrents.list")) >= 1)

        d.call("torrents.remove", {"id": r2["id"]}); time.sleep(0.3)
        check("remove works", len(d.call("torrents.list")) == 1)
    except Exception as e:
        check("no unexpected exception", False, repr(e))
    finally:
        d.stop(); shutil.rmtree(root, ignore_errors=True)
    bad = [r for r in results if not r[1]]
    print("\n%d passed, %d failed" % (len(results) - len(bad), len(bad)))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
