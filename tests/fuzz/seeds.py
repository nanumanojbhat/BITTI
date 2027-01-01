# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
"""Write example inputs for the fuzzers: python3 tests/fuzz/seeds.py <folder>  ->  <folder>/peer and <folder>/parse"""
import hashlib, json, os, struct, sys
out = sys.argv[1]
def be(v):
    if isinstance(v, int): return b"i%de" % v
    if isinstance(v, str): v = v.encode()
    if isinstance(v, bytes): return b"%d:" % len(v) + v
    if isinstance(v, list): return b"l" + b"".join(map(be, v)) + b"e"
    return b"d" + b"".join(be(k) + be(v[k]) for k in sorted(v)) + b"e"
def put(kind, name, data):
    os.makedirs(f"{out}/{kind}", exist_ok=True); open(f"{out}/{kind}/{name}", "wb").write(data)
u32 = lambda *a: struct.pack(">" + "I" * len(a), *a)
rec = lambda k, b=b"": bytes([k]) + struct.pack(">H", len(b)) + b
H = lambda b: hashlib.sha256(b).digest()
# the same merkle root as TorrentV2() in fuzz.cpp: 18 leaves, padded with zero hashes
lv = [bytes([k]) * 32 for k in range(18)] + [bytes(32)] * 14
while len(lv) > 1: lv = [H(lv[i] + lv[i + 1]) for i in range(0, len(lv), 2)]
root = lv[0]
hs = rec(20, b"\0" + be({"m": {"ut_metadata": 1, "ut_pex": 2, "lt_donthave": 3, "lt_tex": 4, "ut_holepunch": 5}, "metadata_size": 20000, "reqq": 250, "p": 6881, "v": "x 1.0", "yourip": b"\x08\x08\x08\x08"}))
msgs = dict(
    bits=rec(5, b"\xff\xf0") + rec(1) + rec(200) + rec(7, u32(0, 0) + b"a" * 16384) + rec(7, u32(0, 32768) + b"a" * 8192) + rec(0) + rec(200),
    fast=rec(14) + rec(17, u32(1)) + rec(200) + rec(16, u32(1, 0, 16384)) + rec(13, u32(2)) + rec(4, u32(1)) + rec(8, u32(1, 0, 16384)),
    ask=rec(2) + rec(6, u32(0, 0, 16384)) + rec(6, u32(3, 0, 131072)) + rec(3) + rec(9, b"\x1a\xe1"),
    donthave=rec(5, b"\xff\xf0") + rec(20, b"\3" + u32(1)) + rec(20, b"\3" + u32(0x80000000)),
    meta=rec(20, b"\1" + be({"msg_type": 0, "piece": 0})) + rec(20, b"\1" + be({"msg_type": 1, "piece": 1, "total_size": 20000}) + b"z" * 3616) + rec(20, b"\1" + be({"msg_type": 2, "piece": 0})),
    pex=rec(20, b"\2" + be({"added": b"\5\6\7\x08\x1a\xe1" * 3, "added.f": b"\1\2\4", "added6": b"\x20\1" + b"\1" * 14 + b"\x1a\xe1", "dropped": b""})) + rec(201),
    tex=rec(20, b"\4" + be({"added": ["udp://tracker.example.org:80", "http://127.0.0.1/x"]})),
    hole=rec(20, b"\5\0\0\5\6\7\x08\x1a\xe1") + rec(20, b"\5\1\0\5\6\7\x09\x1a\xe1") + rec(20, b"\5\2\0\5\6\7\x08\x1a\xe1" + u32(1)),
    hashes=rec(21, root + u32(1, 0, 2, 3)) + rec(21, root + u32(1, 0, 16, 0)) + rec(22, root + u32(1, 0, 16, 0) + b"h" * 512) + rec(23, root + u32(1, 0, 16, 0)) + rec(200))
for name, m in msgs.items():
    for mode in range(32): put("peer", f"{name}{mode}", bytes([mode]) + hs + m)
p = lambda k, name, d: put("parse", f"{k}-{name}", bytes([k]) + d)
v1 = {"length": 40000, "name": "a", "piece length": 16384, "pieces": b"x" * 60}
v2 = {"file tree": {"a": {"": {"length": 40000, "pieces root": b"r" * 32}}, "b": {"c": {"": {"length": 5, "pieces root": b"s" * 32}}}}, "meta version": 2, "name": "b", "piece length": 16384}
p(0, "v1", be({"announce": "udp://t.example:1", "announce-list": [["http://u.example/a"]], "info": v1, "url-list": ["http://w.example/"]}))
p(0, "multi", be({"info": dict(v1, files=[{"length": 20000, "path": ["..", "a"]}, {"length": 20000, "path": ["c", "con"], "attr": "p"}], name="../x")}))
p(0, "v2", be({"info": v2, "piece layers": {b"r" * 32: b"l" * 96}})); p(0, "big", be({"info": {"files": [{"length": 1 << 50, "path": ["a"]}] * 4, "name": "a", "piece length": 1, "pieces": b"x" * 20}}))
idn = b"n" * 20
for q, a in dict(ping={}, find_node={"target": idn, "want": ["n4", "n6"]}, get_peers={"info_hash": idn}, announce_peer={"info_hash": idn, "port": 1, "token": "t"}, odd={}).items(): p(1, q, be({"t": "aa", "y": "q", "q": q, "a": dict(a, id=idn)}))
p(1, "reply", be({"t": "aa", "y": "r", "ip": b"\x08\x08\x08\x08\1\1", "r": {"id": idn, "nodes": idn + b"\5\6\7\x08\x1a\xe1", "values": [b"\5\6\7\x08\x1a\xe1"], "token": "t"}}))
syn = b"\x41\0\0\1" + bytes(8) + u32(65536) + b"\0\1\0\0"; data = b"\1\1\0\2" + bytes(8) + u32(65536) + b"\0\2\0\1" + b"\0\4\1\1\1\1" + b"hello"
p(2, "utp", b"".join(bytes([len(x) - 1]) + x for x in (syn, data, b"\x21" + data[1:], b"\x11" + data[1:], b"\x31" + data[1:])))
p(3, "ws", json.dumps({"action": "announce", "info_hash": "a" * 20, "peer_id": "b", "offer_id": "c", "offer": {"type": "offer", "sdp": "v=0\r\n\u00e9"}, "interval": 120}).encode())
p(4, "update", json.dumps({"version": "9.0.0", "notes": "n", "windows": {"url": "https://example.org/a.exe", "sha256": "0" * 64}, "android": {}}).encode())
p(5, "v4", bytes(3) + b"\1\5\6\7\x08\x1a\xe1" + b"data"); p(5, "v6", bytes(3) + b"\4" + b"\x20" * 16 + b"\x1a\xe1" + b"data")
p(6, "ok", be({"interval": 1800, "complete": 1, "incomplete": 2, "peers": b"\5\6\7\x08\x1a\xe1", "peers6": b"\x20" * 18})); p(6, "list", be({"peers": [{"ip": "5.6.7.8", "port": 1}]})); p(6, "fail", be({"failure reason": "no"}))
p(7, "list", b"udp://a.example:80/announce\n\nhttp://b.example/x\r\n#c\nwss://d.example\n"); p(8, "b", be({"a": [1, -5, b"\0", {"b": 2}]}))
p(9, "mse", b"\7" * 96 + b"\1" * 200); p(10, "layers", be({b"r" * 32: b"l" * 64})); p(11, "name", "con.txt ../..\\a%2e\u202e\u0c95".encode())
