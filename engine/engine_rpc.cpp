// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// engine_rpc.cpp - authenticated JSON-RPC server, local streaming server (HTTP Range, playback-aware piece priority),
// browser-extension export, search providers (open sources only)
#include "engine.h"
#include "internal.h"
#include "brand.h"
#include <atomic>
#include <cmath>
#include <functional>

// ================================================================= tiny JSON
struct J {
    enum T { NUL, BOOL, NUM, STR, ARR, OBJ } t = NUL; bool b = false; double n = 0; std::string s; std::vector<J> a; std::vector<std::pair<std::string, J>> o;
    static J Str(const std::string& v) { J j; j.t = STR; j.s = v; return j; }
    static J Num(double v) { J j; j.t = NUM; j.n = v; return j; }
    static J Bool(bool v) { J j; j.t = BOOL; j.b = v; return j; }
    static J Arr() { J j; j.t = ARR; return j; }
    static J Obj() { J j; j.t = OBJ; return j; }
    J& set(const std::string& k, const J& v) { for (auto& kv : o) if (kv.first == k) { kv.second = v; return *this; } o.push_back({ k, v }); return *this; }
    const J* get(const std::string& k) const { for (auto& kv : o) if (kv.first == k) return &kv.second; return nullptr; }
    std::string str(const std::string& k, const std::string& d = "") const { auto v = get(k); return v && v->t == STR ? v->s : d; }
    double num(const std::string& k, double d = 0) const { auto v = get(k); return v ? (v->t == NUM ? v->n : v->t == BOOL ? (v->b ? 1 : 0) : d) : d; }
    bool boolean(const std::string& k, bool d = false) const { auto v = get(k); return v ? (v->t == BOOL ? v->b : v->t == NUM ? v->n != 0 : d) : d; }
};
static void JEsc(const std::string& s, std::string& o) {
    o += '"'; for (unsigned char c : s) { switch (c) { case '"': o += "\\\""; break; case '\\': o += "\\\\"; break; case '\n': o += "\\n"; break; case '\r': o += "\\r"; break; case '\t': o += "\\t"; break; default: if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; } else o += (char)c; } } o += '"';
}
static void JOut(const J& j, std::string& o) {
    switch (j.t) {
    case J::NUL: o += "null"; break; case J::BOOL: o += j.b ? "true" : "false"; break;
    case J::NUM: { char b[48]; double v = std::isfinite(j.n) ? j.n : 0; /* NaN/inf would make the JSON invalid */ if (fabs(v) < 9e15 && v == (double)(int64_t)v) snprintf(b, sizeof b, "%lld", (long long)v); else snprintf(b, sizeof b, "%.6g", v); o += b; break; }
    case J::STR: JEsc(j.s, o); break;
    case J::ARR: o += '['; for (size_t i = 0; i < j.a.size(); i++) { if (i) o += ','; JOut(j.a[i], o); } o += ']'; break;
    case J::OBJ: o += '{'; for (size_t i = 0; i < j.o.size(); i++) { if (i) o += ','; JEsc(j.o[i].first, o); o += ':'; JOut(j.o[i].second, o); } o += '}'; break;
    }
}
static std::string JStr(const J& j) { std::string o; JOut(j, o); return o; }
struct JP {
    const std::string& s; size_t p = 0; int depth = 0; bool err = false; JP(const std::string& x) : s(x) {}
    void ws() { while (p < s.size() && isspace((unsigned char)s[p])) p++; }
    static void Utf8(uint32_t cp, std::string& o) { if (cp < 0x80) o += (char)cp; else if (cp < 0x800) { o += (char)(0xC0 | cp >> 6); o += (char)(0x80 | (cp & 63)); } else if (cp < 0x10000) { o += (char)(0xE0 | cp >> 12); o += (char)(0x80 | ((cp >> 6) & 63)); o += (char)(0x80 | (cp & 63)); } else { o += (char)(0xF0 | cp >> 18); o += (char)(0x80 | ((cp >> 12) & 63)); o += (char)(0x80 | ((cp >> 6) & 63)); o += (char)(0x80 | (cp & 63)); } }
    J val() {
        J j; ws(); if (p >= s.size() || depth > 40) { err = true; return j; }
        char c = s[p];
        if (c == '{') { p++; depth++; j.t = J::OBJ; ws(); if (p < s.size() && s[p] == '}') { p++; depth--; return j; }
            for (;;) { ws(); if (p >= s.size() || s[p] != '"') { err = true; break; } J k = val(); ws(); if (err || p >= s.size() || s[p] != ':') { err = true; break; } p++; J v = val(); if (err) break; j.o.push_back({ k.s, v }); ws(); if (p < s.size() && s[p] == ',') { p++; continue; } if (p < s.size() && s[p] == '}') { p++; break; } err = true; break; }
            depth--; }
        else if (c == '[') { p++; depth++; j.t = J::ARR; ws(); if (p < s.size() && s[p] == ']') { p++; depth--; return j; }
            for (;;) { J v = val(); if (err) break; j.a.push_back(v); ws(); if (p < s.size() && s[p] == ',') { p++; continue; } if (p < s.size() && s[p] == ']') { p++; break; } err = true; break; }
            depth--; }
        else if (c == '"') { p++; j.t = J::STR;
            while (p < s.size() && s[p] != '"') {
                if (s[p] == '\\' && p + 1 < s.size()) { p++; char e = s[p++]; switch (e) { case 'n': j.s += '\n'; break; case 't': j.s += '\t'; break; case 'r': j.s += '\r'; break; case 'b': j.s += '\b'; break; case 'f': j.s += '\f'; break;
                    case 'u': { if (p + 4 > s.size()) { err = true; return j; } uint32_t cp = (uint32_t)strtoul(s.substr(p, 4).c_str(), nullptr, 16); p += 4;
                        if (cp >= 0xD800 && cp < 0xDC00 && p + 6 <= s.size() && s[p] == '\\' && s[p + 1] == 'u') { uint32_t lo = (uint32_t)strtoul(s.substr(p + 2, 4).c_str(), nullptr, 16); if (lo >= 0xDC00 && lo < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); p += 6; } } Utf8(cp, j.s); break; }
                    default: j.s += e; } }
                else j.s += s[p++];
            }
            if (p >= s.size()) err = true; else p++; }
        else if (!s.compare(p, 4, "true")) { p += 4; j.t = J::BOOL; j.b = true; } else if (!s.compare(p, 5, "false")) { p += 5; j.t = J::BOOL; }
        else if (!s.compare(p, 4, "null")) p += 4;
        else if (c == '-' || isdigit((unsigned char)c)) { char* e; j.n = strtod(s.c_str() + p, &e); size_t k = e - s.c_str(); if (k == p) err = true; p = k; j.t = J::NUM; }
        else err = true;
        return j;
    }
};
static bool ParseJson(const std::string& s, J& out) { JP p(s); out = p.val(); p.ws(); return !p.err && p.p == s.size(); }

// ================================================================= small helpers
static std::string B64Decode(const std::string& in) {
    std::string o; int val = 0, bits = -8;
    for (unsigned char c : in) { int d; if (c >= 'A' && c <= 'Z') d = c - 'A'; else if (c >= 'a' && c <= 'z') d = c - 'a' + 26; else if (c >= '0' && c <= '9') d = c - '0' + 52; else if (c == '+' || c == '-') d = 62; else if (c == '/' || c == '_') d = 63; else continue; val = (val << 6) + d; bits += 6; if (bits >= 0) { o += (char)((val >> bits) & 0xFF); bits -= 8; } }
    return o;
}
static std::string Lc(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }
static bool CtEq(const std::string& a, const std::string& b) { if (a.size() != b.size()) return false; unsigned char d = 0; for (size_t i = 0; i < a.size(); i++) d |= (unsigned char)(a[i] ^ b[i]); return d == 0; }
static std::string HexRandom(int nbytes) { bytes r = RandBytes(nbytes); return ToHex(r); }
static std::string PwHash(const std::string& salt, const std::string& pw) { return Sha256Hex((salt + pw).data(), salt.size() + pw.size()); }

// ================================================================= server state
static std::atomic<bool> g_srvRun(false); static SOCKET g_srv = INVALID_SOCKET, g_srv6 = INVALID_SOCKET; static HANDLE g_srvThread = nullptr;
static int g_srvPort = 0; static std::string g_streamToken; static std::atomic<int> g_conns(0);
static CRITICAL_SECTION g_srvCs; static bool g_srvCsInit = false; static std::string g_lastErr;
struct Fail { int n = 0; u64 until = 0; }; static std::map<std::string, Fail> g_fail;

static std::wstring SearchPath() { return g_dataDir + L"\\search.dat"; }

struct HReq { std::string method, path, query, body, ip; std::map<std::string, std::string> h; };
static bool SendAllS(SOCKET s, const char* d, size_t n) { while (n) { int k = send(s, d, (int)std::min<size_t>(n, 1 << 20), 0); if (k <= 0) return false; d += k; n -= k; } return true; }
static void Reply(SOCKET s, int code, const char* ctype, const std::string& body, const std::string& extra = "") {
    const char* st = code == 200 ? "OK" : code == 204 ? "No Content" : code == 206 ? "Partial Content" : code == 400 ? "Bad Request" : code == 401 ? "Unauthorized" : code == 403 ? "Forbidden" : code == 404 ? "Not Found" : code == 416 ? "Range Not Satisfiable" : code == 429 ? "Too Many Requests" : "Error";
    std::string h = "HTTP/1.1 " + std::to_string(code) + " " + st + "\r\nContent-Type: " + ctype + "\r\nContent-Length: " + std::to_string(body.size()) + "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n" + extra + "\r\n";
    SendAllS(s, h.data(), h.size()); if (!body.empty()) SendAllS(s, body.data(), body.size());
}
static bool UrlDecode(const std::string& in, std::string& out) { out.clear(); for (size_t i = 0; i < in.size(); i++) { if (in[i] == '%' && i + 2 < in.size() + 0 && isxdigit((unsigned char)in[i + 1]) && isxdigit((unsigned char)in[i + 2])) { out += (char)strtol(in.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; } else if (in[i] == '+') out += ' '; else out += in[i]; } return true; }
static std::string QueryParam(const std::string& q, const std::string& k) {
    size_t p = 0; while (p <= q.size()) { size_t e = q.find('&', p); if (e == std::string::npos) e = q.size(); std::string kv = q.substr(p, e - p); size_t eq = kv.find('='); if (eq != std::string::npos && kv.substr(0, eq) == k) { std::string v; UrlDecode(kv.substr(eq + 1), v); return v; } p = e + 1; }
    return "";
}

// ---------------------------------------------------------------- auth
static bool AuthOk(const HReq& r, std::string& why) {
    Settings s = eng::GetSettings();
    std::string orig = ""; auto o = r.h.find("origin"); if (o != r.h.end()) orig = o->second;
    if (!orig.empty() && orig.compare(0, 12, "chrome-exten") != 0 && orig.compare(0, 11, "moz-extensi") != 0 && orig.compare(0, 9, "safari-we") != 0 && orig != "null" ) { why = "Cross-origin web pages cannot use the RPC"; return false; }
    EnterCriticalSection(&g_srvCs); Fail& f = g_fail[r.ip]; u64 now = NowMs(); if (f.until > now) { LeaveCriticalSection(&g_srvCs); why = "Too many failed attempts; wait a minute"; return false; } LeaveCriticalSection(&g_srvCs);
    bool ok = false; auto ak = r.h.find("x-api-key"); std::string key = ak != r.h.end() ? ak->second : "";
    auto au = r.h.find("authorization");
    if (key.empty() && au != r.h.end() && Lc(au->second).compare(0, 7, "bearer ") == 0) key = au->second.substr(7);
    if (!key.empty() && !s.apiKey.empty() && CtEq(key, s.apiKey)) ok = true;
    if (!ok && au != r.h.end() && Lc(au->second).compare(0, 6, "basic ") == 0) {
        std::string d = B64Decode(au->second.substr(6)); size_t c = d.find(':');
        if (c != std::string::npos && !s.rpcHash.empty()) { std::string user = d.substr(0, c), pw = d.substr(c + 1); if (CtEq(user, ToUtf8(s.rpcUser)) && CtEq(PwHash(s.rpcSalt, pw), s.rpcHash)) ok = true; }
    }
    EnterCriticalSection(&g_srvCs);
    if (ok) g_fail.erase(r.ip); else { Fail& f2 = g_fail[r.ip]; if (++f2.n >= 10) { f2.until = NowMs() + 60000; f2.n = 0; } }
    LeaveCriticalSection(&g_srvCs);
    if (!ok) { why = "Authentication required"; Sleep(400); }
    return ok;
}

// ---------------------------------------------------------------- RPC methods
static const char* StateName(TState s) { switch (s) { case TS_PAUSED: return "paused"; case TS_QUEUED: return "queued"; case TS_CHECKING: return "checking"; case TS_METADATA: return "metadata"; case TS_DOWNLOADING: return "downloading"; case TS_SEEDING: return "seeding"; case TS_ERROR: return "error"; case TS_DONE: return "finished"; } return "unknown"; }
static J TorrentJ(const TorrentSnap& t) {
    J o = J::Obj(); o.set("id", J::Num(t.id)).set("name", J::Str(ToUtf8(t.name))).set("hash", J::Str(ToUtf8(t.hashHex))).set("state", J::Str(StateName(t.state))).set("progress", J::Num(t.progress)).set("size", J::Num((double)t.totalSize))
        .set("downloaded", J::Num((double)t.downloaded)).set("uploaded", J::Num((double)t.uploaded)).set("dlRate", J::Num(t.dlRate)).set("ulRate", J::Num(t.ulRate)).set("ratio", J::Num(t.ratio)).set("peers", J::Num(t.peers)).set("seeds", J::Num(t.seeds))
        .set("eta", J::Num((double)t.eta)).set("category", J::Str(ToUtf8(t.category))).set("savePath", J::Str(ToUtf8(t.savePath))).set("error", J::Str(ToUtf8(t.error))).set("vaulted", J::Bool(t.vaulted)).set("workflow", J::Str(ToUtf8(t.wfStatus)));
    // extended fields (Android UI); doubles are clamped so the JSON stays valid
    auto fin = [](double v, double lo, double hi) { return std::isfinite(v) ? std::min(hi, std::max(lo, v)) : lo; };
    o.set("swarmSeeds", J::Num(t.swarmSeeds)).set("swarmPeers", J::Num(t.swarmPeers)).set("availability", J::Num(fin(t.availability, 0, 1e6))).set("sequential", J::Bool(t.sequential)).set("superSeed", J::Bool(t.superSeed)).set("superNow", J::Bool(t.superNow)).set("forceStart", J::Bool(t.forceStart))
        .set("dlLimit", J::Num(t.dlLimit)).set("ulLimit", J::Num(t.ulLimit)).set("queuePos", J::Num(t.queuePos)).set("numPieces", J::Num(t.numPieces)).set("havePieces", J::Num(t.havePieces)).set("pieceLen", J::Num((double)t.pieceLen))
        .set("addedTime", J::Num((double)t.addedTime)).set("completedTime", J::Num((double)t.completedTime)).set("activeSecs", J::Num((double)t.activeSecs)).set("trackersWorking", J::Num(t.trackersWorking)).set("trackersTotal", J::Num(t.trackersTotal))
        .set("connectable", J::Bool(t.connectable)).set("comment", J::Str(ToUtf8(t.comment))).set("isPrivate", J::Bool(t.isPrivate)).set("wantedSize", J::Num((double)t.wantedSize)).set("wantedDone", J::Num((double)t.wantedDone))
        .set("checkProgress", J::Num(fin(t.checkProgress, 0, 1))).set("webSeeds", J::Num(t.webSeeds)).set("hasMeta", J::Bool(t.hasMeta)).set("moving", J::Bool(t.moving)).set("moveProgress", J::Num(fin(t.moveProgress, 0, 1)))
        .set("knownPeers", J::Num(t.knownPeers)).set("triedPeers", J::Num(t.triedPeers))
        .set("webSeedsActive", J::Num(t.webSeedsActive)).set("webSeedBytes", J::Num((double)t.webSeedBytes)).set("webSeedRate", J::Num(fin(t.webSeedRate, 0, 1e12)))
        .set("completedBytes", J::Num((double)t.completedBytes)).set("errorCode", J::Str(t.errorCode)).set("noPeersReason", J::Str(t.noPeersReason)).set("noPeersText", J::Str(ToUtf8(t.noPeersText)))
        .set("hashFailures", J::Num(t.hashFailures)).set("badPeers", J::Num(t.badPeers)).set("seedSecs", J::Num((double)t.seedSecs)).set("stallRecoveries", J::Num(t.stallRecoveries)).set("stalled", J::Bool(t.stalled));
    o.set("map", J::Str(t.map)).set("reach", J::Num(fin(t.reach, -1, 1))).set("missNobody", J::Num(t.missNobody)).set("finishText", J::Str(ToUtf8(t.finishText))).set("waitWhy", J::Str(ToUtf8(t.waitWhy))).set("reality", J::Num(t.reality)).set("realityText", J::Str(ToUtf8(t.realityText)))
        .set("diary", J::Str(ToUtf8(t.diary))).set("speedText", J::Str(ToUtf8(t.speedText))).set("speedCause", J::Str(t.speedCause));
    return o;
}
static bool AddUri(const std::string& uri, const std::wstring& save, bool paused, const std::wstring& cat, int& id, std::wstring& err) {
    std::string l = Lc(uri.substr(0, 8));
    if (l.compare(0, 7, "magnet:") == 0) { id = eng::AddMagnet(uri, save, paused, err, cat); return id > 0; }
    if (l.compare(0, 7, "http://") == 0 || l.compare(0, 8, "https://") == 0) {
        bytes body; int status = 0; if (!NetHttpGet(uri, body, err, 30000, "GET", "", "", 8u << 20, &status)) return false;
        if (status && status != 200) { err = L"Server answered HTTP " + std::to_wstring(status); return false; }
        id = eng::AddTorrentData(body, save, paused, err, nullptr, cat); return id > 0 || err == L"This torrent is already in the list";
    }
    err = L"Only magnet: and http(s) links are accepted"; return false;
}

// ---- update check: fetch a JSON manifest {"version":"1.2.0","notes":"","windows":{"url","sha256"},"android":{"url","sha256"}} and compare with the caller's version
static std::vector<int> VerParts(const std::string& v) { std::vector<int> r; int cur = 0; bool any = false; for (char c : v) { if (c >= '0' && c <= '9') { cur = cur * 10 + (c - '0'); any = true; } else if (c == '.') { r.push_back(cur); cur = 0; any = false; } else break; } if (any) r.push_back(cur); while (r.size() < 3) r.push_back(0); return r; }
static bool VerNewer(const std::string& a, const std::string& b) { auto x = VerParts(a), y = VerParts(b); return x > y; }
bool WsMessageFields(const std::string& json, std::map<std::string, std::string>& out) { // the few fields a WebTorrent tracker message can hold
    J r; if (json.size() > 1 << 20 || !ParseJson(json, r) || r.t != J::OBJ) return false;
    for (const char* k : { "action", "info_hash", "peer_id", "offer_id", "failure reason" }) out[k] = r.str(k);
    for (const char* k : { "complete", "incomplete", "interval" }) if (r.get(k)) out[k] = std::to_string((long long)r.num(k));
    for (const char* k : { "offer", "answer" }) if (const J* o = r.get(k)) if (o->t == J::OBJ) out[k] = o->str("sdp");
    return true;
}
bool ParseUpdate(const std::string& json, const char* plat, const std::string& cur, UpdateInfo& u, std::string& err) {
    u = UpdateInfo(); J root; if (!ParseJson(json, root) || root.t != J::OBJ) { err = "update manifest is not valid JSON"; return false; }
    std::string ver = root.str("version"); const J* pl = root.get(plat);
    if (ver.empty() || !pl || pl->t != J::OBJ) { err = "update manifest has no entry for this platform"; return false; }
    std::string dl = pl->str("url"), sh = pl->str("sha256"); for (auto& c : sh) c = (char)tolower((unsigned char)c);
    bool ok = dl.compare(0, 8, "https://") == 0 && sh.size() == 64 && sh.find_first_not_of("0123456789abcdef") == std::string::npos;
    u.version = ver; u.notes = root.str("notes"); if (ok) { u.url = dl; u.sha256 = sh; } u.available = ok && VerNewer(ver, cur); return true;
}
bool eng::UpdateLookup(const std::string& manifest, const char* plat, UpdateInfo& u, std::wstring& err) {
    if (OfflineMode()) { err = L"Offline mode is on"; return false; }
    bytes body; if (manifest.compare(0, 8, "https://") != 0 || !HttpFetch(manifest, body, err, 65536)) { if (err.empty()) err = L"Not an https address"; return false; }
    std::string e; if (!ParseUpdate(std::string(body.begin(), body.end()), plat, APP_VERSION_A, u, e)) { err = FromUtf8(e); return false; } return true;
}
bool eng::UpdateDownload(const UpdateInfo& u, bytes& file, std::wstring& err) {
    if (OfflineMode()) { err = L"Offline mode is on"; return false; }
    if (u.url.compare(0, 8, "https://") != 0 || u.sha256.size() != 64) { err = L"The update entry is incomplete"; return false; }
    if (!HttpFetch(u.url, file, err, 64 << 20)) return false;
    if (Sha256Hex(file.data(), file.size()) != u.sha256) { file.clear(); err = L"The download did not match its checksum. Nothing was installed"; return false; } return true;
}
static J UpdateCheck(const J& p, std::string& errMsg, int& errCode) {
    std::string url = p.str("url"), cur = p.str("current"), plat = p.str("platform");
    if (OfflineMode()) { errCode = -32000; errMsg = "Offline mode is on"; return J(); }
    if (url.compare(0, 8, "https://") != 0) { errCode = -32602; errMsg = "url must be https://"; return J(); }
    if (plat != "windows" && plat != "android") { errCode = -32602; errMsg = "platform must be windows or android"; return J(); }
    bytes body; std::wstring e; if (!HttpFetch(url, body, e, 65536)) { errCode = -32000; errMsg = "update manifest: " + ToUtf8(e); return J(); }
    UpdateInfo u; if (!ParseUpdate(std::string(body.begin(), body.end()), plat.c_str(), cur, u, errMsg)) { errCode = -32000; return J(); }
    J o = J::Obj(); o.set("available", J::Bool(u.available)).set("version", J::Str(u.version)).set("url", J::Str(u.url)).set("sha256", J::Str(u.sha256)).set("notes", J::Str(u.notes));
    return o;
}
static J Rpc(const std::string& m, const J& p, std::string& errMsg, int& errCode) {
    errCode = 0;
    auto idOf = [&]() { return (int)p.num("id"); };
    if (m == "ping") return J::Str("pong");
    if (m == "update.check") return UpdateCheck(p, errMsg, errCode);
    if (m == "stats") { EngineStats st = eng::GetStats(); J o = J::Obj(); o.set("dlRate", J::Num(st.dlRate)).set("ulRate", J::Num(st.ulRate)).set("peers", J::Num(st.peers)).set("active", J::Num(st.active)).set("dhtNodes", J::Num(st.dhtNodes)).set("port", J::Num(st.port)).set("network", J::Str(ToUtf8(eng::NetworkStatus()))); o.set("app", J::Str(APP_NAME_A " " APP_VERSION_A)); return o; }
    if (m == "torrents.list") { std::vector<TorrentSnap> v; eng::GetList(v); J a = J::Arr(); for (auto& t : v) a.a.push_back(TorrentJ(t)); return a; }
    if (m == "torrents.add") {
        std::wstring save = FromUtf8(p.str("savePath")), cat = FromUtf8(p.str("category")), err; bool paused = p.boolean("paused"); int id = 0; bool ok;
        if (!p.str("torrentBase64").empty()) { std::string raw = B64Decode(p.str("torrentBase64")); id = eng::AddTorrentData(raw, save, paused, err, nullptr, cat); ok = id > 0 || err == L"This torrent is already in the list"; }
        else if (!p.str("uri").empty()) ok = AddUri(p.str("uri"), save, paused, cat, id, err);
        else { errCode = -32602; errMsg = "uri or torrentBase64 required"; return J(); }
        if (!ok) { errCode = -32000; errMsg = ToUtf8(err); return J(); }
        J o = J::Obj(); o.set("id", J::Num(id)).set("note", J::Str(ToUtf8(err))); return o;
    }
    if (m == "torrents.pause") { eng::Pause(idOf()); return J::Bool(true); }
    if (m == "torrents.resume") { eng::Resume(idOf()); return J::Bool(true); }
    if (m == "torrents.recheck") { eng::Recheck(idOf()); return J::Bool(true); }
    if (m == "torrents.remove") { eng::Remove(idOf(), p.boolean("deleteFiles")); return J::Bool(true); }
    if (m == "torrents.setCategory") { eng::SetCategory(idOf(), FromUtf8(p.str("category"))); return J::Bool(true); }
    if (m == "torrents.files") { std::vector<FileSnap> v; eng::GetFiles(idOf(), v); J a = J::Arr(); int i = 0; for (auto& f : v) { J o = J::Obj(); o.set("index", J::Num(i++)).set("path", J::Str(ToUtf8(f.path))).set("size", J::Num((double)f.size)).set("done", J::Num((double)f.done)).set("priority", J::Num(f.prio)).set("verdict", J::Num(f.verdict)).set("missing", J::Num(f.missing)); a.a.push_back(o); } return a; }
    if (m == "torrents.setFilePriority") { eng::SetFilePriority(idOf(), (int)p.num("index"), (int)p.num("priority")); return J::Bool(true); }
    if (m == "torrents.magnet") return J::Str(eng::GetMagnet(idOf()));
    // ---- extended torrent control / detail (Android UI). Every one of these answers -32001 for an id that does not exist.
    if (m == "torrents.peers" || m == "torrents.trackers" || m == "torrents.listTrackers" || m == "torrents.setForceStart" || m == "torrents.setSequential" || m == "torrents.setSuperSeed" || m == "torrents.setLimits" || m == "torrents.reannounce" || m == "torrents.queueMove" || m == "torrents.setMove") {
        TorrentSnap cur; if (!eng::GetTorrent(idOf(), cur)) { errCode = -32001; errMsg = "No such torrent"; return J(); }
        if (m == "torrents.peers") {
            std::vector<PeerSnap> v; eng::GetPeers(cur.id, v); J a = J::Arr();
            for (auto& x : v) { J o = J::Obj(); o.set("addr", J::Str(ToUtf8(x.addr))).set("client", J::Str(ToUtf8(x.client))).set("flags", J::Str(ToUtf8(x.flags))).set("transport", J::Str(ToUtf8(x.transport))).set("dl", J::Num(x.dl)).set("ul", J::Num(x.ul))
                .set("progress", J::Num(std::isfinite(x.progress) ? std::min(1.0, std::max(0.0, x.progress)) : 0)).set("downloaded", J::Num((double)x.downloaded)).set("uploaded", J::Num((double)x.uploaded)).set("incoming", J::Bool(x.incoming)).set("encrypted", J::Bool(x.encrypted)); a.a.push_back(o); }
            return a;
        }
        if (m == "torrents.trackers" || m == "torrents.listTrackers") { // listTrackers: same answer, the name the manual-tracker UI uses
            std::vector<TrackerSnap> v; eng::GetTrackers(cur.id, v); J a = J::Arr();
            for (auto& x : v) { J o = J::Obj(); o.set("url", J::Str(ToUtf8(x.url))).set("status", J::Str(ToUtf8(x.status))).set("seeds", J::Num(x.seeds)).set("leechers", J::Num(x.leechers)).set("peersGot", J::Num(x.peersGot)).set("nextIn", J::Num((double)x.nextIn)).set("working", J::Bool(x.working)).set("isDefault", J::Bool(x.isDefault)).set("manual", J::Bool(x.manual)); a.a.push_back(o); }
            return a;
        }
        if (m == "torrents.setForceStart") { eng::SetForceStart(cur.id, p.boolean("on")); return J::Bool(true); }
        if (m == "torrents.setSequential") { eng::SetSequential(cur.id, p.boolean("on")); return J::Bool(true); }
        if (m == "torrents.setSuperSeed") { eng::SetSuperSeed(cur.id, p.boolean("on")); return J::Bool(true); }
        if (m == "torrents.setLimits") { // KiB/s, 0 = unlimited; a missing field keeps the current value
            int d = p.get("dlKiB") ? (int)std::min(1e7, std::max(0.0, p.num("dlKiB"))) : cur.dlLimit, u = p.get("ulKiB") ? (int)std::min(1e7, std::max(0.0, p.num("ulKiB"))) : cur.ulLimit;
            eng::SetTorrentLimits(cur.id, d, u); return J::Bool(true);
        }
        if (m == "torrents.reannounce") { eng::Reannounce(cur.id); eng::FindMorePeers(cur.id); return J::Bool(true); }
        if (m == "torrents.queueMove") {
            std::string w = Lc(p.str("where")); int delta = w == "top" ? -1000 : w == "bottom" ? 1000 : w == "up" ? -1 : w == "down" ? 1 : 0;
            if (!delta) { errCode = -32602; errMsg = "where must be top, up, down or bottom"; return J(); }
            eng::MoveQueue(cur.id, delta); return J::Bool(true);
        }
        if (m == "torrents.setMove") { // relocate the data to another folder (runs on a worker thread; watch moving / moveProgress)
            std::wstring dir = FromUtf8(p.str("path")); if (dir.empty()) { errCode = -32602; errMsg = "path required"; return J(); }
            if (!cur.hasMeta) { errCode = -32000; errMsg = "Torrent metadata is not available yet"; return J(); }
            if (!eng::MoveStorage(cur.id, dir)) { errCode = -32000; errMsg = "Cannot move now (already moving or checking)"; return J(); }
            return J::Bool(true);
        }
    }
    // ---- discovery / diagnostics
    if (m == "torrents.addPeer") {
        TorrentSnap cur; if (!eng::GetTorrent(idOf(), cur)) { errCode = -32001; errMsg = "No such torrent"; return J(); }
        std::string a = p.str("addr"); if (a.empty()) { errCode = -32602; errMsg = "addr required (host:port)"; return J(); }
        if (!eng::AddPeer(cur.id, a)) { errCode = -32602; errMsg = "addr must be ip:port, [ipv6]:port or host:port"; return J(); }
        return J::Bool(true);
    }
    // ---- WP9 manual trackers / peers, WP2 web seeds, WP3 tracker lists, WP10 BEP 33 scrape (all additive)
    if (m == "torrents.addTrackers") { // {id, urls:[..]} or {id, url}; udp:// http:// https:// only. Private torrents ignore extra trackers (BEP 27) and answer private=true.
        TorrentSnap cur; if (!eng::GetTorrent(idOf(), cur)) { errCode = -32001; errMsg = "No such torrent"; return J(); }
        std::vector<std::string> urls; if (const J* u = p.get("urls")) { if (u->t == J::ARR) for (auto& e : u->a) if (e.t == J::STR) urls.push_back(e.s); else if (u->t == J::STR) urls.push_back(u->s); }
        if (!p.str("url").empty()) urls.push_back(p.str("url"));
        { std::vector<std::string> sp; for (auto& u : urls) { size_t q = 0; while (q <= u.size()) { size_t e = u.find_first_of("\r\n", q); if (e == std::string::npos) e = u.size(); if (e > q) sp.push_back(u.substr(q, e - q)); q = e + 1; } } urls.swap(sp); } // one string with several lines is fine
        if (urls.empty()) { errCode = -32602; errMsg = "urls required"; return J(); }
        if (urls.size() > 100) urls.resize(100);
        std::vector<std::string> bad; bool priv = false; int added = eng::AddTrackersEx(cur.id, urls, bad, priv);
        J o = J::Obj(); o.set("added", J::Num(added)).set("private", J::Bool(priv)); J r = J::Arr(); for (auto& u : bad) r.a.push_back(J::Str(u)); o.set("rejected", r); return o;
    }
    if (m == "torrents.removeTracker") { // {id, url}: only trackers the torrent itself or the user added; the built-in public ones cannot be removed (turn addPublicTrackers off)
        TorrentSnap cur; if (!eng::GetTorrent(idOf(), cur)) { errCode = -32001; errMsg = "No such torrent"; return J(); }
        std::string u = p.str("url"); if (u.empty()) { errCode = -32602; errMsg = "url required"; return J(); }
        int r = eng::RemoveTracker(cur.id, u); J o = J::Obj(); o.set("removed", J::Bool(r == 1)).set("builtin", J::Bool(r == -1)); return o;
    }
    if (m == "torrents.addPeers") { // {id, addrs:[..]}: ip:port, [ipv6]:port or host:port
        TorrentSnap cur; if (!eng::GetTorrent(idOf(), cur)) { errCode = -32001; errMsg = "No such torrent"; return J(); }
        const J* u = p.get("addrs"); if (!u || u->t != J::ARR) { errCode = -32602; errMsg = "addrs required (array)"; return J(); }
        int ok = 0; J bad = J::Arr(); size_t n = 0; for (auto& e : u->a) { if (e.t != J::STR || n++ >= 200) continue; if (eng::AddPeer(cur.id, e.s)) ok++; else bad.a.push_back(J::Str(e.s)); }
        J o = J::Obj(); o.set("added", J::Num(ok)).set("rejected", bad); return o;
    }
    if (m == "torrents.webSeeds") {
        TorrentSnap cur; if (!eng::GetTorrent(idOf(), cur)) { errCode = -32001; errMsg = "No such torrent"; return J(); }
        std::vector<WebSeedSnap> v; eng::GetWebSeeds(cur.id, v); J a = J::Arr();
        for (auto& x : v) { J o = J::Obj(); o.set("url", J::Str(ToUtf8(x.url))).set("status", J::Str(ToUtf8(x.status))).set("bytes", J::Num((double)x.bytes)).set("rate", J::Num(std::isfinite(x.rate) ? x.rate : 0)).set("active", J::Num(x.active)).set("fails", J::Num(x.fails)); a.a.push_back(o); }
        return a;
    }
    if (m == "torrents.dhtScrape") { // BEP 33 swarm size estimate from the DHT (does not announce us); first call starts the lookup, ask again after a few seconds
        int64_t sd = -1, pe = -1, age = -1; bool pending = false; if (!eng::DhtScrape(idOf(), sd, pe, age, pending)) { errCode = -32001; errMsg = "No such torrent"; return J(); }
        J o = J::Obj(); o.set("seeds", J::Num((double)sd)).set("peers", J::Num((double)pe)).set("ageSec", J::Num((double)age)).set("pending", J::Bool(pending)); return o;
    }
    if (m == "trackers.list") { // the merged public tracker list: sizes, sources, health
        TrackerListInfo li; eng::GetTrackerListInfo(li); J o = J::Obj();
        o.set("count", J::Num(li.count)).set("udp", J::Num(li.udp)).set("http", J::Num(li.http)).set("https", J::Num(li.https)).set("healthy", J::Num(li.healthy)).set("skipped", J::Num(li.skipped)).set("known", J::Num(li.known)).set("updatedAt", J::Num((double)li.updatedAt));
        J a = J::Arr(); for (auto& x : li.sources) { J e = J::Obj(); e.set("name", J::Str(x.name)).set("ok", J::Bool(x.ok)).set("count", J::Num(x.count)).set("ms", J::Num(x.ms)).set("at", J::Num((double)x.at)); a.a.push_back(e); } o.set("sources", a);
        if (p.boolean("health")) { std::vector<TrackerHealthRow> hv; eng::GetTrackerHealth(hv, 100); J h = J::Arr(); for (auto& x : hv) { J e = J::Obj(); e.set("url", J::Str(x.url)).set("fails", J::Num(x.fails)).set("ms", J::Num(x.ms)).set("skipped", J::Bool(x.skipped)).set("lastOk", J::Num((double)x.lastOk)); h.a.push_back(e); } o.set("health", h); }
        return o;
    }
    if (m == "trackers.refresh") { if (OfflineMode()) { errCode = -32000; errMsg = "Offline mode is on"; return J(); } eng::RefreshTrackerList(); return J::Bool(true); }
    if (m == "torrents.doctor") { // measured causes of slowness over the last five minutes
        SpeedDoctor d; if (!eng::GetSpeedDoctor(idOf(), d)) { errCode = -32001; errMsg = "No such torrent"; return J(); }
        J o = J::Obj(); o.set("samples", J::Num(d.samples)).set("cause", J::Str(d.cause)).set("mine", J::Bool(d.mine)).set("text", J::Str(ToUtf8(d.text))).set("action", J::Str(ToUtf8(d.action))); J a = J::Arr(); for (auto& s : d.shares) { J e = J::Obj(); e.set("cause", J::Str(s.first)).set("pct", J::Num(s.second)); a.a.push_back(e); } o.set("shares", a); return o;
    }
    if (m == "torrents.lastCopy") { std::wstring w; bool on = eng::LastCopyWarning(idOf(), w); J o = J::Obj(); o.set("warn", J::Bool(on)).set("text", J::Str(ToUtf8(w))); return o; }
    if (m == "pieces.need") { std::wstring e; std::string s = eng::ParcelNeed(idOf(), e); if (s.empty()) { errCode = -32000; errMsg = ToUtf8(e); return J(); } return J::Str(s); }
    if (m == "pieces.export") { std::wstring e; int n = eng::ParcelExport(p.str("need"), FromUtf8(p.str("path")), p.get("maxBytes") ? (int64_t)p.num("maxBytes") : 2LL << 30, e); if (n <= 0) { errCode = -32000; errMsg = ToUtf8(e); return J(); } J o = J::Obj(); o.set("pieces", J::Num(n)); return o; }
    if (m == "pieces.import") { std::wstring e; int id = 0, n = eng::ParcelImport(FromUtf8(p.str("path")), id, e); if (n < 0) { errCode = -32000; errMsg = ToUtf8(e); return J(); } J o = J::Obj(); o.set("id", J::Num(id)).set("pieces", J::Num(n)).set("note", J::Str(ToUtf8(e))); return o; }
    if (m == "torrents.diagnose") {
        DiagSnap d; if (!eng::GetDiag(idOf(), d)) { errCode = -32001; errMsg = "No such torrent"; return J(); }
        auto W = [](const std::wstring& w) { return J::Str(ToUtf8(w)); };
        J o = J::Obj(); o.set("id", J::Num(idOf())).set("state", W(d.state)).set("hasMeta", J::Bool(d.hasMeta)).set("isPrivate", J::Bool(d.isPrivate));
        J pe = J::Obj(); pe.set("live", J::Num(d.live)).set("seeds", J::Num(d.seeds)).set("connecting", J::Num(d.connecting)).set("handshaking", J::Num(d.handshaking)).set("incoming", J::Num(d.incoming)).set("secondsSinceLastPeer", J::Num(d.lastLiveAgoSec)).set("retryStep", J::Num(d.starveStep)); o.set("peers", pe);
        J tr = J::Obj(); tr.set("total", J::Num(d.trackersTotal)).set("working", J::Num(d.trackersWorking)).set("busy", J::Num(d.trackersBusy)).set("failing", J::Num(d.trackersFailing)).set("waiting", J::Num(d.trackersPending));
        J te = J::Arr(); for (auto& e : d.trackerErrors) { J x = J::Obj(); x.set("error", W(e.first)).set("count", J::Num(e.second)); te.a.push_back(x); } tr.set("errors", te); o.set("trackers", tr);
        J dh = J::Obj(); dh.set("enabled", J::Bool(d.dhtOn)).set("nodes", J::Num(d.dhtNodes)); o.set("dht", dh);
        o.set("pex", J::Bool(d.pexOn)).set("lsd", J::Bool(d.lsdOn));
        J ca = J::Obj(); ca.set("known", J::Num(d.candKnown)).set("tried", J::Num(d.candTried)).set("untried", J::Num(d.candFresh)).set("banned", J::Num(d.candBanned)).set("worked", J::Num(d.candWorked));
        J bs = J::Obj(); const char* sn[] = { "manual", "tracker", "dht", "pex", "lsd", "other" }; for (int i = 0; i < 6; i++) bs.set(sn[i], J::Num(d.candBySource[i])); ca.set("bySource", bs); o.set("candidates", ca);
        J cn = J::Obj(); cn.set("attempts", J::Num(d.connTry)).set("succeeded", J::Num(d.connOk));
        J fl = J::Obj(); const char* fn[] = { "timeout", "refused", "unreachable", "closed", "badHandshake", "encryption", "utp", "other" }; for (int i = 0; i < 8; i++) fl.set(fn[i], J::Num(d.fail[i])); cn.set("failures", fl); o.set("connections", cn);
        J nw = J::Obj(); nw.set("listenPort", J::Num(d.port)).set("incomingSeen", J::Bool(d.incomingSeen)).set("upnp", W(d.upnp)).set("natpmp", W(d.natpmp)); o.set("network", nw);
        // plain-language hints for the UI, most important first
        J adv = J::Arr(); auto A = [&](const char* t) { adv.a.push_back(J::Str(t)); };
        if (!d.hasMeta && d.live == 0) A("Waiting for peers that can send the torrent's file list (metadata).");
        if (d.live == 0) {
            if (d.trackersTotal > 0 && d.trackersWorking == 0 && d.trackersFailing + d.trackersBusy > 0 && d.trackersBusy < d.trackersTotal) A("No tracker has answered. Check that the phone is online; the engine retries with DNS fallbacks automatically.");
            if (d.dhtOn && d.dhtNodes < 8) A("The DHT is still connecting (fewer than 8 nodes known).");
            if (d.candKnown == 0) A("No peer addresses are known yet. Trackers and the DHT have not returned any.");
            else if (d.candTried == 0) A("Peer addresses are known but not tried yet (connection attempts start within seconds).");
            else if (d.connTry > 0 && d.connOk == 0) {
                int fs = 0; for (int i = 0; i < 8; i++) fs += d.fail[i]; if (fs == 0) fs = 1;
                if (d.fail[0] * 2 > fs) A("Most connection attempts time out: the peers are probably unreachable from this network (mobile carrier NAT) or the swarm is dead.");
                else if (d.fail[1] * 2 > fs) A("Most peers refuse the connection (closed ports).");
                else if (d.fail[3] + d.fail[4] + d.fail[5] > fs / 2) A("Peers close the connection during the handshake; try encryption 'prefer' (settings.encryption = 1).");
            }
            if (d.isPrivate) A("This is a private torrent: only its own tracker can supply peers (DHT, PEX and LSD are off by design).");
        } else if (d.seeds == 0 && d.live < 5) A("Few peers and no seeds are connected; the download may be slow until more peers are found.");
        if (!d.incomingSeen) A("Incoming connections have not been seen (normal on mobile data); downloads rely on outgoing connections.");
        o.set("hints", adv);
        J th = J::Obj(); th.set("unchokedUs", J::Num(d.unchokedUs)).set("chokingUs", J::Num(d.chokingUs)).set("interestedSent", J::Num(d.interestedSent)).set("outstandingRequests", J::Num(d.outReqs)).set("mseHandshaking", J::Num(d.mseStage)).set("peersTcp", J::Num(d.peersTcp)).set("peersUtp", J::Num(d.peersUtp))
            .set("rateTcp", J::Num(d.rateTcp)).set("rateUtp", J::Num(d.rateUtp)).set("rateWeb", J::Num(d.rateWeb)).set("wasted", J::Num((double)d.wasted)).set("webSeeds", J::Num(d.webSeeds)).set("webSeedsActive", J::Num(d.webSeedsActive)).set("webSeedBytes", J::Num((double)d.webSeedBytes));
        J hi = J::Arr(); for (int i = 0; i < 4; i++) hi.a.push_back(J::Num(d.hist[i])); th.set("peerRateHistogram", hi); o.set("throughput", th); // peers by download rate: 0-10, 10-50, 50-200, 200+ KB/s
        return o;
    }
    if (m == "session.stats") {
        SessionStatsSnap s; eng::GetSessionStats(s); J o = J::Obj();
        o.set("dlRate", J::Num(s.dlRate)).set("ulRate", J::Num(s.ulRate)).set("sessionDownloaded", J::Num((double)s.sessDown)).set("sessionUploaded", J::Num((double)s.sessUp)).set("uptimeSec", J::Num((double)s.uptimeSec))
         .set("torrents", J::Num(s.torrents)).set("active", J::Num(s.active)).set("peers", J::Num(s.peers)).set("seeds", J::Num(s.seeds)).set("halfOpen", J::Num(s.halfOpen)).set("port", J::Num(s.port)).set("incomingSeen", J::Bool(s.incomingSeen));
        J dh = J::Obj(); dh.set("nodes", J::Num(s.dhtNodes)).set("known", J::Num(s.dhtKnown)).set("lookups", J::Num(s.dhtLookups)).set("queriesSent", J::Num((double)s.dhtSent)).set("responses", J::Num((double)s.dhtRecv)).set("peersFound", J::Num(s.dhtPeers)).set("bootstrapped", J::Bool(s.dhtBootstrapped)); o.set("dht", dh);
        J tr = J::Obj(); tr.set("ok", J::Num(s.trkOk)).set("failed", J::Num(s.trkFail)).set("peersReceived", J::Num(s.trkPeers)).set("working", J::Num(s.trkWorking)).set("total", J::Num(s.trkTotal)); o.set("trackers", tr);
        J dn = J::Obj(); dn.set("cacheHits", J::Num(s.dnsHit)).set("lookups", J::Num(s.dnsMiss)).set("failures", J::Num(s.dnsFail)).set("merged", J::Num(s.dnsJoined)).set("viaPhoneResolver", J::Num(s.dnsProxy)).set("viaPublicDns", J::Num(s.dnsDirect)).set("viaDoh", J::Num(s.dnsDoh)).set("viaBuiltinTable", J::Num(s.dnsStatic)).set("cacheEntries", J::Num(s.dnsCache)).set("negativeEntries", J::Num(s.dnsNeg)); o.set("dns", dn);
        J cn = J::Obj(); cn.set("attempts", J::Num(s.connTry)).set("succeeded", J::Num(s.connOk)); J fl = J::Obj(); const char* fn[] = { "timeout", "refused", "unreachable", "closed", "badHandshake", "encryption", "utp", "other" }; for (int i = 0; i < 8; i++) fl.set(fn[i], J::Num(s.fail[i])); cn.set("failures", fl); o.set("connections", cn);
        o.set("pexPeers", J::Num(s.pexPeers)).set("lsdPeers", J::Num(s.lsdPeers)).set("upnp", J::Str(ToUtf8(s.upnp))).set("natpmp", J::Str(ToUtf8(s.natpmp))).set("route", J::Str(ToUtf8(s.route))).set("networkChanges", J::Num(s.netChanges));
        // WP0 throughput doctor: who may send to us, per transport, and where engine thread / disk time goes
        J th = J::Obj(); th.set("unchokedUs", J::Num(s.unchokedUs)).set("chokingUs", J::Num(s.chokingUs)).set("interestedSent", J::Num(s.interestedSent)).set("outstandingRequests", J::Num(s.outReqs)).set("handshaking", J::Num(s.handshaking)).set("mseHandshaking", J::Num(s.mseStage))
            .set("peersTcp", J::Num(s.peersTcp)).set("peersUtp", J::Num(s.peersUtp)).set("rateTcp", J::Num(s.rateTcp)).set("rateUtp", J::Num(s.rateUtp)).set("rateWeb", J::Num(s.rateWeb)).set("bytesTcp", J::Num((double)s.bytesTcp)).set("bytesUtp", J::Num((double)s.bytesUtp)).set("bytesWeb", J::Num((double)s.webBytes))
            .set("chokeEvents", J::Num(s.chokeEvents)).set("chokePerMin", J::Num(s.chokePerMin)).set("wasted", J::Num((double)s.wasted)).set("hashFails", J::Num(s.hashFails)).set("requestTimeouts", J::Num(s.reqTimeouts)).set("rejects", J::Num(s.rejects)).set("webActive", J::Num(s.webActive));
        J hi = J::Arr(); for (int i = 0; i < 4; i++) hi.a.push_back(J::Num(s.hist[i])); th.set("peerRateHistogram", hi);
        J ft = J::Obj(), fu = J::Obj(); const char* fn2[] = { "timeout", "refused", "unreachable", "closed", "badHandshake", "encryption", "utp", "other" }; for (int i = 0; i < 8; i++) { ft.set(fn2[i], J::Num(s.failTcp[i])); fu.set(fn2[i], J::Num(s.failUtp[i])); } th.set("failuresTcp", ft).set("failuresUtp", fu);
        o.set("throughput", th);
        J lp = J::Obj(); lp.set("avgMs", J::Num(s.loopAvgMs)).set("maxMs", J::Num(s.loopMaxMs)); o.set("engineLoop", lp);
        J dk = J::Obj(); dk.set("queuedBytes", J::Num((double)s.diskQueued)).set("partialBytes", J::Num((double)s.partBytes)).set("writtenBytes", J::Num((double)s.diskWritten)).set("jobs", J::Num((double)s.diskJobs)).set("jobAvgMs", J::Num(s.diskJobAvgMs)).set("jobMaxMs", J::Num(s.diskJobMaxMs)); o.set("disk", dk);
        // WP7 / WP10: IPv6 DHT, BEP 42 id, BEP 33 scrapes (additive keys on the existing dht object)
        if (const J* dj = o.get("dht")) { J d2 = *dj; d2.set("nodes6", J::Num(s.dht6Nodes)).set("known6", J::Num(s.dht6Known)).set("idCompliant", J::Bool(s.dhtIdCompliant)).set("externalIp4", J::Str(ToUtf8(s.dhtExtIp4))).set("externalIp6", J::Str(ToUtf8(s.dhtExtIp6))).set("scrapes", J::Num((double)s.dhtScrapes)); o.set("dht", d2); }
        J ut = J::Obj(); ut.set("mtu4", J::Num(s.utpMtu4)).set("mtu6", J::Num(s.utpMtu6)).set("immediateAcks", J::Num((double)s.utpAckImmediate)).set("rcvBuf", J::Num(s.utpRcvBuf)).set("arrivalTimestamps", J::Bool(s.utpTimestamps)); o.set("utp", ut);
        { int op = 0, re = 0; NetHttpPoolStats(op, re); J ws = J::Obj(); ws.set("connectionsOpened", J::Num(op)).set("connectionsReused", J::Num(re)); o.set("webSeedPool", ws); }
        { J t6 = J::Obj(); t6.set("ok", J::Num(g_diag.trk6Ok)).set("failed", J::Num(g_diag.trk6Fail)).set("peersReceived", J::Num(g_diag.trk6Peers)); if (const J* tj = o.get("trackers")) { J t2 = *tj; t2.set("ipv6", t6).set("udpOk", J::Num(g_diag.trkUdpOk)).set("httpOk", J::Num(g_diag.trkHttpOk)); o.set("trackers", t2); } }
        return o;
    }
    if (m == "network_changed" || m == "network.changed") { eng::NetworkChanged(); return J::Bool(true); } // connectivity changed (Android service): rebind if needed, re-announce, DHT re-bootstrap, clear connect backoff
    if (m == "diagnostics.snapshot") { // {id?} id omitted / 0 = whole session
        int id = p.get("id") ? (int)p.num("id") : 0; DiagnosticsSnap d; if (!eng::GetDiagnostics(id, d)) { errCode = -32001; errMsg = "No such torrent"; return J(); }
        auto W = [](const std::wstring& w) { return J::Str(ToUtf8(w)); }; J o = J::Obj();
        o.set("id", J::Num(id)).set("state", W(d.state)).set("errorCode", J::Str(d.errorCode)).set("error", W(d.errorText)).set("noPeersReason", J::Str(d.noPeersReason)).set("noPeersText", W(d.noPeersText));
        J pe = J::Obj(); pe.set("found", J::Num(d.peersFound)).set("connected", J::Num(d.peersConnected)).set("unchoked", J::Num(d.peersUnchoked)).set("seeds", J::Num(d.seedsConnected)).set("connecting", J::Num(d.connecting)).set("requestsInFlight", J::Num(d.requestsInFlight)); o.set("peers", pe);
        J top = J::Arr(); for (auto& r : d.topPeers) { J x = J::Obj(); x.set("addr", W(r.addr)).set("client", W(r.client)).set("dl", J::Num(r.dl)).set("ul", J::Num(r.ul)).set("unchoked", J::Bool(r.unchoked)).set("utp", J::Bool(r.utp)).set("requests", J::Num(r.outReqs)).set("badStrikes", J::Num(r.badStrikes)); top.a.push_back(x); } o.set("topPeers", top);
        J cn = J::Obj(); cn.set("attempts", J::Num(d.connTry)).set("succeeded", J::Num(d.connOk)); J fl = J::Obj(); const char* fn[] = { "timeout", "refused", "unreachable", "closed", "badHandshake", "encryption", "utp", "other" }; for (int i = 0; i < 8; i++) fl.set(fn[i], J::Num(d.connFail[i])); cn.set("failures", fl); o.set("connections", cn);
        J tr = J::Arr(); for (auto& r : d.trackers) { J x = J::Obj(); x.set("url", W(r.url)).set("status", W(r.status)).set("fails", J::Num(r.fails)).set("working", J::Bool(r.working)).set("seeds", J::Num(r.seeds)).set("leechers", J::Num(r.leechers)).set("peersGot", J::Num(r.peersGot)); tr.a.push_back(x); } o.set("trackers", tr);
        J dh = J::Obj(); dh.set("enabled", J::Bool(d.dhtOn)).set("nodes", J::Num(d.dhtNodes)).set("bootstrapped", J::Bool(d.dhtBootstrapped)); o.set("dht", dh);
        J lp = J::Obj(); lp.set("port", J::Num(d.listenPort)).set("reachable", J::Bool(d.portReachable)).set("reachableKnown", J::Bool(d.portReachableKnown)); o.set("listen", lp);
        o.set("networkUp", J::Bool(d.networkUp)).set("stallRecoveries", J::Num(d.stallRecoveries)).set("stalledForSec", J::Num((double)d.stalledForSec)).set("hashFailures", J::Num(d.hashFailures)).set("badPeers", J::Num(d.badPeerCount)).set("completedBytes", J::Num((double)d.completedBytes)).set("totalBytes", J::Num((double)d.totalBytes));
        return o;
    }
    if (m == "torrents.pauseAll") { eng::PauseAll(); return J::Bool(true); }
    if (m == "torrents.resumeAll") { eng::ResumeAll(); return J::Bool(true); }
    if (m == "stream.url") { std::string u = eng::StreamUrl(idOf(), (int)p.num("file")); if (u.empty()) { errCode = -32000; errMsg = "No such file"; return J(); } return J::Str(u); }
    if (m == "stream.open") { std::wstring e; if (!eng::StreamOpenPlayer(idOf(), (int)p.num("file"), e)) { errCode = -32000; errMsg = ToUtf8(e); return J(); } return J::Bool(true); }
    if (m == "search") {
        std::wstring e; auto hits = eng::Search(FromUtf8(p.str("query")), e); J a = J::Arr();
        for (auto& h : hits) { J o = J::Obj(); o.set("provider", J::Str(ToUtf8(h.provider))).set("title", J::Str(ToUtf8(h.title))).set("url", J::Str(ToUtf8(h.url))).set("magnet", J::Str(ToUtf8(h.magnet))).set("size", J::Str(ToUtf8(h.size))).set("detail", J::Str(ToUtf8(h.detail))); a.a.push_back(o); }
        J o = J::Obj(); o.set("results", a).set("error", J::Str(ToUtf8(e))); return o;
    }
    if (m == "settings.get") {
        Settings st = eng::GetSettings(); J o = J::Obj(); o.set("downloadDir", J::Str(ToUtf8(st.downloadDir))).set("dlLimit", J::Num(st.dlLimit)).set("ulLimit", J::Num(st.ulLimit)).set("maxActiveDownloads", J::Num(st.maxActiveDownloads))
            .set("seedRatio", J::Num(st.seedRatio)).set("dht", J::Bool(st.dht)).set("pex", J::Bool(st.pex)).set("utp", J::Bool(st.utp)).set("encryption", J::Num(st.encryption)).set("port", J::Num(st.port)).set("maxPeersPerTorrent", J::Num(st.maxPeersPerTorrent));
        // speed / discovery knobs (defaults are the best-speed values for a phone)
        o.set("maxPeersGlobal", J::Num(st.maxPeersGlobal)).set("uploadSlots", J::Num(st.uploadSlots)).set("upnp", J::Bool(st.upnp)).set("natpmp", J::Bool(st.natpmp)).set("webrtc", J::Bool(RtcAvailable() && st.XBool("webrtc", true))).set("lsd", J::Bool(st.lsd)).set("addPublicTrackers", J::Bool(st.addPublicTrackers))
         .set("connRate", J::Num(st.XInt("connRate", 40))).set("connTimeoutMs", J::Num(st.XInt("connTimeoutMs", 6000))).set("maxHalfOpen", J::Num(st.XInt("maxHalfOpen", 120))).set("sockBufKiB", J::Num(st.XInt("sockBufKiB", 0))).set("statLog", J::Bool(st.XInt("statLog", 1) != 0));
        o.set("extraTrackers", J::Str(ToUtf8(st.XStr("extraTrackers")))).set("ipv6Trackers", J::Bool(st.XInt("trk6", 1) != 0)).set("dhtIpv6", J::Bool(st.XInt("dht6", 1) != 0)).set("dhtBep42", J::Bool(st.XInt("dhtBep42", 1) != 0))
         .set("utpMtu4", J::Num(st.XInt("utpMtu4", 1400))).set("utpMtu6", J::Num(st.XInt("utpMtu6", 1200))).set("mseTimeoutMs", J::Num(st.XInt("mseTimeoutMs", 5000))).set("handshakeTimeoutMs", J::Num(st.XInt("hsTimeoutMs", 8000)))
         .set("utpSynTimeoutMs", J::Num(st.XInt("utpSynTimeoutMs", 3000))).set("webSeedPipeline", J::Num(st.XInt("webSeedPipeline", 4))).set("webSeedConns", J::Num(st.XInt("webSeedConns", 4))).set("webSeedRangeKiB", J::Num(st.XInt("webSeedRangeKiB", 4096))).set("announceRate", J::Num(st.XInt("announceRate", 30)));
        o.set("stallWatchdog", J::Bool(st.stallWatchdog)).set("resumeSaveSecs", J::Num(st.resumeSaveSecs)).set("moveOnComplete", J::Bool(st.moveOnComplete)).set("moveOnCompleteDir", J::Str(ToUtf8(st.moveOnCompleteDir))).set("seedTimeLimitMin", J::Num(st.seedTimeLimitMin))
         .set("bwSchedEnabled", J::Bool(st.bwSchedEnabled)).set("bwSchedFrom", J::Num(st.bwSchedFrom)).set("bwSchedTo", J::Num(st.bwSchedTo)).set("bwSchedDays", J::Num(st.bwSchedDays)).set("bwSchedDlKiB", J::Num(st.bwSchedDl)).set("bwSchedUlKiB", J::Num(st.bwSchedUl));
        o.set("proxyType", J::Num(st.proxyType)).set("proxyHost", J::Str(ToUtf8(st.proxyHost))).set("proxyPort", J::Num(st.proxyPort)).set("proxyUser", J::Str(ToUtf8(st.proxyUser))).set("proxyPassSet", J::Bool(!st.proxyPass.empty())).set("proxyPeers", J::Bool(st.proxyPeers)).set("proxyTrackers", J::Bool(st.proxyTrackers)).set("proxyStrict", J::Bool(st.proxyStrict))
         .set("bindAdapter", J::Str(ToUtf8(st.bindAdapter))).set("killSwitch", J::Bool(st.killSwitch)).set("offline", J::Bool(st.XBool("offline", false))).set("dnsFallback", J::Bool(st.XBool("dns_fallback", true))).set("networkStatus", J::Str(ToUtf8(NetStatusText()))).set("networkBlocked", J::Bool(NetBlocked())); // the proxy password is never sent back
        return o;
    }
    if (m == "settings.set") {
        Settings st = eng::GetSettings();
        if (p.get("proxyType")) st.proxyType = std::min(2, std::max(0, (int)p.num("proxyType"))); if (p.get("proxyHost")) st.proxyHost = FromUtf8(p.str("proxyHost").substr(0, 255)); if (p.get("proxyPort")) { int k = (int)p.num("proxyPort"); st.proxyPort = k > 0 && k < 65536 ? k : 1080; }
        if (p.get("proxyUser")) st.proxyUser = FromUtf8(p.str("proxyUser").substr(0, 255)); if (p.get("proxyPass")) st.proxyPass = FromUtf8(p.str("proxyPass").substr(0, 255));
        if (p.get("proxyPeers")) st.proxyPeers = p.boolean("proxyPeers"); if (p.get("proxyTrackers")) st.proxyTrackers = p.boolean("proxyTrackers"); if (p.get("proxyStrict")) st.proxyStrict = p.boolean("proxyStrict");
        if (p.get("bindAdapter")) st.bindAdapter = FromUtf8(p.str("bindAdapter").substr(0, 400)); if (p.get("killSwitch")) st.killSwitch = p.boolean("killSwitch"); if (p.get("bindAdapter") || p.get("proxyType")) NetHold(false);
        if (p.get("offline")) st.XSet("offline", p.boolean("offline") ? 1 : 0); if (p.get("dnsFallback")) st.XSet("dns_fallback", p.boolean("dnsFallback") ? 1 : 0);
        if (p.get("downloadDir")) st.downloadDir = FromUtf8(p.str("downloadDir")); if (p.get("dlLimit")) st.dlLimit = std::max(0, (int)p.num("dlLimit")); if (p.get("ulLimit")) st.ulLimit = std::max(0, (int)p.num("ulLimit"));
        if (p.get("maxActiveDownloads")) st.maxActiveDownloads = std::max(1, (int)p.num("maxActiveDownloads")); if (p.get("seedRatio")) st.seedRatio = std::max(0.0, p.num("seedRatio"));
        if (p.get("dht")) st.dht = p.boolean("dht"); if (p.get("pex")) st.pex = p.boolean("pex"); if (p.get("utp")) st.utp = p.boolean("utp"); if (p.get("encryption")) st.encryption = std::min(2, std::max(0, (int)p.num("encryption")));
        auto clampI = [&](const char* k, int lo, int hi) { return (int)std::min<double>(hi, std::max<double>(lo, p.num(k))); };
        if (p.get("maxPeersPerTorrent")) st.maxPeersPerTorrent = clampI("maxPeersPerTorrent", 5, 400); if (p.get("maxPeersGlobal")) st.maxPeersGlobal = clampI("maxPeersGlobal", 20, 2000);
        if (p.get("uploadSlots")) st.uploadSlots = clampI("uploadSlots", 1, 50);
        if (p.get("upnp")) st.upnp = p.boolean("upnp"); if (p.get("natpmp")) st.natpmp = p.boolean("natpmp"); if (p.get("webrtc")) st.XSet("webrtc", p.boolean("webrtc") ? 1 : 0); if (p.get("lsd")) st.lsd = p.boolean("lsd"); if (p.get("addPublicTrackers")) st.addPublicTrackers = p.boolean("addPublicTrackers");
        if (p.get("connRate")) st.XSet("connRate", clampI("connRate", 5, 300)); if (p.get("connTimeoutMs")) st.XSet("connTimeoutMs", clampI("connTimeoutMs", 2000, 30000)); if (p.get("maxHalfOpen")) st.XSet("maxHalfOpen", clampI("maxHalfOpen", 10, 400));
        if (p.get("sockBufKiB")) st.XSet("sockBufKiB", clampI("sockBufKiB", 0, 8192)); if (p.get("statLog")) st.XSet("statLog", p.boolean("statLog") ? 1 : 0);
        if (p.get("extraTrackers") && p.get("extraTrackers")->t == J::STR) { std::string v = p.str("extraTrackers"); if (v.size() > 20000) v.resize(20000); st.x["extraTrackers"] = v; } // newline separated udp:// http:// https:// URLs, added to every non-private torrent
        if (p.get("ipv6Trackers")) st.XSet("trk6", p.boolean("ipv6Trackers") ? 1 : 0); if (p.get("dhtIpv6")) st.XSet("dht6", p.boolean("dhtIpv6") ? 1 : 0); if (p.get("dhtBep42")) st.XSet("dhtBep42", p.boolean("dhtBep42") ? 1 : 0);
        if (p.get("utpMtu4")) st.XSet("utpMtu4", clampI("utpMtu4", 576, 1400)); if (p.get("utpMtu6")) st.XSet("utpMtu6", clampI("utpMtu6", 576, 1400));
        if (p.get("utpSynTimeoutMs")) st.XSet("utpSynTimeoutMs", clampI("utpSynTimeoutMs", 1000, 15000)); if (p.get("webSeedPipeline")) st.XSet("webSeedPipeline", clampI("webSeedPipeline", 1, 8)); if (p.get("webSeedConns")) st.XSet("webSeedConns", clampI("webSeedConns", 1, 8)); if (p.get("webSeedRangeKiB")) st.XSet("webSeedRangeKiB", clampI("webSeedRangeKiB", 256, 16384)); if (p.get("announceRate")) st.XSet("announceRate", clampI("announceRate", 5, 300));
        if (p.get("mseTimeoutMs")) st.XSet("mseTimeoutMs", clampI("mseTimeoutMs", 2000, 30000)); if (p.get("hsTimeoutMs") || p.get("handshakeTimeoutMs")) st.XSet("hsTimeoutMs", (int)std::min(30000.0, std::max(2000.0, p.get("hsTimeoutMs") ? p.num("hsTimeoutMs") : p.num("handshakeTimeoutMs"))));
        if (p.get("stallWatchdog")) st.stallWatchdog = p.boolean("stallWatchdog"); if (p.get("resumeSaveSecs")) st.resumeSaveSecs = clampI("resumeSaveSecs", 10, 600);
        if (p.get("moveOnComplete")) st.moveOnComplete = p.boolean("moveOnComplete"); if (p.get("moveOnCompleteDir")) st.moveOnCompleteDir = FromUtf8(p.str("moveOnCompleteDir")); if (p.get("seedTimeLimitMin")) st.seedTimeLimitMin = clampI("seedTimeLimitMin", 0, 5256000);
        if (p.get("bwSchedEnabled")) st.bwSchedEnabled = p.boolean("bwSchedEnabled"); if (p.get("bwSchedFrom")) st.bwSchedFrom = clampI("bwSchedFrom", 0, 1439); if (p.get("bwSchedTo")) st.bwSchedTo = clampI("bwSchedTo", 0, 1439);
        if (p.get("bwSchedDays")) st.bwSchedDays = clampI("bwSchedDays", 0, 127); if (p.get("bwSchedDlKiB")) st.bwSchedDl = clampI("bwSchedDlKiB", 0, 10000000); if (p.get("bwSchedUlKiB")) st.bwSchedUl = clampI("bwSchedUlKiB", 0, 10000000);
        if (p.get("minFreeMB")) st.XSet("min_free_mb", clampI("minFreeMB", 0, 1000000)); if (p.get("fakeGuard")) st.XSet("fake_guard", p.boolean("fakeGuard") ? 1 : 0);
        if (p.get("excludeRegex")) st.x["exclude_regex"] = p.str("excludeRegex").substr(0, 2000);
        eng::SetSettings(st); return J::Bool(true);
    }
    if (m == "vault.list") { J a = J::Arr(); for (auto& v : eng::GetVault()) { J o = J::Obj(); o.set("id", J::Num(v.id)).set("name", J::Str(ToUtf8(v.name))).set("status", J::Str(ToUtf8(v.status))); a.a.push_back(o); } return a; }
    if (m == "vault.release") return J::Bool(eng::VaultRelease(idOf()));
    errCode = -32601; errMsg = "Method not found: " + m; return J();
}

// ---------------------------------------------------------------- streaming endpoint
static std::string MimeOf(const std::wstring& n) {
    std::string e; size_t d = n.rfind(L'.'); if (d != std::wstring::npos) e = Lc(ToUtf8(n.substr(d + 1)));
    static const struct { const char* e; const char* m; } T[] = { {"mp4","video/mp4"},{"m4v","video/mp4"},{"mkv","video/x-matroska"},{"webm","video/webm"},{"avi","video/x-msvideo"},{"mov","video/quicktime"},{"ts","video/mp2t"},{"mpg","video/mpeg"},{"mp3","audio/mpeg"},{"flac","audio/flac"},{"m4a","audio/mp4"},{"ogg","audio/ogg"},{"opus","audio/ogg"},{"wav","audio/wav"},{"jpg","image/jpeg"},{"png","image/png"},{"pdf","application/pdf"},{"txt","text/plain; charset=utf-8"} };
    for (auto& t : T) if (e == t.e) return t.m; return "application/octet-stream";
}
static void ServeStream(SOCKET s, const HReq& r) {
    // /stream/<id>/<file>?k=<token>
    if (!CtEq(QueryParam(r.query, "k"), g_streamToken)) { Reply(s, 403, "text/plain", "forbidden"); return; }
    int id = 0, fi = 0; if (sscanf(r.path.c_str(), "/stream/%d/%d", &id, &fi) != 2) { Reply(s, 404, "text/plain", "not found"); return; }
    std::wstring name; int64_t size = 0; bool complete = false; if (!eng::StreamFileInfo(id, fi, name, size, complete)) { Reply(s, 404, "text/plain", "no such file"); return; }
    int64_t from = 0, to = size - 1; bool ranged = false; auto rg = r.h.find("range");
    if (rg != r.h.end() && Lc(rg->second).compare(0, 6, "bytes=") == 0) {
        std::string v = rg->second.substr(6); size_t dash = v.find('-'); if (dash == std::string::npos || v.find(',') != std::string::npos) { Reply(s, 416, "text/plain", "bad range", "Content-Range: bytes */" + std::to_string((long long)size) + "\r\n"); return; }
        std::string a = v.substr(0, dash), b = v.substr(dash + 1);
        if (a.empty()) { int64_t n = atoll(b.c_str()); if (n <= 0) { Reply(s, 416, "text/plain", "bad range"); return; } from = std::max<int64_t>(0, size - n); } else { from = atoll(a.c_str()); if (!b.empty()) to = std::min<int64_t>(to, atoll(b.c_str())); }
        if (from >= size || to < from) { Reply(s, 416, "text/plain", "range not satisfiable", "Content-Range: bytes */" + std::to_string((long long)size) + "\r\n"); return; }
        ranged = true;
    }
    if (size == 0) { Reply(s, 200, MimeOf(name).c_str(), ""); return; }
    std::string h = std::string("HTTP/1.1 ") + (ranged ? "206 Partial Content" : "200 OK") + "\r\nContent-Type: " + MimeOf(name) + "\r\nAccept-Ranges: bytes\r\nContent-Length: " + std::to_string((long long)(to - from + 1)) + "\r\n";
    if (ranged) h += "Content-Range: bytes " + std::to_string((long long)from) + "-" + std::to_string((long long)to) + "/" + std::to_string((long long)size) + "\r\n";
    h += "Cache-Control: no-store\r\nConnection: close\r\n\r\n";
    if (!SendAllS(s, h.data(), h.size()) || r.method == "HEAD") return;
    std::vector<char> buf(1 << 20); int64_t pos = from; u64 lastData = NowMs();
    while (pos <= to && g_srvRun) {
        bool eof = false; int64_t n = eng::StreamRead(id, fi, pos, buf.data(), std::min<int64_t>((int64_t)buf.size(), to - pos + 1), eof);
        if (n < 0) return; if (eof) return;
        if (n == 0) { if (NowMs() - lastData > 90000) return; Sleep(150); continue; }
        if (!SendAllS(s, buf.data(), (size_t)n)) return; pos += n; lastData = NowMs();
    }
}

// ---------------------------------------------------------------- connection handling
static bool ReadRequest(SOCKET s, HReq& r) {
    std::string buf; char tmp[8192]; size_t hdrEnd = std::string::npos; SetRcvTimeout(s, 15000);
    while (hdrEnd == std::string::npos) { if (buf.size() > 65536) return false; int k = recv(s, tmp, sizeof tmp, 0); if (k <= 0) return false; buf.append(tmp, k); hdrEnd = buf.find("\r\n\r\n"); }
    std::string head = buf.substr(0, hdrEnd); size_t le = head.find("\r\n"); std::string line = head.substr(0, le == std::string::npos ? head.size() : le);
    size_t s1 = line.find(' '), s2 = line.rfind(' '); if (s1 == std::string::npos || s2 <= s1) return false;
    r.method = line.substr(0, s1); std::string target = line.substr(s1 + 1, s2 - s1 - 1); size_t q = target.find('?'); r.path = target.substr(0, q); if (q != std::string::npos) r.query = target.substr(q + 1);
    size_t p = le == std::string::npos ? head.size() : le + 2;
    while (p < head.size()) { size_t e = head.find("\r\n", p); if (e == std::string::npos) e = head.size(); std::string l = head.substr(p, e - p); size_t c = l.find(':'); if (c != std::string::npos) { std::string v = l.substr(c + 1); while (!v.empty() && v[0] == ' ') v.erase(0, 1); r.h[Lc(l.substr(0, c))] = v; } p = e + 2; }
    size_t cl = 0; auto it = r.h.find("content-length"); if (it != r.h.end()) cl = (size_t)std::min<long long>(atoll(it->second.c_str()), 16LL << 20); if (cl > 12u << 20) return false;
    r.body = buf.substr(hdrEnd + 4); while (r.body.size() < cl) { int k = recv(s, tmp, sizeof tmp, 0); if (k <= 0) return false; r.body.append(tmp, k); }
    if (r.body.size() > cl) r.body.resize(cl); return true;
}
static bool HostOk(const HReq& r, bool lan) {
    if (lan) return true; auto h = r.h.find("host"); if (h == r.h.end()) return false; std::string v = Lc(h->second); size_t c = v.rfind(':'); if (c != std::string::npos && v.find(']') == std::string::npos) v.erase(c);
    return v == "127.0.0.1" || v == "localhost" || v == "[::1]"; // blocks DNS-rebinding pages
}
struct ConnArg { SOCKET s; std::string ip; };
static DWORD WINAPI ConnMain(LPVOID a) {
    ConnArg* ca = (ConnArg*)a; SOCKET s = ca->s; HReq r; r.ip = ca->ip; delete ca;
    Settings set = eng::GetSettings(); bool lan = set.rpcLan || set.streamLan;
    if (!ReadRequest(s, r)) { closesocket(s); g_conns--; return 0; }
    if (!HostOk(r, lan)) { Reply(s, 403, "text/plain", "bad host"); closesocket(s); g_conns--; return 0; }
    if (r.path.compare(0, 8, "/stream/") == 0 && (r.method == "GET" || r.method == "HEAD")) ServeStream(s, r);
    else if (!set.rpcEnabled) Reply(s, 404, "text/plain", "RPC is disabled");
    else if (r.path == "/rpc" && r.method == "POST") {
        std::string why; if (!AuthOk(r, why)) { Reply(s, why[0] == 'C' ? 403 : 401, "application/json", "{\"error\":" + [&] { std::string o; JEsc(why, o); return o; }() + "}", "WWW-Authenticate: Basic realm=\"BITTI\", charset=\"UTF-8\"\r\n"); }
        else {
            J req; std::string out;
            if (!ParseJson(r.body, req) || req.t != J::OBJ) Reply(s, 400, "application/json", "{\"jsonrpc\":\"2.0\",\"error\":{\"code\":-32700,\"message\":\"Parse error\"},\"id\":null}");
            else {
                std::string m = req.str("method"); const J* pp = req.get("params"); J params = pp && pp->t == J::OBJ ? *pp : J::Obj(); std::string em; int ec = 0; J res = Rpc(m, params, em, ec);
                J resp = J::Obj(); resp.set("jsonrpc", J::Str("2.0")); if (ec) { J e = J::Obj(); e.set("code", J::Num(ec)).set("message", J::Str(em)); resp.set("error", e); } else resp.set("result", res);
                const J* id = req.get("id"); resp.set("id", id ? *id : J()); Reply(s, 200, "application/json", JStr(resp));
            }
        }
    } else if (r.path == "/" && r.method == "GET") Reply(s, 200, "text/plain; charset=utf-8", std::string(APP_NAME_A " RPC \xE2\x80\x94 POST JSON-RPC 2.0 to /rpc with HTTP Basic auth or an X-Api-Key header.\n"));
    else Reply(s, 404, "text/plain", "not found");
    closesocket(s); g_conns--; return 0;
}
static DWORD WINAPI AcceptMain(LPVOID) {
    while (g_srvRun) {
        PollFd pf[2] = {}; int np = 0; for (SOCKET x : { g_srv, g_srv6 }) if (x != INVALID_SOCKET) { pf[np].fd = x; pf[np++].events = POLLIN; }
        if (!np) { Sleep(50); continue; }
        if (PollSockets(pf, np, 250) <= 0) continue;
        for (SOCKET ls : { g_srv, g_srv6 }) {
            bool rdy = false; for (int k = 0; k < np; k++) if (pf[k].fd == ls && (pf[k].revents & POLLIN)) rdy = true; if (ls == INVALID_SOCKET || !rdy) continue; sockaddr_storage ss; socklen_t sl = sizeof ss; SOCKET c = accept(ls, (sockaddr*)&ss, &sl); if (c == INVALID_SOCKET) continue;
            if (g_conns >= 48) { closesocket(c); continue; }
            std::string ip = "?"; char b[64] = {}; if (ss.ss_family == AF_INET) inet_ntop(AF_INET, &((sockaddr_in*)&ss)->sin_addr, b, sizeof b); else inet_ntop(AF_INET6, &((sockaddr_in6*)&ss)->sin6_addr, b, sizeof b); ip = b;
            g_conns++; HANDLE h = CreateThread(nullptr, 0, ConnMain, new ConnArg{ c, ip }, 0, nullptr); if (h) CloseHandle(h); else { g_conns--; closesocket(c); }
        }
    }
    return 0;
}
static bool SrvStart(int port, bool lan) {
    if (!g_srvCsInit) { InitializeCriticalSection(&g_srvCs); g_srvCsInit = true; }
    if (g_srvRun) return true;
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP); if (s == INVALID_SOCKET) { g_lastErr = "socket failed"; return false; }
    int on = 1;
#ifdef _WIN32
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (char*)&on, sizeof on); // on Windows SO_REUSEADDR would let another program listen on our port too
#else
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (char*)&on, sizeof on);
#endif
    sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_port = htons((u_short)port); a.sin_addr.s_addr = lan ? htonl(INADDR_ANY) : htonl(INADDR_LOOPBACK);
    if (bind(s, (sockaddr*)&a, sizeof a) != 0 || listen(s, 32) != 0) { closesocket(s); g_lastErr = "cannot listen on port " + std::to_string(port); return false; }
    socklen_t al = sizeof a; getsockname(s, (sockaddr*)&a, &al); g_srvPort = ntohs(a.sin_port); g_srv = s;
    SOCKET s6 = socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP);
    if (s6 != INVALID_SOCKET) { setsockopt(s6, IPPROTO_IPV6, IPV6_V6ONLY, (char*)&on, sizeof on); sockaddr_in6 b = {}; b.sin6_family = AF_INET6; b.sin6_port = htons((u_short)g_srvPort); b.sin6_addr = lan ? in6addr_any : in6addr_loopback; if (bind(s6, (sockaddr*)&b, sizeof b) == 0 && listen(s6, 32) == 0) g_srv6 = s6; else closesocket(s6); }
    if (g_streamToken.empty()) g_streamToken = HexRandom(16);
    g_srvRun = true; g_srvThread = CreateThread(nullptr, 0, AcceptMain, nullptr, 0, nullptr); g_lastErr.clear(); return true;
}
static void SrvStop() {
    if (!g_srvRun) return; g_srvRun = false; if (g_srvThread) { WaitForSingleObject(g_srvThread, 2000); CloseHandle(g_srvThread); g_srvThread = nullptr; }
    if (g_srv != INVALID_SOCKET) closesocket(g_srv); if (g_srv6 != INVALID_SOCKET) closesocket(g_srv6); g_srv = g_srv6 = INVALID_SOCKET; g_srvPort = 0;
    for (int i = 0; i < 40 && g_conns > 0; i++) Sleep(50);
}

bool eng::RpcStart() {
    Settings s = eng::GetSettings(); if (!s.rpcEnabled) return false;
    if (g_srvRun) SrvStop();
    if (s.apiKey.empty()) { s.apiKey = HexRandom(20); eng::SetSettings(s); }
    return SrvStart(s.rpcPort > 0 ? s.rpcPort : 8765, s.rpcLan);
}
void eng::RpcStop() { SrvStop(); }
std::wstring eng::RpcStatus() {
    Settings s = eng::GetSettings(); if (!s.rpcEnabled && !g_srvRun) return L"Remote control is off";
    if (g_srvRun) return std::wstring(L"Listening on ") + (s.rpcLan ? L"all interfaces" : L"127.0.0.1") + L":" + std::to_wstring(g_srvPort) + (s.rpcEnabled ? L"" : L" (streaming only)");
    return L"Not running: " + FromUtf8(g_lastErr);
}
void eng::RpcSetPassword(const std::wstring& user, const std::wstring& password) {
    Settings s = eng::GetSettings(); s.rpcUser = user.empty() ? L"admin" : user; s.rpcSalt = HexRandom(16); s.rpcHash = PwHash(s.rpcSalt, ToUtf8(password)); eng::SetSettings(s);
}
std::string eng::RpcApiKey(bool regenerate) { Settings s = eng::GetSettings(); if (s.apiKey.empty() || regenerate) { s.apiKey = HexRandom(20); eng::SetSettings(s); } return s.apiKey; }

std::string eng::StreamUrl(int id, int fileIndex) {
    std::wstring n; int64_t sz; bool c; if (!eng::StreamFileInfo(id, fileIndex, n, sz, c)) return "";
    if (!g_srvRun) { Settings s = eng::GetSettings(); if (!SrvStart(s.rpcEnabled ? (s.rpcPort > 0 ? s.rpcPort : 8765) : 0, s.streamLan || s.rpcLan)) return ""; }
    return "http://127.0.0.1:" + std::to_string(g_srvPort) + "/stream/" + std::to_string(id) + "/" + std::to_string(fileIndex) + "?k=" + g_streamToken;
}
bool eng::StreamOpenPlayer(int id, int fileIndex, std::wstring& err) {
    std::string url = eng::StreamUrl(id, fileIndex); if (url.empty()) { err = L"Cannot start the streaming server"; return false; }
    eng::SetSequential(id, true);
#ifdef _WIN32
    std::wstring vlc = eng::GetSettings().XStr("player");
    if (vlc.empty()) { for (const wchar_t* e : { L"ProgramFiles", L"ProgramFiles(x86)" }) { wchar_t b[600]; DWORD r = GetEnvironmentVariableW(e, b, 600); if (!r || r >= 600) continue; std::wstring c = std::wstring(b) + L"\\VideoLAN\\VLC\\vlc.exe"; if (GetFileAttributesW(c.c_str()) != INVALID_FILE_ATTRIBUTES) { vlc = c; break; } } }
    if (!vlc.empty()) {
        std::wstring cmd = L"\"" + vlc + L"\" \"" + FromUtf8(url) + L"\""; STARTUPINFOW si = {}; si.cb = sizeof si; PROCESS_INFORMATION pi = {};
        if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); return true; }
        err = L"Could not start the player"; return false;
    }
    ShellExecuteW(nullptr, L"open", FromUtf8(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL); return true; // no VLC: the default handler for http video links
#else
    err = L"Launching a player is not available in the test harness"; return false;
#endif
}

// ================================================================= search providers
static std::vector<SearchProvider> g_providers; static bool g_provLoaded = false;
static SearchProvider IaProvider() { SearchProvider p; p.name = L"Internet Archive"; p.builtin = true; p.kind = 0; p.url = L"https://archive.org/advancedsearch.php?q={q}%20AND%20mediatype%3A(movies%20OR%20audio%20OR%20texts%20OR%20software%20OR%20data)&fl%5B%5D=identifier&fl%5B%5D=title&fl%5B%5D=item_size&rows=30&output=json"; p.itemsPath = L"response.docs"; p.titleKey = L"title"; p.linkKey = L"identifier"; p.sizeKey = L"item_size"; return p; }
static void ProvLoad() {
    if (g_provLoaded) return; g_provLoaded = true; g_providers.clear(); g_providers.push_back(IaProvider());
    bytes raw; if (!ReadWholeFile(SearchPath(), raw)) return; size_t p = 0;
    while (p < raw.size()) { size_t e = raw.find('\n', p); if (e == std::string::npos) e = raw.size(); std::string l = raw.substr(p, e - p); p = e + 1; std::vector<std::string> f; size_t s = 0; for (;;) { size_t t = l.find('\t', s); if (t == std::string::npos) { f.push_back(l.substr(s)); break; } f.push_back(l.substr(s, t - s)); s = t + 1; }
        if (f.size() < 8) continue; SearchProvider sp; sp.name = FromUtf8(f[0]); sp.url = FromUtf8(f[1]); sp.kind = atoi(f[2].c_str()); sp.itemsPath = FromUtf8(f[3]); sp.titleKey = FromUtf8(f[4]); sp.linkKey = FromUtf8(f[5]); sp.sizeKey = FromUtf8(f[6]); sp.seedKey = FromUtf8(f[7]); sp.enabled = f.size() < 9 || f[8] != "0"; if (sp.name != L"Internet Archive") g_providers.push_back(sp); else g_providers[0].enabled = sp.enabled; }
}
std::vector<SearchProvider> eng::GetSearchProviders() { Lock l; ProvLoad(); return g_providers; }
void eng::SetSearchProviders(const std::vector<SearchProvider>& v) {
    Lock l; ProvLoad(); g_providers.clear(); g_providers.push_back(IaProvider()); bool iaOn = true;
    for (auto& p : v) { if (p.name == L"Internet Archive") { iaOn = p.enabled; continue; } if (p.url.empty() || p.name.empty()) continue; g_providers.push_back(p); } g_providers[0].enabled = iaOn;
    bytes o; auto cl = [](std::wstring w) { std::string s = ToUtf8(w); for (auto& c : s) if (c == '\t' || c == '\n' || c == '\r') c = ' '; return s; };
    for (auto& p : g_providers) o += cl(p.name) + "\t" + cl(p.url) + "\t" + std::to_string(p.kind) + "\t" + cl(p.itemsPath) + "\t" + cl(p.titleKey) + "\t" + cl(p.linkKey) + "\t" + cl(p.sizeKey) + "\t" + cl(p.seedKey) + "\t" + (p.enabled ? "1" : "0") + "\n";
    WriteWholeFileAtomic(SearchPath(), o);
}
static std::string UrlEnc(const std::string& s) { std::string o; for (unsigned char c : s) { if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c; else { char b[8]; snprintf(b, sizeof b, "%%%02X", c); o += b; } } return o; }
static std::string Between(const std::string& s, const std::string& a, const std::string& b, size_t from, size_t* end = nullptr) {
    size_t i = s.find(a, from); if (i == std::string::npos) return ""; i += a.size(); size_t j = s.find(b, i); if (j == std::string::npos) return ""; if (end) *end = j + b.size(); return s.substr(i, j - i);
}
static std::string Unxml(std::string s) { if (s.compare(0, 9, "<![CDATA[") == 0 && s.size() >= 12) s = s.substr(9, s.size() - 12); size_t p; while ((p = s.find("&amp;")) != std::string::npos) s.replace(p, 5, "&"); while ((p = s.find("&lt;")) != std::string::npos) s.replace(p, 4, "<"); while ((p = s.find("&gt;")) != std::string::npos) s.replace(p, 4, ">"); while ((p = s.find("&quot;")) != std::string::npos) s.replace(p, 6, "\""); return s; }
static std::string SizeText(double v) { char b[40]; if (v >= 1073741824.0) snprintf(b, sizeof b, "%.2f GiB", v / 1073741824.0); else if (v >= 1048576.0) snprintf(b, sizeof b, "%.1f MiB", v / 1048576.0); else if (v > 0) snprintf(b, sizeof b, "%.0f KiB", v / 1024.0); else return ""; return b; }
std::vector<SearchHit> eng::Search(const std::wstring& query, std::wstring& err) {
    std::vector<SearchProvider> provs; { Lock l; ProvLoad(); provs = g_providers; } std::vector<SearchHit> out; err.clear(); std::string q = UrlEnc(ToUtf8(query));
    if (q.empty()) { err = L"Empty search"; return out; }
    for (auto& p : provs) {
        if (!p.enabled) continue; std::string url = ToUtf8(p.url); size_t k; while ((k = url.find("{q}")) != std::string::npos) url.replace(k, 3, q);
        bytes body; std::wstring e; int status = 0; if (!NetHttpGet(url, body, e, 20000, "GET", "", "Accept: application/json, application/rss+xml, text/xml\r\n", 4u << 20, &status) || (status && status != 200)) { err += p.name + L": " + (e.empty() ? L"HTTP " + std::to_wstring(status) : e) + L"\n"; continue; }
        if (p.kind == 0) {
            J root; if (!ParseJson(body, root)) { err += p.name + L": unreadable JSON\n"; continue; }
            const J* cur = &root; std::string path = ToUtf8(p.itemsPath); size_t s = 0; while (cur && !path.empty() && s <= path.size()) { size_t d = path.find('.', s); if (d == std::string::npos) d = path.size(); cur = cur->get(path.substr(s, d - s)); s = d + 1; if (d == path.size()) break; }
            if (!cur || cur->t != J::ARR) { err += p.name + L": no results list at \"" + p.itemsPath + L"\"\n"; continue; }
            for (auto& it : cur->a) {
                if (it.t != J::OBJ) continue; SearchHit h; h.provider = p.name; h.title = FromUtf8(it.str(ToUtf8(p.titleKey))); std::string lk = it.str(ToUtf8(p.linkKey));
                if (lk.empty()) { if (const J* v = it.get(ToUtf8(p.linkKey))) if (v->t == J::NUM) lk = std::to_string((long long)v->n); }
                if (p.name == L"Internet Archive") { h.detail = L"https://archive.org/details/" + FromUtf8(lk); h.url = L"https://archive.org/download/" + FromUtf8(lk) + L"/" + FromUtf8(lk) + L"_archive.torrent"; }
                else { if (lk.compare(0, 7, "magnet:") == 0) h.magnet = FromUtf8(lk); else h.url = FromUtf8(lk); }
                if (!p.sizeKey.empty()) h.size = FromUtf8(SizeText(it.num(ToUtf8(p.sizeKey)))); if (!p.seedKey.empty()) h.seeders = (int)it.num(ToUtf8(p.seedKey), -1);
                if (!h.title.empty()) out.push_back(h);
            }
        } else {
            std::string x = body; size_t pos = 0; int n = 0;
            while (n < 60) { size_t i = x.find("<item", pos); if (i == std::string::npos) break; size_t j = x.find("</item>", i); if (j == std::string::npos) break; std::string it = x.substr(i, j - i); pos = j + 7; n++;
                SearchHit h; h.provider = p.name; h.title = FromUtf8(Unxml(Between(it, "<title>", "</title>", 0))); std::string lk = Unxml(Between(it, "<link>", "</link>", 0)); std::string enc = Between(it, "<enclosure", ">", 0); size_t u = enc.find("url=\"");
                if (u != std::string::npos) { size_t e2 = enc.find('"', u + 5); if (e2 != std::string::npos) lk = Unxml(enc.substr(u + 5, e2 - u - 5)); }
                if (lk.compare(0, 7, "magnet:") == 0) h.magnet = FromUtf8(lk); else h.url = FromUtf8(lk); if (!h.title.empty()) out.push_back(h); }
        }
    }
    return out;
}

// ================================================================= browser extension (Chrome / Edge / Brave, Manifest V3)
static const char* EXT_MANIFEST = R"JSON({
  "manifest_version": 3,
  "name": "BITTI Download Interceptor",
  "version": "1.0",
  "homepage_url": "https://nanumanojbhat.github.io/BITTI/",
  "description": "Sends .torrent files and magnet links to BITTI instead of downloading them in the browser.",
  "permissions": ["downloads", "storage", "contextMenus", "notifications"],
  "host_permissions": ["http://127.0.0.1/*", "http://localhost/*"],
  "background": { "service_worker": "background.js" },
  "content_scripts": [{ "matches": ["<all_urls>"], "js": ["content.js"], "run_at": "document_start", "all_frames": true }],
  "action": { "default_title": "BITTI", "default_popup": "popup.html" },
  "options_page": "options.html"
})JSON";
static const char* EXT_BACKGROUND = R"JS(const DEF = { url: 'http://127.0.0.1:8765/rpc', key: '', intercept: true };
async function cfg() { return Object.assign({}, DEF, await chrome.storage.local.get(Object.keys(DEF))); }
async function rpc(method, params) {
  const c = await cfg();
  const r = await fetch(c.url, { method: 'POST', headers: { 'Content-Type': 'application/json', 'X-Api-Key': c.key }, body: JSON.stringify({ jsonrpc: '2.0', id: 1, method, params }) });
  if (r.status === 401) throw new Error('BITTI refused the API key');
  const j = await r.json(); if (j.error) throw new Error(j.error.message); return j.result;
}
async function sendToBitti(uri) {
  try { const res = await rpc('torrents.add', { uri }); notify('Sent to BITTI', res.note || uri.slice(0, 90)); return true; }
  catch (e) { notify('BITTI is not reachable', String(e.message || e)); return false; }
}
function notify(title, message) { chrome.notifications.create({ type: 'basic', iconUrl: 'data:image/gif;base64,R0lGODlhAQABAAAAACw=', title, message }); }
chrome.downloads.onCreated.addListener(async (item) => {
  const c = await cfg(); if (!c.intercept) return;
  const u = item.finalUrl || item.url || '';
  const isTorrent = /\.torrent(\?|#|$)/i.test(u) || item.mime === 'application/x-bittorrent' || /\.torrent$/i.test(item.filename || '');
  if (u.startsWith('magnet:') || isTorrent) { if (await sendToBitti(u)) { chrome.downloads.cancel(item.id); chrome.downloads.erase({ id: item.id }); } }
});
chrome.runtime.onMessage.addListener((m, s, reply) => { if (m && m.magnet) sendToBitti(m.magnet).then(reply); return true; });
chrome.runtime.onInstalled.addListener(() => chrome.contextMenus.create({ id: 'bitti', title: 'Download with BITTI', contexts: ['link'] }));
chrome.contextMenus.onClicked.addListener((i) => { if (i.menuItemId === 'bitti' && i.linkUrl) sendToBitti(i.linkUrl); });
)JS";
static const char* EXT_CONTENT = R"JS(document.addEventListener('click', (e) => {
  const a = e.target && e.target.closest ? e.target.closest('a[href^="magnet:"]') : null;
  if (!a) return;
  e.preventDefault(); e.stopPropagation();
  chrome.runtime.sendMessage({ magnet: a.href });
}, true);
)JS";
static const char* EXT_POPUP_HTML = R"HTML(<!doctype html><meta charset="utf-8"><style>body{font:13px Segoe UI,sans-serif;width:320px;margin:10px}input,button{width:100%;box-sizing:border-box;margin:4px 0;padding:6px}#s{color:#555;white-space:pre-wrap}</style>
<b>BITTI</b><div id="s">Checking…</div><input id="u" placeholder="Paste a magnet link or .torrent URL"><button id="b">Add to BITTI</button><button id="o">Settings</button><script src="popup.js"></script>)HTML";
static const char* EXT_POPUP_JS = R"JS(const $ = (i) => document.getElementById(i);
async function call(method, params) { const c = await chrome.storage.local.get(['url', 'key']); const r = await fetch(c.url || 'http://127.0.0.1:8765/rpc', { method: 'POST', headers: { 'Content-Type': 'application/json', 'X-Api-Key': c.key || '' }, body: JSON.stringify({ jsonrpc: '2.0', id: 1, method, params }) }); const j = await r.json(); if (j.error) throw new Error(j.error.message); return j.result; }
call('stats', {}).then(s => { $('s').textContent = s.app + '\nDown ' + Math.round(s.dlRate / 1024) + ' KiB/s  Up ' + Math.round(s.ulRate / 1024) + ' KiB/s\n' + s.network; }).catch(e => { $('s').textContent = 'Not connected: ' + e.message; });
$('b').onclick = async () => { try { const r = await call('torrents.add', { uri: $('u').value.trim() }); $('s').textContent = 'Added (id ' + r.id + ')'; $('u').value = ''; } catch (e) { $('s').textContent = e.message; } };
$('o').onclick = () => chrome.runtime.openOptionsPage();
)JS";
static const char* EXT_OPTIONS_HTML = R"HTML(<!doctype html><meta charset="utf-8"><title>BITTI extension</title><style>body{font:14px Segoe UI,sans-serif;max-width:560px;margin:24px}label{display:block;margin:12px 0 4px}input[type=text],input[type=password]{width:100%;padding:6px}</style>
<h2>BITTI Download Interceptor</h2><label>RPC address</label><input id="url" type="text"><label>API key (BITTI &rsaquo; Settings &rsaquo; Remote control)</label><input id="key" type="password">
<label><input id="int" type="checkbox"> Send .torrent downloads and magnet links to BITTI</label><p><button id="save">Save</button> <span id="m"></span></p><script src="options.js"></script>)HTML";
static const char* EXT_OPTIONS_JS = R"JS(const $ = (i) => document.getElementById(i);
chrome.storage.local.get(['url', 'key', 'intercept']).then(c => { $('url').value = c.url || 'http://127.0.0.1:8765/rpc'; $('key').value = c.key || ''; $('int').checked = c.intercept !== false; });
$('save').onclick = async () => { await chrome.storage.local.set({ url: $('url').value.trim(), key: $('key').value.trim(), intercept: $('int').checked }); $('m').textContent = 'Saved'; };
)JS";
bool eng::ExportBrowserExtension(const std::wstring& folder, std::wstring& err) {
    MakeDirs(folder);
    struct F { const wchar_t* n; const char* c; } files[] = { { L"manifest.json", EXT_MANIFEST }, { L"background.js", EXT_BACKGROUND }, { L"content.js", EXT_CONTENT }, { L"popup.html", EXT_POPUP_HTML }, { L"popup.js", EXT_POPUP_JS }, { L"options.html", EXT_OPTIONS_HTML }, { L"options.js", EXT_OPTIONS_JS } };
    for (auto& f : files) if (!WriteWholeFileAtomic(folder + L"\\" + f.n, f.c)) { err = std::wstring(L"Cannot write ") + f.n; return false; }
    return true;
}

// ================================================================= keep the background services in step with Settings
static std::string g_rpcSig, g_ircSig; static bool g_srvForRpc = false;
void eng::ServicesApply() {
    Settings s = eng::GetSettings();
    std::string rsig = s.rpcEnabled ? ("on:" + std::to_string(s.rpcPort) + ":" + (s.rpcLan ? "lan" : "lo")) : "off";
    if (rsig != g_rpcSig || (s.rpcEnabled && !g_srvRun)) {
        if (s.rpcEnabled) { if (g_srvRun) SrvStop(); g_srvForRpc = eng::RpcStart(); }
        else if (g_srvRun && g_srvForRpc) { SrvStop(); g_srvForRpc = false; }
        g_rpcSig = rsig;
    }
    std::string isig;
    if (s.XBool("irc_enable")) for (const char* k : { "irc_host", "irc_port", "irc_tls", "irc_nick", "irc_channels", "irc_pass", "irc_nickserv", "irc_chankey" }) { auto it = s.x.find(k); isig += (it == s.x.end() ? "" : it->second) + "\x01"; }
    else isig = "off";
    if (isig != g_ircSig) { eng::IrcStop(); if (isig != "off") eng::IrcStart(); g_ircSig = isig; }
}

int eng::AddUrl(const std::string& uri, const std::wstring& saveDir, bool paused, std::wstring& err) {
    int id = 0; std::wstring save = saveDir.empty() ? eng::GetSettings().downloadDir : saveDir;
    if (!AddUri(uri, save, paused, L"", id, err)) return 0; return id;
}
