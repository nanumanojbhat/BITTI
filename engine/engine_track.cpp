// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// engine_track.cpp - data accountant (daily/weekly/monthly usage + limits) and download provenance (SHA-256 per file).
#include "internal.h"
#include <map>
#include <ctime>

// ---------------------------------------------------------------- SHA-256
namespace {
struct Sha256 {
    uint32_t h[8]; uint64_t len = 0; uint8_t buf[64]; size_t n = 0;
    Sha256() { static const uint32_t i[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19}; memcpy(h, i, sizeof h); }
    static uint32_t R(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
    void block(const uint8_t* p) {
        static const uint32_t K[64] = {
            0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
            0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
            0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
            0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
        uint32_t w[64]; for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[i*4] << 24 | (uint32_t)p[i*4+1] << 16 | (uint32_t)p[i*4+2] << 8 | p[i*4+3];
        for (int i = 16; i < 64; i++) { uint32_t s0 = R(w[i-15], 7) ^ R(w[i-15], 18) ^ (w[i-15] >> 3), s1 = R(w[i-2], 17) ^ R(w[i-2], 19) ^ (w[i-2] >> 10); w[i] = w[i-16] + s0 + w[i-7] + s1; }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; i++) {
            uint32_t S1 = R(e, 6) ^ R(e, 11) ^ R(e, 25), ch = (e & f) ^ (~e & g), t1 = hh + S1 + ch + K[i] + w[i];
            uint32_t S0 = R(a, 2) ^ R(a, 13) ^ R(a, 22), mj = (a & b) ^ (a & c) ^ (b & c), t2 = S0 + mj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    void update(const uint8_t* p, size_t l) {
        len += l;
        while (l) { size_t k = std::min(l, 64 - n); memcpy(buf + n, p, k); n += k; p += k; l -= k; if (n == 64) { block(buf); n = 0; } }
    }
    std::string hex() {
        uint64_t bits = len * 8; uint8_t pad = 0x80; update(&pad, 1); uint8_t z = 0; while (n != 56) update(&z, 1);
        uint8_t lb[8]; for (int i = 0; i < 8; i++) lb[i] = (uint8_t)(bits >> (56 - 8 * i)); update(lb, 8);
        char o[65]; for (int i = 0; i < 8; i++) snprintf(o + i * 8, 9, "%08x", h[i]); return o;
    }
};
}
std::string Sha256Hex(const void* d, size_t n) { Sha256 s; s.update((const uint8_t*)d, n); return s.hex(); }
void Sha256Bin(const void* d, size_t n, uint8_t out[32]) {
    Sha256 s; s.update((const uint8_t*)d, n);
    uint64_t bits = s.len * 8; uint8_t pad = 0x80; s.update(&pad, 1); uint8_t z = 0; while (s.n != 56) s.update(&z, 1);
    uint8_t lb[8]; for (int i = 0; i < 8; i++) lb[i] = (uint8_t)(bits >> (56 - 8 * i)); s.update(lb, 8);
    for (int i = 0; i < 8; i++) { out[i*4] = (uint8_t)(s.h[i] >> 24); out[i*4+1] = (uint8_t)(s.h[i] >> 16); out[i*4+2] = (uint8_t)(s.h[i] >> 8); out[i*4+3] = (uint8_t)s.h[i]; }
}
bool Sha256SelfTest() { return Sha256Hex("abc", 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"; }

// ---------------------------------------------------------------- data accountant
bool g_dataBlock = false;
static std::map<int, std::pair<int64_t, int64_t>> g_days;   // yyyymmdd -> (down, up)
static bool g_acctDirty = false; static u64 g_acctSaved = 0; static bool g_acctLoaded = false; static bool g_limitAnnounced = false;

static int TodayKey() { SYSTEMTIME st; GetLocalTime(&st); return st.wYear * 10000 + st.wMonth * 100 + st.wDay; }
static int DaySerial(int key) { // days since 1970-01-01
    int y = key / 10000, m = key / 100 % 100, d = key % 100; y -= m <= 2; int era = (y >= 0 ? y : y - 399) / 400; unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1; unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy; return era * 146097 + (int)doe - 719468;
}
static std::wstring AcctPath() { return g_dataDir + L"\\usage.dat"; }
void AcctInit() {
    g_days.clear(); g_dataBlock = false; g_limitAnnounced = false; g_acctLoaded = true; g_acctSaved = NowMs();
    bytes raw; if (!ReadWholeFile(AcctPath(), raw)) return;
    BVal d; if (!BDecode(raw, d) || d.t != BVal::DICT) return;
    const BVal* l = d.get("d"); if (!l || l->t != BVal::LIST) return;
    for (auto& e : l->l) if (e.t == BVal::LIST && e.l.size() >= 3) { int k = (int)e.l[0].i; if (k > 19000101 && k < 29991231) g_days[k] = { e.l[1].i, e.l[2].i }; }
}
void AcctFlush(bool force) {
    if (!g_acctLoaded || (!g_acctDirty && !force)) return; u64 now = NowMs(); if (!force && now - g_acctSaved < 60000) return;
    int today = TodayKey(), cutoff = DaySerial(today) - 800;
    for (auto it = g_days.begin(); it != g_days.end();) { if (DaySerial(it->first) < cutoff) it = g_days.erase(it); else ++it; }
    BVal l = BVal::List(); for (auto& kv : g_days) { BVal e = BVal::List(); e.l.push_back(BVal::Int(kv.first)); e.l.push_back(BVal::Int(kv.second.first)); e.l.push_back(BVal::Int(kv.second.second)); l.l.push_back(e); }
    BVal d = BVal::Dict(); d["d"] = l; WriteWholeFileAtomic(AcctPath(), BEncode(d)); g_acctDirty = false; g_acctSaved = now;
}
void AcctAdd(int64_t down, int64_t up) {
    if (!g_acctLoaded || (down <= 0 && up <= 0)) return;
    auto& e = g_days[TodayKey()]; e.first += std::max<int64_t>(down, 0); e.second += std::max<int64_t>(up, 0); g_acctDirty = true;
}
static void Summarize(UsageSummary& s) {
    s = UsageSummary(); int today = TodayKey(), ts = DaySerial(today), wstart = ts - ((ts + 3) % 7); // Monday-based calendar week
    for (auto& kv : g_days) {
        s.allDown += kv.second.first; s.allUp += kv.second.second;
        if (kv.first == today) { s.todayDown = kv.second.first; s.todayUp = kv.second.second; }
        if (DaySerial(kv.first) >= wstart && kv.first <= today) { s.weekDown += kv.second.first; s.weekUp += kv.second.second; }
        if (kv.first / 100 == today / 100) { s.monthDown += kv.second.first; s.monthUp += kv.second.second; }
    }
}
// once a second: enforce the configured data limit (pauses everything until the period rolls over or the limit is raised)
void AcctEnforce() {
    bool block = false;
    if (g_set.dataLimitMB > 0 && g_set.dataLimitPeriod > 0) {
        UsageSummary s; Summarize(s); int64_t used = 0;
        switch (g_set.dataLimitPeriod) { case 1: used = s.todayDown + (g_set.dataLimitCountUp ? s.todayUp : 0); break; case 2: used = s.weekDown + (g_set.dataLimitCountUp ? s.weekUp : 0); break; default: used = s.monthDown + (g_set.dataLimitCountUp ? s.monthUp : 0); }
        block = used >= (int64_t)g_set.dataLimitMB * 1024 * 1024;
    }
    if (block && !g_limitAnnounced) { g_limitAnnounced = true; EnginePushEvent(L"Data limit reached", L"Transfers are paused until the period resets or you raise the limit."); }
    if (!block) g_limitAnnounced = false;
    g_dataBlock = block;
}
void eng::GetUsage(std::vector<UsageDay>& days, UsageSummary& sum) {
    Lock l; days.clear(); for (auto it = g_days.rbegin(); it != g_days.rend() && days.size() < 120; ++it) days.push_back({ it->first, it->second.first, it->second.second }); Summarize(sum);
}

// ---------------------------------------------------------------- provenance
static std::vector<ProvRecord> g_prov;
static std::wstring ProvPath() { return g_dataDir + L"\\provenance.dat"; }
static bytes ProvEncode() {
    BVal l = BVal::List();
    for (auto& r : g_prov) {
        BVal d = BVal::Dict(); d["n"] = BVal::Str(ToUtf8(r.name)); d["h"] = BVal::Str(ToUtf8(r.hashHex)); d["s"] = BVal::Str(ToUtf8(r.source)); d["st"] = BVal::Str(ToUtf8(r.status));
        d["sz"] = BVal::Int(r.size); d["t"] = BVal::Int(r.completed); d["p"] = BVal::Str(ToUtf8(r.savePath)); d["tr"] = BVal::Str(ToUtf8(r.trackers));
        BVal fl = BVal::List(); for (auto& f : r.files) { BVal e = BVal::Dict(); e["p"] = BVal::Str(ToUtf8(f.path)); e["sz"] = BVal::Int(f.size); e["sha"] = BVal::Str(f.sha256); fl.l.push_back(e); } d["f"] = fl;
        l.l.push_back(d);
    }
    BVal d = BVal::Dict(); d["r"] = l; return BEncode(d);
}
void ProvInit() {
    g_prov.clear(); bytes raw; if (!ReadWholeFile(ProvPath(), raw)) return;
    BVal d; if (!BDecode(raw, d) || d.t != BVal::DICT) return; const BVal* l = d.get("r"); if (!l || l->t != BVal::LIST) return;
    for (auto& e : l->l) {
        if (e.t != BVal::DICT) continue; ProvRecord r; r.name = FromUtf8(e.str("n")); r.hashHex = FromUtf8(e.str("h")); r.source = FromUtf8(e.str("s")); r.status = FromUtf8(e.str("st"));
        r.size = e.num("sz"); r.completed = e.num("t"); r.savePath = FromUtf8(e.str("p")); r.trackers = FromUtf8(e.str("tr"));
        if (const BVal* fl = e.get("f")) if (fl->t == BVal::LIST) for (auto& f : fl->l) { ProvFile pf; pf.path = FromUtf8(f.str("p")); pf.size = f.num("sz"); pf.sha256 = f.str("sha"); r.files.push_back(pf); }
        g_prov.push_back(r);
    }
}
void eng::GetProvenance(std::vector<ProvRecord>& out) { Lock l; out.assign(g_prov.rbegin(), g_prov.rend()); }
bool eng::ExportProvenance(const std::wstring& path) {
    Lock l; std::string s = "\xEF\xBB\xBFtorrent,infohash,completed_utc,source,status,file,size,sha256\r\n";
    auto q = [](const std::wstring& w) { std::string u = ToUtf8(w), o = "\""; for (char c : u) { if (c == '"') o += "\"\""; else o += c; } return o + "\""; };
    for (auto& r : g_prov) {
        time_t tt = (time_t)r.completed; tm m; char ts[32] = "";
#ifdef _WIN32
        gmtime_s(&m, &tt);
#else
        gmtime_r(&tt, &m);
#endif
        strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &m);
        if (r.files.empty()) s += q(r.name) + "," + ToUtf8(r.hashHex) + "," + ts + "," + q(r.source) + "," + q(r.status) + ",,,\r\n";
        for (auto& f : r.files) s += q(r.name) + "," + ToUtf8(r.hashHex) + "," + ts + "," + q(r.source) + "," + q(r.status) + "," + q(f.path) + "," + std::to_string((long long)f.size) + "," + f.sha256 + "\r\n";
    }
    return WriteWholeFileAtomic(path, bytes(s));
}

struct ProvThreadArg { ProvJob job; };
static DWORD WINAPI ProvThread(LPVOID a) {
    ProvThreadArg* arg = (ProvThreadArg*)a; ProvRecord r; const ProvJob& j = arg->job;
    r.name = j.name; r.hashHex = j.hashHex; r.source = j.source; r.size = j.total; r.completed = j.completed; r.savePath = j.root; r.trackers = j.trackers;
    r.status = L"Verified: every piece matched the torrent's SHA-1 hashes";
    bool allOk = true;
    for (auto& f : j.files) {
        ProvFile pf; pf.path = f.first; pf.size = f.second.second; pf.sha256 = "";
        HANDLE h = CreateFileW(f.second.first.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            Sha256 s; std::vector<uint8_t> buf(1 << 20); DWORD got = 0; int64_t total = 0;
            while (g_running && ReadFile(h, buf.data(), (DWORD)buf.size(), &got, nullptr) && got) { s.update(buf.data(), got); total += got; }
            CloseHandle(h); if (g_running && total == pf.size) pf.sha256 = s.hex(); else allOk = false;
        } else allOk = false;
        r.files.push_back(pf);
        if (!g_running) break;
    }
    if (!allOk) r.status += L" (some file hashes could not be computed)";
    if (g_running) { Lock l; g_prov.push_back(r); while (g_prov.size() > 3000) g_prov.erase(g_prov.begin()); WriteWholeFileAtomic(ProvPath(), ProvEncode()); }
    delete arg; return 0;
}
void ProvStart(const ProvJob& j) {
    ProvThreadArg* a = new ProvThreadArg; a->job = j;
    HANDLE h = CreateThread(nullptr, 0, ProvThread, a, 0, nullptr);
    if (h) { CloseHandle(h); } else delete a;
}

bool eng::HashFile(const std::wstring& path, std::string& hexOut, volatile bool* cancel) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    Sha256 s; std::vector<uint8_t> buf(1 << 20); DWORD got = 0; bool ok = true;
    while (true) { if (cancel && *cancel) { ok = false; break; } if (!ReadFile(h, buf.data(), (DWORD)buf.size(), &got, nullptr)) { ok = false; break; } if (!got) break; s.update(buf.data(), got); }
    CloseHandle(h); if (ok) hexOut = s.hex(); return ok;
}
