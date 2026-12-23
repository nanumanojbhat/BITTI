// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// engine_tools.cpp - torrent inspect / edit / verify / create (v1, hybrid, v2) and import from other BitTorrent clients
#include "engine.h"
#include "internal.h"
#include "brand.h"
#include <filesystem>
#include <ctime>
#include <functional>
namespace fs = std::filesystem;

static fs::path P(const std::wstring& s) {
#ifdef _WIN32
    return fs::path(LongPath(s));
#else
    std::wstring t = s; for (auto& c : t) if (c == L'\\') c = L'/'; return fs::path(t);
#endif
}
static std::wstring W(const fs::path& p) { std::wstring s = p.wstring();
#ifndef _WIN32
    for (auto& c : s) if (c == L'/') c = L'\\';
#endif
    return s; }
static std::wstring EnvVar(const wchar_t* n) {
#ifdef _WIN32
    wchar_t b[1000]; DWORD r = GetEnvironmentVariableW(n, b, 1000); return (r && r < 1000) ? std::wstring(b) : std::wstring();
#else
    std::string k = ToUtf8(n); const char* v = getenv(k.c_str()); return v ? FromUtf8(v) : std::wstring();
#endif
}
static std::wstring LowerCase(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }
static FILE* OpenR(const std::wstring& p) {
#ifdef _WIN32
    return _wfopen(LongPath(p).c_str(), L"rb");
#else
    std::string s = ToUtf8(p); for (auto& c : s) if (c == '\\') c = '/'; return fopen(s.c_str(), "rb");
#endif
}
static std::string Human(int64_t n) { char b[48]; if (n >= (1LL << 30)) snprintf(b, sizeof b, "%.2f GiB", n / 1073741824.0); else if (n >= (1 << 20)) snprintf(b, sizeof b, "%.2f MiB", n / 1048576.0); else if (n >= 1024) snprintf(b, sizeof b, "%.1f KiB", n / 1024.0); else snprintf(b, sizeof b, "%lld B", (long long)n); return b; }
static std::string DateStr(int64_t t) { if (t <= 0) return ""; time_t x = (time_t)t; tm* g = gmtime(&x); char b[40]; strftime(b, sizeof b, "%Y-%m-%d %H:%M UTC", g); return b; }

// ---------------------------------------------------------------- shared parsing
struct TFile { std::vector<std::string> path; int64_t len = 0; bool pad = false; bytes root; };
struct TInfo {
    BVal root; bytes infoRaw; BVal info; bool v1 = false, v2 = false; std::string name; int64_t pieceLen = 0, total = 0; bytes pieces;
    std::vector<TFile> files; bool multi = false; bytes ih1, ih2; bool isPrivate = false;
};
static void WalkTree(const BVal& n, std::vector<std::string>& path, std::vector<TFile>& out) {
    if (n.t != BVal::DICT) return;
    for (auto& kv : n.d) {
        if (kv.first.empty()) { TFile f; f.path = path; if (kv.second.t == BVal::DICT) { f.len = kv.second.num("length"); f.root = kv.second.str("pieces root"); } out.push_back(f); continue; }
        path.push_back(kv.first); WalkTree(kv.second, path, out); path.pop_back();
    }
}
static bool ParseT(const std::wstring& path, TInfo& t, std::wstring& err) {
    bytes raw; if (!ReadWholeFile(path, raw)) { err = L"Cannot read the file"; return false; }
    BDecoder d(raw); t.root = d.parse(); if (d.err || t.root.t != BVal::DICT || !d.infoEnd) { err = L"Not a valid .torrent file"; return false; }
    t.infoRaw = raw.substr(d.infoStart, d.infoEnd - d.infoStart); const BVal* in = t.root.get("info"); if (!in) { err = L"No info dictionary"; return false; } t.info = *in;
    t.name = t.info.str("name"); t.pieceLen = t.info.num("piece length"); t.pieces = t.info.str("pieces"); t.isPrivate = t.info.num("private") == 1;
    t.v2 = t.info.num("meta version") == 2 && t.info.get("file tree"); t.v1 = !t.pieces.empty();
    if (t.v1) { t.ih1 = Sha1Of(t.infoRaw.data(), t.infoRaw.size()); }
    if (t.v2) { uint8_t h[32]; Sha256Bin(t.infoRaw.data(), t.infoRaw.size(), h); t.ih2.assign((char*)h, 32); }
    if (t.v1) {
        if (const BVal* fl = t.info.get("files")) {
            t.multi = true;
            for (auto& f : fl->l) { TFile x; x.len = f.num("length"); if (const BVal* p = f.get("path")) for (auto& c : p->l) x.path.push_back(c.s); x.pad = f.str("attr").find('p') != std::string::npos; t.files.push_back(x); }
        } else { TFile x; x.len = t.info.num("length"); x.path.push_back(t.name); t.files.push_back(x); }
    } else if (t.v2) {
        std::vector<std::string> p; WalkTree(*t.info.get("file tree"), p, t.files); t.multi = !(t.files.size() == 1 && t.files[0].path.size() == 1 && t.files[0].path[0] == t.name);
        if (t.multi == false && t.files.size() == 1) {} // single file
    }
    for (auto& f : t.files) if (!f.pad) t.total += f.len; else t.total += 0;
    return true;
}
static std::string JoinPath(const std::vector<std::string>& v) { std::string s; for (size_t i = 0; i < v.size(); i++) { if (i) s += "/"; s += v[i]; } return s; }

// ---------------------------------------------------------------- inspect
std::wstring eng::InspectTorrent(const std::wstring& path) {
    TInfo t; std::wstring err; if (!ParseT(path, t, err)) return L"Error: " + err;
    std::string o; o += "Name:          " + t.name + "\n";
    o += std::string("Format:        ") + (t.v1 && t.v2 ? "hybrid (v1 + v2)" : t.v2 ? "v2 (BEP 52)" : "v1") + "\n";
    if (t.v1) o += "Info-hash v1:  " + ToHex(t.ih1) + "\n";
    if (t.v2) o += "Info-hash v2:  " + ToHex(t.ih2) + "\n";
    o += "Size:          " + Human(t.total) + " (" + std::to_string((long long)t.total) + " bytes)\n";
    o += "Piece length:  " + Human(t.pieceLen) + "\n";
    if (t.v1) o += "Pieces:        " + std::to_string(t.pieces.size() / 20) + "\n";
    o += std::string("Private:       ") + (t.isPrivate ? "yes" : "no") + "\n";
    std::string src = t.info.str("source"); if (!src.empty()) o += "Source:        " + src + "\n";
    std::string cm = t.root.str("comment"); if (!cm.empty()) o += "Comment:       " + cm + "\n";
    std::string cb = t.root.str("created by"); if (!cb.empty()) o += "Created by:    " + cb + "\n";
    int64_t cd = t.root.num("creation date"); if (cd) o += "Created:       " + DateStr(cd) + "\n";
    std::vector<std::string> trs; std::string an = t.root.str("announce"); if (!an.empty()) trs.push_back(an);
    if (const BVal* al = t.root.get("announce-list")) for (auto& tier : al->l) for (auto& u : tier.l) if (u.t == BVal::STR && std::find(trs.begin(), trs.end(), u.s) == trs.end()) trs.push_back(u.s);
    o += "Trackers:      " + std::to_string(trs.size()) + "\n"; for (auto& u : trs) o += "  " + u + "\n";
    if (const BVal* ul = t.root.get("url-list")) { o += "Web seeds:\n"; if (ul->t == BVal::STR) o += "  " + ul->s + "\n"; else for (auto& u : ul->l) o += "  " + u.s + "\n"; }
    int nf = 0; for (auto& f : t.files) if (!f.pad) nf++;
    o += "Files:         " + std::to_string(nf) + "\n"; int shown = 0;
    for (auto& f : t.files) { if (f.pad) continue; if (shown++ >= 300) { o += "  ... " + std::to_string(nf - 300) + " more\n"; break; } o += "  " + Human(f.len) + "\t" + JoinPath(f.path); if (t.v2 && f.root.size() == 32) o += "\t[root " + ToHex(f.root).substr(0, 16) + "...]"; o += "\n"; }
    if (t.v2 && t.v1) o += "Note: hybrid torrents list pad files as hidden entries; they are not shown above.\n";
    // sanity warnings
    if (t.v1 && t.pieces.size() % 20) o += "WARNING: the pieces string is not a multiple of 20 bytes\n";
    if (t.pieceLen < 16384 || (t.pieceLen & (t.pieceLen - 1))) o += std::string("WARNING: piece length is not a power of two >= 16 KiB") + (t.v2 ? " (invalid for v2)" : "") + "\n";
    if (t.v1) { int64_t np = (t.total + t.pieceLen - 1) / t.pieceLen; int64_t padTotal = 0; for (auto& f : t.files) if (f.pad) padTotal += f.len; np = (t.total + padTotal + t.pieceLen - 1) / t.pieceLen; if (np != (int64_t)(t.pieces.size() / 20)) o += "WARNING: piece count does not match the total size\n"; }
    return FromUtf8(o);
}

// ---------------------------------------------------------------- edit
bool eng::EditTorrent(const std::wstring& in, const std::wstring& out, const std::vector<std::string>* trackers, const std::string* comment, const std::string* source, const bool* priv, const std::wstring* setName, std::wstring& err) {
    TInfo t; if (!ParseT(in, t, err)) return false;
    if (BEncode(t.info) != t.infoRaw) { err = L"The info dictionary is not canonically encoded; editing would change it unpredictably. Nothing written."; return false; }
    BVal root = t.root; BVal info = t.info; bool infoChanged = false;
    if (trackers) {
        root.d.erase("announce"); root.d.erase("announce-list");
        std::vector<std::string> v; for (auto u : *trackers) { while (!u.empty() && isspace((unsigned char)u.back())) u.pop_back(); while (!u.empty() && isspace((unsigned char)u[0])) u.erase(0, 1); if (!u.empty()) v.push_back(u); }
        if (!v.empty()) { root["announce"] = BVal::Str(v[0]); BVal al = BVal::List(); for (auto& u : v) { BVal tier = BVal::List(); tier.l.push_back(BVal::Str(u)); al.l.push_back(tier); } root["announce-list"] = al; }
    }
    if (comment) { if (comment->empty()) root.d.erase("comment"); else root["comment"] = BVal::Str(*comment); }
    if (source) { std::string cur = info.str("source"); if (cur != *source) { if (source->empty()) info.d.erase("source"); else info["source"] = BVal::Str(*source); infoChanged = true; } }
    if (priv) { bool cur = info.num("private") == 1; if (cur != *priv) { if (*priv) info["private"] = BVal::Int(1); else info.d.erase("private"); infoChanged = true; } }
    if (setName) { std::string n = ToUtf8(*setName); if (!n.empty() && n != t.name) { info["name"] = BVal::Str(n); infoChanged = true; } }
    root["info"] = info; root["created by"] = BVal::Str(APP_NAME_A " " APP_VERSION_A);
    if (!WriteWholeFileAtomic(out, BEncode(root))) { err = L"Cannot write the output file"; return false; }
    err = infoChanged ? L"Saved. The info-hash changed (private flag, source or name is part of the hash), so this is a different swarm from the original." : L"Saved. The info-hash is unchanged.";
    return true;
}

// ---------------------------------------------------------------- verify without adding
struct VFile { std::wstring path; int64_t len = 0, off = 0; bool pad = false; std::vector<std::string> rel; bytes root; };
std::wstring eng::VerifyTorrentData(const std::wstring& torrentPath, const std::wstring& dataDir, volatile double* progress, volatile bool* cancel) {
    TInfo t; std::wstring err; if (!ParseT(torrentPath, t, err)) return L"Error: " + err;
    std::wstring base = dataDir; while (!base.empty() && (base.back() == L'\\' || base.back() == L'/')) base.pop_back();
    std::vector<VFile> fl; int64_t off = 0;
    for (auto& f : t.files) {
        VFile v; v.len = f.len; v.pad = f.pad; v.off = off; v.rel = f.path; v.root = f.root;
        std::wstring p = base; if (t.multi) p += L"\\" + FromUtf8(t.name); for (auto& c : f.path) { if (t.multi || !(f.path.size() == 1)) p += L"\\" + FromUtf8(c); }
        if (!t.multi) p = base + L"\\" + FromUtf8(t.name);
        v.path = p; off += f.len; fl.push_back(v);
    }
    std::string o; int missing = 0, wrongSize = 0, nf = 0;
    for (auto& f : fl) { if (f.pad) continue; nf++; std::error_code ec; auto sz = fs::file_size(P(f.path), ec); if (ec) { missing++; o += "MISSING   " + JoinPath(f.rel) + "\n"; } else if ((int64_t)sz != f.len) { wrongSize++; o += "SIZE      " + JoinPath(f.rel) + " (" + std::to_string((long long)sz) + " bytes on disk, torrent says " + std::to_string((long long)f.len) + ")\n"; } }
    int64_t good = 0, bad = 0; std::vector<char> buf;
    if (t.v1) {
        int64_t np = (int64_t)(t.pieces.size() / 20), total = off; std::vector<std::vector<char>> dummy; size_t fi = 0; FILE* cur = nullptr; size_t curIdx = (size_t)-1; std::vector<int64_t> badList;
        buf.resize((size_t)t.pieceLen);
        for (int64_t pi = 0; pi < np; pi++) {
            if (cancel && *cancel) { if (cur) fclose(cur); return L"Cancelled"; }
            int64_t ps = pi * t.pieceLen, pl = std::min<int64_t>(t.pieceLen, total - ps); bool ok = true; int64_t got = 0;
            while (got < pl) {
                int64_t pos = ps + got; while (fi < fl.size() && fl[fi].off + fl[fi].len <= pos) fi++;
                if (fi >= fl.size()) { ok = false; break; }
                VFile& f = fl[fi]; int64_t inF = pos - f.off, n = std::min<int64_t>(pl - got, f.len - inF);
                if (f.pad) { memset(&buf[(size_t)got], 0, (size_t)n); got += n; continue; }
                if (curIdx != fi) { if (cur) fclose(cur); cur = OpenR(f.path); curIdx = fi; }
                if (!cur) { ok = false; memset(&buf[(size_t)got], 0, (size_t)n); got += n; continue; }
                fseek(cur, (long)inF, SEEK_SET); size_t r = fread(&buf[(size_t)got], 1, (size_t)n, cur); if ((int64_t)r != n) { ok = false; memset(&buf[(size_t)got + r], 0, (size_t)n - r); }
                got += n;
            }
            if (ok && Sha1Of(buf.data(), (size_t)pl) == t.pieces.substr((size_t)pi * 20, 20)) good++; else { bad++; if (badList.size() < 20) badList.push_back(pi); }
            if (progress) *progress = (double)(pi + 1) / np; fi = 0; // pieces are visited in order; restart the file cursor cheaply below
            while (fi < fl.size() && fl[fi].off + fl[fi].len <= (pi + 1) * t.pieceLen) fi++;
            if (fi > 0) fi--; curIdx = (size_t)-1; if (cur) { fclose(cur); cur = nullptr; }
        }
        if (cur) fclose(cur);
        o += "\nPieces OK:     " + std::to_string((long long)good) + " / " + std::to_string((long long)np) + "\n";
        if (bad) { o += "Pieces bad:    " + std::to_string((long long)bad) + " (first: "; for (size_t i = 0; i < badList.size(); i++) o += (i ? ", " : "") + std::to_string((long long)badList[i]); o += ")\n"; }
    } else if (t.v2) {
        int bpp = (int)(t.pieceLen / 16384); int idx = 0, nfv = 0;
        for (auto& f : fl) {
            idx++; if (f.len == 0) continue; nfv++; if (cancel && *cancel) return L"Cancelled";
            std::vector<std::array<uint8_t, 32>> leaves; FILE* h = OpenR(f.path);
            bool ok = h != nullptr; std::vector<char> b(16384);
            if (h) { int64_t left = f.len; while (left > 0) { size_t n = (size_t)std::min<int64_t>(left, 16384); size_t r = fread(b.data(), 1, n, h); if (r != n) { ok = false; break; } std::array<uint8_t, 32> d; Sha256Bin(b.data(), n, d.data()); leaves.push_back(d); left -= n; } fclose(h); }
            bytes root, layer; if (ok) V2MerkleFile(leaves, bpp, root, layer);
            if (ok && root == f.root) good++; else bad++;
            if (progress) *progress = (double)nfv / std::max<size_t>(1, fl.size());
        }
        o += "\nFiles OK:      " + std::to_string((long long)good) + " / " + std::to_string((long long)(good + bad)) + "\n";
    }
    std::string head = "Torrent: " + t.name + "\nData:    " + ToUtf8(dataDir) + "\nFiles:   " + std::to_string(nf) + " (" + std::to_string(missing) + " missing, " + std::to_string(wrongSize) + " wrong size)\n";
    std::string verdict = (bad == 0 && missing == 0 && wrongSize == 0) ? "\nRESULT: data matches the torrent exactly.\n" : "\nRESULT: data does NOT match the torrent.\n";
    return FromUtf8(head + o + verdict);
}

// ---------------------------------------------------------------- create (v1 / hybrid / v2)
struct CFile { std::wstring abs; std::vector<std::string> rel; int64_t len = 0; };
static void Gather(const fs::path& dir, std::vector<std::string> rel, std::vector<CFile>& out) {
    std::error_code ec; std::vector<fs::directory_entry> ents; for (auto& e : fs::directory_iterator(dir, ec)) ents.push_back(e);
    for (auto& e : ents) {
        std::string n = e.path().filename().string(); if (n.empty() || n[0] == '.') continue;
        auto rel2 = rel; rel2.push_back(n);
        if (e.is_directory(ec)) Gather(e.path(), rel2, out); else if (e.is_regular_file(ec)) { CFile f; f.abs = W(e.path()); f.rel = rel2; f.len = (int64_t)e.file_size(ec); out.push_back(f); }
    }
}
bool eng::CreateTorrentEx(const std::wstring& srcIn, const std::vector<std::string>& trackers, const std::string& comment, bool isPrivate, int64_t pieceLen, int mode, const std::wstring& outFile, volatile double* progress, volatile bool* cancel, std::wstring& err) {
    if (mode == 0) return eng::CreateTorrent(srcIn, trackers, comment, isPrivate, pieceLen, outFile, progress, cancel, err);
    std::wstring src = srcIn; while (src.size() > 1 && (src.back() == L'\\' || src.back() == L'/')) src.pop_back();
    std::error_code ec; fs::path sp = P(src); if (!fs::exists(sp, ec)) { err = L"Source not found"; return false; }
    bool dir = fs::is_directory(sp, ec); std::string name = sp.filename().string(); std::vector<CFile> files;
    if (dir) { Gather(sp, {}, files); std::sort(files.begin(), files.end(), [](const CFile& a, const CFile& b) { return a.rel < b.rel; }); }
    else { CFile f; f.abs = src; f.rel = { name }; f.len = (int64_t)fs::file_size(sp, ec); files.push_back(f); }
    int64_t total = 0; for (auto& f : files) total += f.len; if (files.empty() || total == 0) { err = L"Nothing to share (empty)"; return false; }
    if (pieceLen <= 0) { pieceLen = 16384; while (pieceLen < 16 * 1024 * 1024 && total / pieceLen > 1500) pieceLen *= 2; }
    if (pieceLen < 16384 || (pieceLen & (pieceLen - 1))) { err = L"Piece length must be a power of two, at least 16 KiB, for v2 and hybrid torrents"; return false; }
    int bpp = (int)(pieceLen / 16384); bool hybrid = mode == 1;
    // v2 tree order: the file tree is a sorted dictionary, so the v1 file list must follow the same depth-first order
    struct Tree { std::map<std::string, Tree> kids; int fileIdx = -1; };
    Tree rootT; for (size_t i = 0; i < files.size(); i++) { Tree* n = &rootT; for (auto& c : files[i].rel) n = &n->kids[c]; n->fileIdx = (int)i; }
    std::vector<int> order; std::function<void(Tree&)> walk = [&](Tree& n) { for (auto& kv : n.kids) { if (kv.second.fileIdx >= 0 && kv.second.kids.empty()) order.push_back(kv.second.fileIdx); else walk(kv.second); } }; walk(rootT);
    std::vector<bytes> roots(files.size()); std::map<bytes, bytes> layers; bytes v1pieces; std::vector<char> pbuf(hybrid ? (size_t)pieceLen : 0); size_t fill = 0; int64_t done = 0;
    auto feed = [&](const char* d, size_t n) { size_t off = 0; while (off < n) { size_t k = std::min(n - off, (size_t)pieceLen - fill); memcpy(&pbuf[fill], d + off, k); fill += k; off += k; if (fill == (size_t)pieceLen) { v1pieces += Sha1Of(pbuf.data(), fill); fill = 0; } } };
    BVal v1files = BVal::List();
    for (size_t oi = 0; oi < order.size(); oi++) {
        CFile& f = files[order[oi]];
        FILE* h = OpenR(f.abs);
        if (!h) { err = L"Cannot read " + f.abs; return false; }
        std::vector<std::array<uint8_t, 32>> leaves; std::vector<char> b(16384); int64_t left = f.len;
        while (left > 0) {
            if (cancel && *cancel) { fclose(h); err = L"Cancelled"; return false; }
            size_t n = (size_t)std::min<int64_t>(left, 16384); size_t r = fread(b.data(), 1, n, h); if (r != n) { fclose(h); err = L"Read error on " + f.abs; return false; }
            std::array<uint8_t, 32> d; Sha256Bin(b.data(), n, d.data()); leaves.push_back(d); if (hybrid) feed(b.data(), n); left -= n; done += n; if (progress) *progress = (double)done / total;
        }
        fclose(h);
        bytes layer; if (f.len > 0) V2MerkleFile(leaves, bpp, roots[order[oi]], layer); if (!layer.empty()) layers[roots[order[oi]]] = layer;
        if (hybrid) {
            BVal fe = BVal::Dict(); fe["length"] = BVal::Int(f.len); BVal pl = BVal::List(); for (auto& c : f.rel) pl.l.push_back(BVal::Str(c)); fe["path"] = pl; v1files.l.push_back(fe);
            int64_t padLen = (pieceLen - (f.len % pieceLen)) % pieceLen;
            if (padLen && oi + 1 < order.size()) { std::vector<char> z((size_t)padLen, 0); feed(z.data(), z.size()); BVal pe = BVal::Dict(); pe["length"] = BVal::Int(padLen); pe["attr"] = BVal::Str("p"); BVal pp = BVal::List(); pp.l.push_back(BVal::Str(".pad")); pp.l.push_back(BVal::Str(std::to_string((long long)padLen))); pe["path"] = pp; v1files.l.push_back(pe); }
        }
    }
    if (hybrid && fill) v1pieces += Sha1Of(pbuf.data(), fill);
    // file tree
    std::function<BVal(Tree&)> build = [&](Tree& n) -> BVal { BVal d = BVal::Dict(); for (auto& kv : n.kids) { if (kv.second.fileIdx >= 0 && kv.second.kids.empty()) { BVal leaf = BVal::Dict(); leaf["length"] = BVal::Int(files[kv.second.fileIdx].len); if (files[kv.second.fileIdx].len > 0) leaf["pieces root"] = BVal::Str(roots[kv.second.fileIdx]); BVal wrap = BVal::Dict(); wrap.d[""] = leaf; d.d[kv.first] = wrap; } else d.d[kv.first] = build(kv.second); } return d; };
    BVal info = BVal::Dict(); info["name"] = BVal::Str(name); info["piece length"] = BVal::Int(pieceLen); info["meta version"] = BVal::Int(2); info["file tree"] = build(rootT);
    if (hybrid) { info["pieces"] = BVal::Str(v1pieces); if (dir) info["files"] = v1files; else info["length"] = BVal::Int(files[0].len); }
    if (isPrivate) info["private"] = BVal::Int(1);
    BVal root = BVal::Dict(); root["info"] = info; BVal pl = BVal::Dict(); for (auto& kv : layers) pl.d[kv.first] = BVal::Str(kv.second); root["piece layers"] = pl;
    std::vector<std::string> trs; for (auto u : trackers) { while (!u.empty() && isspace((unsigned char)u.back())) u.pop_back(); while (!u.empty() && isspace((unsigned char)u[0])) u.erase(0, 1); if (!u.empty()) trs.push_back(u); }
    if (!trs.empty()) { root["announce"] = BVal::Str(trs[0]); BVal al = BVal::List(); for (auto& u : trs) { BVal tier = BVal::List(); tier.l.push_back(BVal::Str(u)); al.l.push_back(tier); } root["announce-list"] = al; }
    if (!comment.empty()) root["comment"] = BVal::Str(comment);
    root["created by"] = BVal::Str(APP_NAME_A " " APP_VERSION_A); root["creation date"] = BVal::Int(UnixNow());
    if (!WriteWholeFileAtomic(outFile, BEncode(root))) { err = L"Cannot write the .torrent file"; return false; }
    return true;
}

// ---------------------------------------------------------------- import from other clients
static std::string HashOfTorrent(const bytes& raw, std::wstring& name, int64_t& size) {
    BDecoder d(raw); BVal r = d.parse(); if (d.err || r.t != BVal::DICT || !d.infoEnd) return "";
    bytes infoRaw = raw.substr(d.infoStart, d.infoEnd - d.infoStart); const BVal* in = r.get("info"); if (!in) return "";
    name = FromUtf8(in->str("name")); size = in->num("length"); if (const BVal* fl = in->get("files")) for (auto& f : fl->l) size += f.num("length");
    if (size == 0) if (const BVal* ft = in->get("file tree")) { std::vector<TFile> v; std::vector<std::string> p; WalkTree(*ft, p, v); for (auto& f : v) size += f.len; }
    if (in->str("pieces").empty() && in->num("meta version") == 2) { uint8_t h[32]; Sha256Bin(infoRaw.data(), infoRaw.size(), h); return ToHex(bytes((char*)h, 20)); }
    return ToHex(Sha1Of(infoRaw.data(), infoRaw.size()));
}
static std::wstring DirName(std::wstring p) { while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) p.pop_back(); size_t s = p.find_last_of(L"\\/"); return s == std::wstring::npos ? L"" : p.substr(0, s); }
struct ClientDir { std::wstring client; std::wstring dir; int kind; }; // kind: 0 plain, 1 qBittorrent, 2 uTorrent/BitTorrent, 3 Transmission, 4 Deluge, 5 Vuze/BiglyBT
static void ScanDir(const ClientDir& cd, std::vector<ImportItem>& out, std::set<std::string>& seen, int depth) {
    std::error_code ec; if (!fs::is_directory(P(cd.dir), ec)) return;
    std::map<std::string, std::wstring> savePath, category; // info-hash hex -> save dir
    std::map<std::wstring, std::wstring> saveByFile;        // torrent file name -> save dir (uTorrent resume.dat, Vuze downloads.config)
    if (cd.kind == 2) { bytes raw; if (ReadWholeFile(cd.dir + L"\\resume.dat", raw)) { BVal r; if (BDecode(raw, r) && r.t == BVal::DICT) for (auto& kv : r.d) if (kv.second.t == BVal::DICT && kv.first.size() > 8 && kv.first.substr(kv.first.size() - 8) == ".torrent") { std::wstring path = FromUtf8(kv.second.str("path")); std::wstring cap = FromUtf8(kv.second.str("caption")); if (!path.empty()) saveByFile[FromUtf8(kv.first)] = DirName(path); (void)cap; } } }
    if (cd.kind == 5) { bytes raw; if (ReadWholeFile(DirName(cd.dir) + L"\\downloads.config", raw) || ReadWholeFile(cd.dir + L"\\downloads.config", raw)) { BVal r; if (BDecode(raw, r)) if (const BVal* dl = r.get("downloads")) for (auto& e : dl->l) { std::wstring tp = FromUtf8(e.str("torrent")), sd = FromUtf8(e.str("save_dir")); if (!tp.empty() && !sd.empty()) { size_t s = tp.find_last_of(L"\\/"); saveByFile[s == std::wstring::npos ? tp : tp.substr(s + 1)] = sd; } } } }
    if (cd.kind == 4) { bytes raw; if (ReadWholeFile(DirName(cd.dir) + L"\\torrents.fastresume", raw)) { BVal r; if (BDecode(raw, r) && r.t == BVal::DICT) for (auto& kv : r.d) { BVal fr; if (kv.second.t == BVal::STR && BDecode(kv.second.s, fr)) { std::string sp = fr.str("save_path"); if (!sp.empty()) savePath[kv.first.size() == 20 ? ToHex(kv.first) : kv.first] = FromUtf8(sp); } } } }
    std::vector<fs::path> dirs;
    for (auto& e : fs::directory_iterator(P(cd.dir), ec)) {
        if (e.is_directory(ec)) { if (depth > 0) dirs.push_back(e.path()); continue; }
        std::wstring fn = e.path().filename().wstring(); if (LowerCase(fn).size() < 9 || LowerCase(fn).substr(fn.size() - 8) != L".torrent") continue;
        bytes raw; if (!ReadWholeFile(W(e.path()), raw)) continue; std::wstring name; int64_t size = 0; std::string hex = HashOfTorrent(raw, name, size); if (hex.empty() || !seen.insert(hex).second) continue;
        ImportItem it; it.client = cd.client; it.torrentPath = W(e.path()); it.name = name; it.size = size;
        std::wstring stem = fn.substr(0, fn.size() - 8);
        if (cd.kind == 1) { bytes fr; if (ReadWholeFile(cd.dir + L"\\" + stem + L".fastresume", fr)) { BVal r; if (BDecode(fr, r)) { std::string sp = r.str("qBt-savePath", r.str("save_path")); if (!sp.empty()) it.savePath = FromUtf8(sp); std::string cat = r.str("qBt-category"); if (!cat.empty()) it.category = FromUtf8(cat); } } }
        else if (cd.kind == 3) { std::wstring rp = DirName(cd.dir) + L"\\resume\\" + stem + L".resume"; bytes fr; if (ReadWholeFile(rp, fr)) { BVal r; if (BDecode(fr, r)) { std::string d = r.str("destination"); if (!d.empty()) it.savePath = FromUtf8(d); } } }
        else if (cd.kind == 4) { auto f = savePath.find(hex); if (f != savePath.end()) it.savePath = f->second; }
        else { auto f = saveByFile.find(fn); if (f != saveByFile.end()) it.savePath = f->second; }
        out.push_back(it);
    }
    for (auto& d : dirs) { ClientDir c2 = cd; c2.dir = W(d); ScanDir(c2, out, seen, depth - 1); }
}
std::vector<ImportItem> eng::ImportScan(const std::wstring& extraFolder) {
    std::vector<ClientDir> dirs; std::wstring ad = EnvVar(L"APPDATA"), la = EnvVar(L"LOCALAPPDATA"), root = EnvVar(L"BITTI_IMPORT_ROOT");
    if (!root.empty()) { ad = root + L"\\Roaming"; la = root + L"\\Local"; }
    if (!la.empty()) { dirs.push_back({ L"qBittorrent", la + L"\\qBittorrent\\BT_backup", 1 }); dirs.push_back({ L"Transmission", la + L"\\transmission\\torrents", 3 }); }
    if (!ad.empty()) {
        dirs.push_back({ L"qBittorrent", ad + L"\\qBittorrent\\BT_backup", 1 }); dirs.push_back({ L"µTorrent", ad + L"\\uTorrent", 2 }); dirs.push_back({ L"BitTorrent", ad + L"\\BitTorrent", 2 });
        dirs.push_back({ L"µTorrent Web", ad + L"\\uTorrent Web", 2 }); dirs.push_back({ L"Deluge", ad + L"\\deluge\\state", 4 }); dirs.push_back({ L"Transmission", ad + L"\\transmission\\torrents", 3 });
        dirs.push_back({ L"BiglyBT", ad + L"\\BiglyBT\\torrents", 5 }); dirs.push_back({ L"Vuze", ad + L"\\Azureus\\torrents", 5 }); dirs.push_back({ L"Vuze", ad + L"\\Vuze\\torrents", 5 }); dirs.push_back({ L"Tixati", ad + L"\\Tixati", 0 });
    }
    if (!extraFolder.empty()) dirs.push_back({ L"Folder", extraFolder, 0 });
    std::vector<ImportItem> out; std::set<std::string> seen;
    { Lock l; for (auto t : g_torrents) seen.insert(ToHex(t->ih)); } // anything already in the list is not offered again
    for (auto& d : dirs) ScanDir(d, out, seen, d.kind == 0 ? 2 : 0);
    return out;
}
int eng::ImportAdd(const std::vector<ImportItem>& items, bool paused, std::wstring& err) {
    int n = 0; err.clear();
    for (auto& it : items) {
        if (!it.selected) continue; std::wstring e; std::wstring sd = it.savePath; if (sd.empty()) sd = eng::GetSettings().downloadDir;
        int id = eng::AddTorrentFile(it.torrentPath, sd, paused, e, nullptr, it.category);
        if (id > 0 && e.empty()) n++; else if (!e.empty() && e != L"This torrent is already in the list") err += it.name + L": " + e + L"\n";
    }
    return n;
}
