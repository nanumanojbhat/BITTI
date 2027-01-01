// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// What a hostile stranger can send us, thrown at the real handlers (libFuzzer + AddressSanitizer + UBSan).
// FUZZ_PEER: a whole peer conversation. FUZZ_PARSE: every parser that reads data from outside.
#include "../../engine/engine_core.cpp"
#include <sys/stat.h>

std::vector<std::string> ParseTrackerListForTest(const bytes& body); // engine_extra.cpp
static void Put(BVal& d, const char* k, const BVal& v) { d[k] = v; }
static bytes TorrentV1() { // three files, 40 KiB pieces (the last block of a piece is short)
    BVal i = BVal::Dict(), fl = BVal::List(); int64_t total = 0; const int64_t PL = 40960;
    for (int k = 0; k < 3; k++) { BVal f = BVal::Dict(), p = BVal::List(); p.l.push_back(BVal::Str("d")); p.l.push_back(BVal::Str(bytes("f") + (char)('0' + k))); Put(f, "length", BVal::Int(50000 + k)); Put(f, "path", p); fl.l.push_back(f); total += 50000 + k; }
    Put(i, "files", fl); Put(i, "name", BVal::Str("fuzz")); Put(i, "piece length", BVal::Int(PL)); Put(i, "pieces", BVal::Str(bytes((size_t)((total + PL - 1) / PL) * 20, 'x')));
    BVal r = BVal::Dict(); Put(r, "info", i); return BEncode(r);
}
static bytes g_root, g_layer;
static bytes TorrentV2() { // one file of 9 pieces; the hash layer is known only to a seeder
    std::vector<std::array<uint8_t, 32>> leaves(18); for (int k = 0; k < 18; k++) leaves[k].fill((uint8_t)k); V2MerkleFile(leaves, 2, g_root, g_layer);
    BVal leaf = BVal::Dict(), f = BVal::Dict(), tree = BVal::Dict(), i = BVal::Dict();
    Put(leaf, "length", BVal::Int(9 * 32768 - 77)); Put(leaf, "pieces root", BVal::Str(g_root)); Put(f, "", leaf); Put(tree, "a.bin", f);
    Put(i, "file tree", tree); Put(i, "meta version", BVal::Int(2)); Put(i, "name", BVal::Str("fuzz2")); Put(i, "piece length", BVal::Int(32768));
    BVal r = BVal::Dict(); Put(r, "info", i); return BEncode(r);
}
static void Init() {
    static bool done = false; if (done) return; done = true;
    InitializeCriticalSection(&g_cs); InitializeCriticalSection(&g_rcs);
    char d[] = "/tmp/bitti-fuzz-XXXXXX"; if (!mkdtemp(d) || chdir(d)) abort();
    g_dataDir = FromUtf8(d); MakeDirs(g_dataDir + L"\\torrents"); g_peerId = bytes("-BZ0000-abcdefghijkl", 20);
    g_set.dht = true; g_set.utp = true; g_set.pex = true; if (!freopen("/dev/null", "w", stdout)) abort();
    DhtInit(bytes()); DiskPost(-1, DJ_CLOSE, nullptr, -1, 0, {}, bytes());
}
static void Clear() {
    for (auto p : g_pending) if (!p->t) delete p; g_pending.clear();
    for (auto t : g_torrents) { for (auto p : t->peers) delete p; t->peers.clear(); ClearParts(t); CloseFiles(t->fh); delete t; } g_torrents.clear();
}

#ifdef FUZZ_PEER
// byte 0: which torrent. Then the peer's stream as records: [kind][length, 2 bytes][bytes]; kind < 32 = a correctly framed message with that id, else raw bytes.
extern "C" int LLVMFuzzerTestOneInput(const uint8_t* d, size_t n) {
    Init(); if (n < 2) return 0; Lock l; std::wstring err; static const bytes v1 = TorrentV1(), v2 = TorrentV2();
    Torrent* t; int mode = d[0] & 3; bool seeding = d[0] & 4, incoming = d[0] & 8, fast = d[0] & 16; g_set.encryption = (d[0] >> 5) % 3;
    if (mode < 2) t = ParseTorrentData(mode ? v2 : v1, err); else { t = new Torrent; t->ih = bytes(20, 'm'); if (mode == 3) { t->ih2 = bytes(32, 'n'); t->v2 = true; } t->name = L"m"; }
    if (!t) abort();
    t->id = 1; t->saveDir = g_dataDir; t->state = mode < 2 ? (seeding ? TS_SEEDING : TS_DOWNLOADING) : TS_METADATA; if (mode >= 2) { t->metaSize = 20000; t->metaPieces.assign(2, bytes()); t->metaReqAt.assign(2, 0); }
    if (seeding && mode < 2) { t->have.assign(t->numPieces, true); t->haveCnt = t->numPieces; if (mode && !V2AssignLayer(t, 0, g_layer)) abort(); }
    g_torrents.push_back(t);
    auto mk = [&](uint32_t ip, bool in) { Peer* p = new Peer; p->addr.ip = ip; p->addr.port = 6881; p->started = p->lastRecv = p->lastSend = NowMs(); p->incoming = in; if (!in) { p->t = t; t->peers.push_back(p); } else g_pending.push_back(p); return p; };
    Peer* other = mk(0x05060708, false); other->gotHs = true; other->supportsExt = other->fastExt = true; AfterHandshake(other); other->extHole = 5; other->extMeta = 1;
    Peer* p = mk(0x01020304, incoming); bytes hs = MakeHandshake(t->ih); hs.replace(48, 20, bytes(20, 'q')); if (!fast) hs[27] = 0; if (incoming) p->plainDecided = true; p->inbuf = hs; ProcessInput(p);
    for (size_t i = 1; i + 3 <= n && !p->dead;) {
        uint8_t k = d[i]; size_t len = std::min<size_t>((size_t)d[i + 1] << 8 | d[i + 2], n - i - 3); i += 3; bytes b((const char*)d + i, len); i += len;
        if (k < 32) { PutU32(p->inbuf, (uint32_t)len + 1); p->inbuf += (char)k; } p->inbuf += b; ProcessInput(p);
        if (p->dead) break; ServeUploads(p); if (p->outbuf.size() > 64u << 20) abort(); // a peer must not be able to make us hold on to this much
        if (k == 200) { RequestMore(p); RequestMore(other); V2Tick(t); } if (k == 201) SendPex(t, p);
    }
    for (auto& pr : t->parts) { int o = 0; for (auto s : pr.second.st) o += s == 0; if (o != pr.second.open) abort(); } // the count of free blocks must always match
    Clear(); return 0;
}
#else
extern "C" int LLVMFuzzerTestOneInput(const uint8_t* d, size_t n) {
    Init(); if (n < 2) return 0; int what = d[0]; d++; n--; bytes b((const char*)d, n); std::string s(b.begin(), b.end()); std::wstring err; std::string e; Lock l;
    switch (what % 12) {
    case 0: { Torrent* t = ParseTorrentData(b, err); if (t) { g_torrents.push_back(t); for (int i = 0; i < t->numPieces && i < 64; i++) PieceSize(t, i); for (size_t i = 0; i < t->files.size() && i < 64; i++) { std::wstring f = t->files[i].path; if (f.find(L"..\\") == 0 || f.find(L"\\..\\") != f.npos || f == L".." || f[0] == L'\\') abort(); } } Clear(); break; }
    case 1: { Addr a; a.ip = 0x01020304; a.port = 6881; DhtOnPacket(b.data(), (int)std::min<size_t>(n, 4096), a); break; }
    case 2: { Addr a; a.ip = 0x01020305; a.port = 6881; for (size_t i = 0; i + 1 < n;) { size_t k = std::min<size_t>(d[i] + 1, n - i - 1); UtpConn* c = UtpOnPacket(b.data() + i + 1, (int)k, a); if (c) { UtpAccept(c); char o[512]; UtpRecv(c, o, sizeof o); UtpTick(); UtpRelease(c); } i += k + 1; } break; }
    case 3: { std::map<std::string, std::string> m; WsMessageFields(s, m); break; }
    case 4: { UpdateInfo u; ParseUpdate(s, "windows", "2.1.5", u, e); break; }
    case 5: { char buf[4096]; int k = (int)std::min<size_t>(n, sizeof buf); memcpy(buf, d, k); Addr a; int r = NetProxyUdpParse(buf, k, a); if (r > k) abort(); break; }
    case 6: { AnnounceResult r; r.tid = 0; r.ok = false; r.interval = r.seeds = r.leechers = 0; ParseHttpAnnounceBody(b, r); break; }
    case 7: ParseTrackerListForTest(b); break;
    case 8: { BVal v; if (BDecode(b, v)) { bytes o = BEncode(v); BVal w; if (!BDecode(o, w) || BEncode(w) != o) abort(); } break; } // what we write, we can read back unchanged
    case 9: { Peer* p = new Peer; p->incoming = true; p->addr.ip = 1; g_pending.push_back(p); p->inbuf = b.substr(0, n / 2); MseStartIncoming(p); if (MseOnData(p, nullptr, 0)) MseOnData(p, b.data() + n / 2, (int)(n - n / 2)); Clear(); break; }
    case 10: { Torrent* t = new Torrent; t->id = 2; V2LoadLayers(t, b); delete t; break; }
    default: { std::wstring w = SanitizeComponent(FromUtf8(b)); if (w.find(L'\\') != w.npos || w.find(L'/') != w.npos || w == L"..") abort(); UrlDecode(s); bytes o; FromBase32(s, o); FromHex(s, o); }
    }
    return 0;
}
#endif
