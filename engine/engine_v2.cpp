// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// engine_v2.cpp - BitTorrent v2 (BEP 52): merkle trees, per-file piece layers, hash request/hashes/reject messages.
#include "internal.h"
#include <array>

static const int LEAF = 16384;
typedef std::array<uint8_t, 32> H32;

static void Hpair(const uint8_t* a, const uint8_t* b, uint8_t* out) { uint8_t buf[64]; memcpy(buf, a, 32); memcpy(buf + 32, b, 32); Sha256Bin(buf, 64, out); }
static const H32& ZeroLevel(int level) {
    static std::vector<H32> Z; if (Z.empty()) { H32 z; z.fill(0); Z.push_back(z); }
    while ((int)Z.size() <= level) { H32 n; Hpair(Z.back().data(), Z.back().data(), n.data()); Z.push_back(n); }
    return Z[level];
}
static int Log2i(int64_t v) { int l = 0; while ((1LL << l) < v) l++; return l; }
static int64_t NextPow2(int64_t v) { int64_t p = 1; while (p < v) p <<= 1; return p; }
// root of `nodes` (all at tree level `lvl`) padded with zero-subtrees up to a power of two
static H32 RootOf(std::vector<H32> nodes, int lvl) {
    if (nodes.empty()) return ZeroLevel(lvl);
    int64_t w = NextPow2((int64_t)nodes.size());
    while (w > 1) {
        if ((int64_t)nodes.size() & 1) nodes.push_back(ZeroLevel(lvl));
        std::vector<H32> up; up.reserve(nodes.size() / 2);
        for (size_t i = 0; i < nodes.size(); i += 2) { H32 h; Hpair(nodes[i].data(), nodes[i + 1].data(), h.data()); up.push_back(h); }
        nodes.swap(up); lvl++; w >>= 1;
    }
    return nodes[0];
}

bool V2Check(const uint8_t* d, size_t n, const bytes& spec) {
    if (spec.size() != 36) return false;
    int width = (int)RdU32(spec.data() + 32); std::vector<H32> leaves; leaves.reserve(width);
    for (size_t o = 0; o < n; o += LEAF) { H32 h; Sha256Bin(d + o, std::min<size_t>(LEAF, n - o), h.data()); leaves.push_back(h); }
    if ((int)leaves.size() > width) return false;
    while ((int)leaves.size() < width) leaves.push_back(ZeroLevel(0));
    H32 r = RootOf(leaves, 0); return memcmp(r.data(), spec.data(), 32) == 0;
}
bytes V2HashSpec(Torrent* t, int p) {
    if (!t->v2 || p < 0 || p >= (int)t->ph2.size() || t->ph2[p].size() != 32) return bytes();
    bytes s = t->ph2[p]; PutU32(s, (uint32_t)t->pw[p]); return s;
}

// ---- layout ------------------------------------------------------------------------------
struct TreeFile { std::vector<bytes> comps; int64_t len = 0; bytes root; };
static bool Walk(const BVal& node, std::vector<bytes>& path, std::vector<TreeFile>& out, int depth, std::wstring& err) {
    if (depth > 64 || out.size() > 200000) { err = L"File tree too deep or too large"; return false; }
    if (node.t != BVal::DICT) { err = L"Bad file tree"; return false; }
    for (auto& kv : node.d) {
        if (kv.first.empty()) continue; // handled by the parent
        const BVal& ch = kv.second; if (ch.t != BVal::DICT) { err = L"Bad file tree"; return false; }
        path.push_back(kv.first);
        auto leaf = ch.d.find("");
        if (leaf != ch.d.end()) {
            TreeFile f; f.comps = path; f.len = leaf->second.num("length"); f.root = leaf->second.str("pieces root");
            if (f.len < 0 || f.len > (1LL << 50) || (f.len > 0 && f.root.size() != 32)) { err = L"Bad file entry"; return false; }
            out.push_back(f);
        } else if (!Walk(ch, path, out, depth + 1, err)) return false;
        path.pop_back();
    }
    return true;
}

bool V2Setup(Torrent* t, const BVal& info, int64_t P, std::vector<FileEnt>& files, int64_t& total, bool& multi, std::wstring& err) {
    if (P < LEAF || (P & (P - 1)) || P > (64LL << 20)) { err = L"Invalid v2 piece length"; return false; }
    const BVal* ft = info.get("file tree"); if (!ft) { err = L"Missing file tree"; return false; }
    std::vector<TreeFile> tf; std::vector<bytes> path; if (!Walk(*ft, path, tf, 0, err)) return false;
    if (tf.empty()) { err = L"Torrent has no files"; return false; }
    multi = !(tf.size() == 1 && tf[0].comps.size() == 1);
    t->v2f.clear(); files.clear(); int64_t off = 0; int padN = 0; t->v2Level = Log2i(P / LEAF);
    for (auto& f : tf) {
        FileEnt fe; fe.len = f.len;
        for (auto& c : f.comps) { if (!fe.path.empty()) fe.path += L'\\'; fe.path += SanitizeComponent(FromUtf8(c)); }
        if (fe.path.empty()) fe.path = L"_";
        if (f.len > 0 && off % P) { FileEnt pd; pd.pad = true; pd.len = P - off % P; pd.off = off; pd.path = L".pad\\" + std::to_wstring(++padN); files.push_back(pd); off += pd.len; }
        fe.off = off; int fidx = (int)files.size(); files.push_back(fe);
        if (f.len > 0) { Torrent::V2File v; v.fi = fidx; v.first = (int)(off / P); v.np = (int)((f.len + P - 1) / P); v.root = f.root; t->v2f.push_back(v); }
        off += f.len; if (off > (1LL << 50) || off / P > 0x3FFFFFFF) { err = L"Bad file entry"; return false; }
    }
    if (off <= 0) { err = L"Torrent has no data"; return false; }
    total = off; int np = (int)((off + P - 1) / P);
    t->psz.assign(np, 0); t->ph2.assign(np, bytes()); t->pw.assign(np, 0);
    t->needLayers = false;
    for (auto& v : t->v2f) {
        int64_t flen = files[v.fi].len; auto it = t->layers.find(v.root);
        for (int k = 0; k < v.np; k++) { int64_t s = (int64_t)(v.first + k) * P; t->psz[v.first + k] = (int)std::min<int64_t>(P, files[v.fi].off + flen - s); t->pw[v.first + k] = v.np == 1 ? (int)NextPow2((t->psz[v.first] + LEAF - 1) / LEAF) : (int)(P / LEAF); }
        if (v.np == 1) { t->ph2[v.first] = v.root; v.haveLayer = true; }
        else if (it != t->layers.end() && (int)it->second.size() == v.np * 32) { std::vector<H32> nodes(v.np); for (int k = 0; k < v.np; k++) memcpy(nodes[k].data(), it->second.data() + k * 32, 32); H32 r = RootOf(nodes, t->v2Level); if (memcmp(r.data(), v.root.data(), 32) == 0) { v.layer = it->second; v.haveLayer = true; for (int k = 0; k < v.np; k++) t->ph2[v.first + k] = v.layer.substr(k * 32, 32); } else t->needLayers = true; }
        else t->needLayers = true;
        v.got.assign(1, 0);
    }
    return true;
}
bool V2AssignLayer(Torrent* t, int vi, const bytes& layer) {
    auto& v = t->v2f[vi]; if ((int)layer.size() != v.np * 32) return false;
    std::vector<H32> nodes(v.np); for (int k = 0; k < v.np; k++) memcpy(nodes[k].data(), layer.data() + k * 32, 32);
    H32 r = RootOf(nodes, t->v2Level); if (memcmp(r.data(), v.root.data(), 32) != 0) return false;
    v.layer = layer; v.haveLayer = true; t->layers[v.root] = layer; for (int k = 0; k < v.np; k++) t->ph2[v.first + k] = layer.substr(k * 32, 32);
    t->needLayers = false; for (auto& x : t->v2f) if (!x.haveLayer) t->needLayers = true;
    return true;
}
bytes V2SaveLayers(Torrent* t) { BVal d = BVal::Dict(); for (auto& kv : t->layers) d.d[kv.first] = BVal::Str(kv.second); return BEncode(d); }
void V2LoadLayers(Torrent* t, const bytes& raw) { BVal d; if (!BDecode(raw, d) || d.t != BVal::DICT) return; for (auto& kv : d.d) if (kv.second.t == BVal::STR) t->layers[kv.first] = kv.second.s; }

// full .torrent for export / re-seeding (needs every piece layer)
bytes V2BuildTorrent(Torrent* t) {
    BVal info; if (!BDecode(t->infoRaw, info)) return bytes();
    bytes o = "d"; BVal pl = BVal::Dict(); for (auto& v : t->v2f) if (v.np > 1) { if (!v.haveLayer) return bytes(); pl.d[v.root] = BVal::Str(v.layer); }
    o += "4:info"; o += t->infoRaw; o += "12:piece layers"; o += BEncode(pl); o += "e";
    return o;
}

// ---- wire --------------------------------------------------------------------------------
static void SendM(Peer* p, uint8_t id, const bytes& payload) { PutU32(p->outbuf, (uint32_t)payload.size() + 1); p->outbuf += (char)id; p->outbuf += payload; }
static bytes Hdr(const bytes& root, uint32_t base, uint32_t index, uint32_t len, uint32_t proof) { bytes b = root; PutU32(b, base); PutU32(b, index); PutU32(b, len); PutU32(b, proof); return b; }
static const int MAXREQ = 512;

static void TreesExpire();
void V2Tick(Torrent* t) {
    TreesExpire();
    if (!t->v2 || !t->hasMeta || !t->needLayers) return;
    u64 now = NowMs();
    for (auto p : t->peers) {
        if (!p->handshook || p->dead) continue;
        int pending = 0; for (auto& v : t->v2f) for (auto r : v.reqAt) if (r && now - r < 15000) pending++; if (pending >= 8) return;
        for (size_t vi = 0; vi < t->v2f.size(); vi++) {
            auto& v = t->v2f[vi]; if (v.haveLayer) continue;
            int64_t W = NextPow2(v.np); int chunk = (int)std::min<int64_t>(W, MAXREQ); int nch = (int)(W / chunk);
            if ((int)v.reqAt.size() != nch) { v.reqAt.assign(nch, 0); v.got.assign(nch, 0); v.layer.assign((size_t)W * 32, 0); }
            for (int c = 0; c < nch; c++) {
                if (v.got[c] || (v.reqAt[c] && now - v.reqAt[c] < 15000)) continue;
                v.reqAt[c] = now; SendM(p, 21, Hdr(v.root, (uint32_t)t->v2Level, (uint32_t)(c * chunk), (uint32_t)chunk, 0)); goto nextpeer;
            }
        }
        nextpeer:;
    }
}

// The whole hash tree of a file, kept for a minute: a peer asks for hundreds of ranges in a row, and building it for each one cost up to a second of work per request.
struct HashTree { bytes root; u64 used = 0; std::vector<std::vector<H32>> lv; };
static std::vector<HashTree> g_trees;
static const HashTree& TreeOf(const bytes& root, const bytes& layer, int np, int64_t W, int level) {
    for (auto& h : g_trees) if (h.root == root) { h.used = NowMs(); return h; }
    if (g_trees.size() >= 4) g_trees.erase(std::min_element(g_trees.begin(), g_trees.end(), [](const HashTree& a, const HashTree& b) { return a.used < b.used; }));
    HashTree h; h.root = root; h.used = NowMs(); h.lv.emplace_back((size_t)W);
    for (int64_t i = 0; i < W; i++) { if (i < np) memcpy(h.lv[0][i].data(), layer.data() + i * 32, 32); else h.lv[0][i] = ZeroLevel(level); }
    while (h.lv.back().size() > 1) { const auto& c = h.lv.back(); std::vector<H32> up(c.size() / 2); for (size_t i = 0; i < up.size(); i++) Hpair(c[2 * i].data(), c[2 * i + 1].data(), up[i].data()); h.lv.push_back(std::move(up)); }
    g_trees.push_back(std::move(h)); return g_trees.back();
}
static void TreesExpire() { u64 now = NowMs(); g_trees.erase(std::remove_if(g_trees.begin(), g_trees.end(), [&](const HashTree& h) { return now - h.used > 60000; }), g_trees.end()); }
bool V2OnMessage(Peer* p, uint8_t id, const char* pl, uint32_t n) {
    Torrent* t = p->t; if (!t->v2 && id == 21 && n >= 48) { SendM(p, 23, bytes(pl, 48)); return true; } // hybrid torrent: pieces are checked the v1 way here, so say no instead of staying silent
    if (!t->v2 || !t->hasMeta || n < 48) return true;
    bytes root(pl, 32); uint32_t base = RdU32(pl + 32), index = RdU32(pl + 36), len = RdU32(pl + 40), proof = RdU32(pl + 44);
    int vi = -1; for (size_t i = 0; i < t->v2f.size(); i++) if (t->v2f[i].root == root) vi = (int)i;
    if (id == 21) { // someone asks us for hashes
        auto rej = [&]() { SendM(p, 23, Hdr(root, base, index, len, proof)); return true; };
        if (vi < 0 || !t->v2f[vi].haveLayer || t->v2f[vi].np < 2 || base != (uint32_t)t->v2Level || len < 2 || len > (uint32_t)MAXREQ || (len & (len - 1)) || index % len || p->outbuf.size() > (2u << 20)) return rej();
        auto& v = t->v2f[vi]; int64_t W = NextPow2(v.np); if ((int64_t)index + len > W || proof > 40) return rej();
        bytes out = Hdr(root, base, index, len, proof);
        for (uint32_t k = 0; k < len; k++) { uint32_t i = index + k; if ((int)i < v.np) out += v.layer.substr(i * 32, 32); else out.append((const char*)ZeroLevel(t->v2Level).data(), 32); }
        if (proof) { // uncle hashes up the tree
            const HashTree& ht = TreeOf(v.root, v.layer, v.np, W, t->v2Level); size_t lv = (size_t)Log2i(len); int64_t node = index / len;
            for (uint32_t j = 0; j < proof; j++, lv++, node >>= 1) { if (lv + 1 >= ht.lv.size()) return rej(); out.append((const char*)ht.lv[lv][node ^ 1].data(), 32); }
        }
        SendM(p, 22, out); return true;
    }
    if (vi < 0) return true;
    auto& v = t->v2f[vi];
    if (id == 23) { int64_t W = NextPow2(v.np); int chunk = (int)std::min<int64_t>(W, MAXREQ); if (len == (uint32_t)chunk && index / chunk < v.reqAt.size()) v.reqAt[index / chunk] = NowMs() + 30000; return true; }
    if (id == 22) {
        if (v.haveLayer || base != (uint32_t)t->v2Level || len < 2 || index % len) return true;
        int64_t W = NextPow2(v.np); int chunk = (int)std::min<int64_t>(W, MAXREQ); if ((int)len != chunk || (int64_t)index + len > W || n < 48 + (size_t)len * 32) return true;
        if ((int)v.reqAt.size() != (int)(W / chunk)) return true;
        memcpy(&v.layer[(size_t)index * 32], pl + 48, (size_t)len * 32); v.got[index / chunk] = 1;
        for (auto g : v.got) if (!g) return true;
        // whole layer present: padding hashes beyond np must be the zero subtree, the real ones must hash up to the file root
        bytes real = v.layer.substr(0, (size_t)v.np * 32);
        if (!V2AssignLayer(t, vi, real)) { p->hashFails++; v.got.assign(v.reqAt.size(), 0); v.reqAt.assign(v.reqAt.size(), 0); v.layer.assign((size_t)W * 32, 0); }
        else { extern void V2LayersChanged(Torrent*); V2LayersChanged(t); }
    }
    return true;
}

// ---- used by the torrent creator (engine_tools.cpp): Merkle root + piece layer of one file from its 16 KiB leaf hashes
void V2MerkleFile(const std::vector<std::array<uint8_t, 32>>& leaves, int blocksPerPiece, bytes& root, bytes& layer) {
    layer.clear();
    if ((int64_t)leaves.size() <= blocksPerPiece) { H32 r = RootOf(leaves, 0); root.assign((const char*)r.data(), 32); return; }
    int pl2 = Log2i(blocksPerPiece); std::vector<H32> pl;
    for (size_t i = 0; i < leaves.size(); i += (size_t)blocksPerPiece) {
        size_t n = std::min<size_t>(blocksPerPiece, leaves.size() - i); std::vector<H32> chunk(leaves.begin() + i, leaves.begin() + i + n);
        H32 r = RootOf(chunk, 0); for (int lvl = Log2i((int64_t)NextPow2((int64_t)n)); lvl < pl2; lvl++) { H32 o; Hpair(r.data(), ZeroLevel(lvl).data(), o.data()); r = o; }
        pl.push_back(r); layer.append((const char*)r.data(), 32);
    }
    H32 r = RootOf(pl, pl2); root.assign((const char*)r.data(), 32);
}
