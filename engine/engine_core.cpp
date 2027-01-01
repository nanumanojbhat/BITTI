// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// engine_core.cpp - torrents, storage, peer wire protocol, piece picking, main loop
#include "internal.h"
#include "brand.h"
#include <chrono>
#ifdef _WIN32
#include <shellapi.h>
#include <shlobj.h>
#include <knownfolders.h>
#endif

CRITICAL_SECTION g_cs;
Settings g_set;
std::vector<Torrent*> g_torrents;
bytes g_peerId;
int g_port = 0;
SOCKET g_udp = INVALID_SOCKET, g_udp6 = INVALID_SOCKET;
std::wstring g_dataDir;
std::atomic<bool> g_running{false};
std::wstring g_upnpStatus = L"UPnP: off";

static SOCKET g_listen = INVALID_SOCKET, g_listen6 = INVALID_SOCKET; // IPv4 + IPv6 (dual stack, BEP 7)
static HANDLE g_thread = nullptr;
static std::vector<Peer*> g_pending;           // incoming, before handshake
static std::vector<AnnounceResult> g_results;  // from tracker threads
static CRITICAL_SECTION g_rcs;
static std::deque<std::pair<std::wstring, std::wstring>> g_events;
static double g_dlTokens = 0, g_ulTokens = 0;
static Rate g_dlRate, g_ulRate;
static int64_t g_sessDown = 0, g_sessUp = 0;
static std::deque<float> g_histDl, g_histUl;
static bool g_incomingSeen = false;
static int g_nextId = 1;
static bool g_settingsDirty = false;
static const int BLOCK = 16384;
static void NetReroute();

Torrent* FindTorrent(int id) { for (auto t : g_torrents) if (t->id == id && !t->removeReq) return t; return nullptr; }
Torrent* FindTorrentIh(const bytes& ih) { for (auto t : g_torrents) if (!t->removeReq && IhIs(t, ih)) return t; return nullptr; }
static bool BeingRemoved(const bytes& ih) { for (auto t : g_torrents) if (t->removeReq && IhIs(t, ih)) return true; return false; }
void PostAnnounceResult(const AnnounceResult& r) { EnterCriticalSection(&g_rcs); g_results.push_back(r); LeaveCriticalSection(&g_rcs); }
static inline bool UtpSockFor(const Addr& a) { return (a.is6 ? g_udp6 : g_udp) != INVALID_SOCKET; }
bool SendDgram(const char* d, int n, const Addr& to) {
    sockaddr_storage relay; int rlen;
    if (NetProxyUdpReady(relay, rlen)) { // tunnel through the SOCKS5 relay: wrap, then send to the relay endpoint (reached over the v4 UDP socket)
        bytes w; NetProxyUdpWrap(to, d, n, w);
        SOCKET s = relay.ss_family == AF_INET6 ? g_udp6 : g_udp; if (s == INVALID_SOCKET) s = g_udp; if (s == INVALID_SOCKET) return false;
        return sendto(s, w.data(), (int)w.size(), 0, (sockaddr*)&relay, rlen) >= 0;
    }
    if (!NetUdpAllowed()) return false; // strict proxy and no association (it may have dropped a moment ago): never the direct route
    if (to.is6) { if (g_udp6 == INVALID_SOCKET) return false; sockaddr_in6 s6 = to.sa6(); return sendto(g_udp6, d, n, 0, (sockaddr*)&s6, sizeof s6) >= 0; }
    if (g_udp == INVALID_SOCKET) return false; sockaddr_in sa = to.sa(); return sendto(g_udp, d, n, 0, (sockaddr*)&sa, sizeof sa) >= 0;
}
void UdpSend(const bytes& b, const Addr& to) { SendDgram(b.data(), (int)b.size(), to); } // v4 or v6 socket (DHT BEP 32)
static std::vector<std::pair<int, std::vector<Addr>>> g_extraPeers; // from side-channel announces (IPv6 UDP tracker), guarded by g_rcs
static std::vector<std::pair<int, std::vector<Addr>>> g_extraSrc;
// ---- WP0: loop timing (µs from a steady clock) and 60 s choke-event ring
static inline double NowUsD() { return (double)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static struct LoopStat { double sumMs = 0, maxMs = 0; int n = 0; double pubAvg = 0, pubMax = 0; u64 winStart = 0; } g_loop;
static int g_chokeRing[61]; static int g_chokeIdx = 0; static int g_chokePerMin = 0;
static int g_annBudget = 30; // announces that may start this second (all torrents together)

static void PushEvent(const std::wstring& a, const std::wstring& b) { g_events.push_back({a, b}); if (g_events.size() > 50) g_events.pop_front(); }
void EnginePushEvent(const std::wstring& a, const std::wstring& b) { PushEvent(a, b); }

// ============================================================== settings persistence
static std::wstring SettingsPath() { return g_dataDir + L"\\settings.dat"; }
static void SaveSettings() {
    BVal d = BVal::Dict(); auto& s = g_set;
    d["dir"] = BVal::Str(ToUtf8(s.downloadDir)); d["watch"] = BVal::Str(ToUtf8(s.watchDir));
    d["port"] = BVal::Int(s.port); d["dl"] = BVal::Int(s.dlLimit); d["ul"] = BVal::Int(s.ulLimit);
    d["adl"] = BVal::Int(s.altDlLimit); d["aul"] = BVal::Int(s.altUlLimit); d["alt"] = BVal::Int(s.altSpeed);
    d["mpt"] = BVal::Int(s.maxPeersPerTorrent); d["mpg"] = BVal::Int(s.maxPeersGlobal); d["slots"] = BVal::Int(s.uploadSlots);
    d["mad"] = BVal::Int(s.maxActiveDownloads); d["ratio"] = BVal::Int((int64_t)(s.seedRatio * 1000));
    d["dht"] = BVal::Int(s.dht); d["pex"] = BVal::Int(s.pex); d["upnp"] = BVal::Int(s.upnp); d["sp"] = BVal::Int(s.startPaused);
    d["tray"] = BVal::Int(s.trayOnClose); d["notify"] = BVal::Int(s.notify); d["nosleep"] = BVal::Int(s.preventSleep); d["motw"] = BVal::Int(s.motw);
    d["done"] = BVal::Int(s.doneAction); d["sch"] = BVal::Int(s.schedEnabled); d["schf"] = BVal::Int(s.schedFrom); d["scht"] = BVal::Int(s.schedTo); d["schd"] = BVal::Int(s.schedDays);
    d["ask"] = BVal::Int(s.askOnAdd);
    d["lsd"] = BVal::Int(s.lsd); d["enc"] = BVal::Int(s.encryption); d["pubtr"] = BVal::Int(s.addPublicTrackers);
    d["natpmp"] = BVal::Int(s.natpmp); d["dlm"] = BVal::Int(s.dataLimitMB); d["dlp"] = BVal::Int(s.dataLimitPeriod); d["dlu"] = BVal::Int(s.dataLimitCountUp); d["utp"] = BVal::Int(s.utp);
    d["ipf"] = BVal::Int(s.ipFilter); d["ipfp"] = BVal::Str(ToUtf8(s.ipFilterPath));
    d["pxt"] = BVal::Int(s.proxyType); d["pxh"] = BVal::Str(ToUtf8(s.proxyHost)); d["pxp"] = BVal::Int(s.proxyPort); d["pxu"] = BVal::Str(ToUtf8(s.proxyUser)); d["pxw"] = BVal::Str(ProtectStr(ToUtf8(s.proxyPass)));
    d["pxpe"] = BVal::Int(s.proxyPeers); d["pxtr"] = BVal::Int(s.proxyTrackers); d["pxs"] = BVal::Int(s.proxyStrict); d["bind"] = BVal::Str(ToUtf8(s.bindAdapter)); d["kill"] = BVal::Int(s.killSwitch);
    d["rpc"] = BVal::Int(s.rpcEnabled); d["rpcp"] = BVal::Int(s.rpcPort); d["rpcu"] = BVal::Str(ToUtf8(s.rpcUser)); d["rpcs"] = BVal::Str(s.rpcSalt); d["rpch"] = BVal::Str(s.rpcHash); d["rpcl"] = BVal::Int(s.rpcLan); d["apik"] = BVal::Str(s.apiKey); d["strl"] = BVal::Int(s.streamLan);
    d["wdog"] = BVal::Int(s.stallWatchdog); d["rsave"] = BVal::Int(s.resumeSaveSecs); d["moc"] = BVal::Int(s.moveOnComplete); d["mocd"] = BVal::Str(ToUtf8(s.moveOnCompleteDir)); d["stl"] = BVal::Int(s.seedTimeLimitMin);
    d["bws"] = BVal::Int(s.bwSchedEnabled); d["bwf"] = BVal::Int(s.bwSchedFrom); d["bwt"] = BVal::Int(s.bwSchedTo); d["bwd"] = BVal::Int(s.bwSchedDays); d["bwdl"] = BVal::Int(s.bwSchedDl); d["bwul"] = BVal::Int(s.bwSchedUl);
    { BVal xd = BVal::Dict(); for (auto& kv : s.x) xd[kv.first.c_str()] = BVal::Str(kv.second); d["x"] = xd; }
    { // keep the last good settings file as .bak so a damaged settings.dat never resets everything
        bytes old; BVal cd; if (ReadWholeFile(SettingsPath(), old) && BDecode(old, cd) && cd.t == BVal::DICT) WriteWholeFileAtomic(SettingsPath() + L".bak", old);
    }
    WriteWholeFileAtomic(SettingsPath(), BEncode(d));
}
#ifdef BITTI_ANDROID
static const int kDefPeers = 55;   // connections per torrent (phone: battery / NAT table friendly)
#else
static const int kDefPeers = 100;  // connections per torrent (desktop)
#endif
static const int kDefSlots = 4;     // upload slots per torrent
static void LoadSettings() {
    bytes raw; BVal d; auto& s = g_set;
    s.maxPeersPerTorrent = kDefPeers; s.uploadSlots = kDefSlots; // used when no settings file / key exists
    bool okSet = ReadWholeFile(SettingsPath(), raw) && BDecode(raw, d) && d.t == BVal::DICT;
    if (!okSet) { raw.clear(); d = BVal(); okSet = ReadWholeFile(SettingsPath() + L".bak", raw) && BDecode(raw, d) && d.t == BVal::DICT; if (okSet) PushEvent(L"Settings recovered", L"settings.dat was damaged; the previous good copy was restored"); }
    if (okSet) {
        s.downloadDir = FromUtf8(d.str("dir")); s.watchDir = FromUtf8(d.str("watch"));
        s.port = (int)d.num("port"); s.dlLimit = (int)d.num("dl"); s.ulLimit = (int)d.num("ul");
        s.altDlLimit = (int)d.num("adl", 1024); s.altUlLimit = (int)d.num("aul", 256); s.altSpeed = d.num("alt") != 0;
        s.maxPeersPerTorrent = (int)d.num("mpt", kDefPeers); s.maxPeersGlobal = (int)d.num("mpg", 800); s.uploadSlots = (int)d.num("slots", kDefSlots);
        s.maxActiveDownloads = (int)d.num("mad", 5); s.seedRatio = d.num("ratio") / 1000.0;
        s.dht = d.num("dht", 1) != 0; s.pex = d.num("pex", 1) != 0; s.upnp = d.num("upnp", 1) != 0; s.startPaused = d.num("sp") != 0;
        s.trayOnClose = d.num("tray", 1) != 0; s.notify = d.num("notify", 1) != 0; s.preventSleep = d.num("nosleep", 1) != 0; s.motw = d.num("motw", 1) != 0;
        s.doneAction = (int)d.num("done"); s.schedEnabled = d.num("sch") != 0; s.schedFrom = (int)d.num("schf", 1); s.schedTo = (int)d.num("scht", 7); s.schedDays = (int)d.num("schd", 127);
        s.askOnAdd = d.num("ask", 1) != 0;
        s.lsd = d.num("lsd", 1) != 0; s.encryption = (int)d.num("enc", 1); s.addPublicTrackers = d.num("pubtr", 1) != 0;
        s.natpmp = d.num("natpmp", 1) != 0; s.dataLimitMB = (int)std::max<int64_t>(0, d.num("dlm")); s.dataLimitPeriod = (int)std::min<int64_t>(3, std::max<int64_t>(0, d.num("dlp"))); s.dataLimitCountUp = d.num("dlu", 1) != 0; s.utp = d.num("utp", 1) != 0;
        s.ipFilter = d.num("ipf") != 0; s.ipFilterPath = FromUtf8(d.str("ipfp"));
        s.proxyType = (int)std::min<int64_t>(2, std::max<int64_t>(0, d.num("pxt"))); s.proxyHost = FromUtf8(d.str("pxh")); s.proxyPort = (int)d.num("pxp", 1080); s.proxyUser = FromUtf8(d.str("pxu")); s.proxyPass = FromUtf8(UnprotectStr(d.str("pxw")));
        s.proxyPeers = d.num("pxpe", 1) != 0; s.proxyTrackers = d.num("pxtr", 1) != 0; s.proxyStrict = d.num("pxs", 1) != 0; s.bindAdapter = FromUtf8(d.str("bind")); s.killSwitch = d.num("kill", 1) != 0;
        s.rpcEnabled = d.num("rpc") != 0; s.rpcPort = (int)d.num("rpcp", 8765); { std::string u = d.str("rpcu"); if (!u.empty()) s.rpcUser = FromUtf8(u); } s.rpcSalt = d.str("rpcs"); s.rpcHash = d.str("rpch"); s.rpcLan = d.num("rpcl") != 0; s.apiKey = d.str("apik"); s.streamLan = d.num("strl") != 0;
        s.stallWatchdog = d.num("wdog", 1) != 0; s.resumeSaveSecs = (int)std::min<int64_t>(600, std::max<int64_t>(10, d.num("rsave", 30))); s.moveOnComplete = d.num("moc") != 0; s.moveOnCompleteDir = FromUtf8(d.str("mocd")); s.seedTimeLimitMin = (int)std::max<int64_t>(0, d.num("stl"));
        s.bwSchedEnabled = d.num("bws") != 0; s.bwSchedFrom = (int)std::min<int64_t>(1439, std::max<int64_t>(0, d.num("bwf"))); s.bwSchedTo = (int)std::min<int64_t>(1439, std::max<int64_t>(0, d.num("bwt"))); s.bwSchedDays = (int)(d.num("bwd", 127) & 127); s.bwSchedDl = (int)std::max<int64_t>(0, d.num("bwdl")); s.bwSchedUl = (int)std::max<int64_t>(0, d.num("bwul"));
        { const BVal* xd = d.get("x"); if (xd && xd->t == BVal::DICT) for (auto& kv : xd->d) if (kv.second.t == BVal::STR) s.x[kv.first] = kv.second.s; }
    }
    if (s.encryption < 0 || s.encryption > 2) s.encryption = 1;
    // one-time migration: a file that still holds the old factory values (200 / 8) was never customised -> use the new defaults; anything else is the user's choice and is kept
    if (!s.x.count("connDefaultsV2")) { if (s.maxPeersPerTorrent == 200 && s.uploadSlots == 8) { s.maxPeersPerTorrent = kDefPeers; s.uploadSlots = kDefSlots; } s.XSet("connDefaultsV2", 1); g_settingsDirty = true; }
    // Downloads: the real Windows Downloads known folder (follows OneDrive / moved-folder redirection)
    std::wstring dl;
#ifdef _WIN32
    { PWSTR kp = nullptr; if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &kp)) && kp) dl = kp; if (kp) CoTaskMemFree(kp); }
#endif
    if (dl.empty()) { wchar_t buf[MAX_PATH]; DWORD n = GetEnvironmentVariableW(L"USERPROFILE", buf, MAX_PATH); dl = (n ? std::wstring(buf) : std::wstring(L"C:")) + L"\\Downloads"; }
    wchar_t up[MAX_PATH] = {}; DWORD un = GetEnvironmentVariableW(L"USERPROFILE", up, MAX_PATH);
    std::wstring oldDefault = un ? std::wstring(up) + L"\\Downloads" : L"";
    if (s.downloadDir.empty() || GetFileAttributesW(s.downloadDir.c_str()) == INVALID_FILE_ATTRIBUTES || (!oldDefault.empty() && _wcsicmp(s.downloadDir.c_str(), oldDefault.c_str()) == 0))
        s.downloadDir = dl;
    if (s.port <= 0 || s.port > 65535) s.port = 40000 + (Rand32() % 20000);
    if (s.maxPeersPerTorrent < 5) s.maxPeersPerTorrent = 5;
    if (s.uploadSlots < 1) s.uploadSlots = 1;
    if (s.maxPeersGlobal > 2000) s.maxPeersGlobal = 2000; if (s.maxPeersGlobal < 20) s.maxPeersGlobal = 20;
}

static bool AltActive();
bool eng::AltSpeedActive() { Lock l; return AltActive(); }
static bool AltActive() {
    if (g_set.altSpeed) return true;
    if (!g_set.schedEnabled) return false;
    SYSTEMTIME st; GetLocalTime(&st);
    if (!(g_set.schedDays & (1 << st.wDayOfWeek))) return false;
    int h = st.wHour, a = g_set.schedFrom, b = g_set.schedTo;
    return a <= b ? (h >= a && h < b) : (h >= a || h < b);
}
static int CurDlLimit() { return BwSchedApply(true, AltActive() ? g_set.altDlLimit : g_set.dlLimit); }
static int CurUlLimit() { return BwSchedApply(false, AltActive() ? g_set.altUlLimit : g_set.ulLimit); }

// ============================================================== metainfo
static int64_t g_partBytes = 0; // bytes held in PartPiece buffers across all torrents
static int64_t PieceSize(Torrent* t, int p) { if (t->v2 && p >= 0 && p < (int)t->psz.size()) return t->psz[p]; if (p == t->numPieces - 1) { int64_t r = t->total - (int64_t)p * t->pieceLen; return r; } return t->pieceLen; }

static void NewPart(Torrent* t, int idx) {
    PartPiece& pp = t->parts[idx]; int64_t sz = PieceSize(t, idx);
    pp.nblocks = (int)((sz + BLOCK - 1) / BLOCK); pp.buf.assign((size_t)sz, 0); pp.st.assign(pp.nblocks, 0); pp.reqCnt.assign(pp.nblocks, 0);
    pp.flushed.assign(pp.nblocks, 0); pp.open = pp.nblocks; pp.recv = 0; pp.last = NowMs(); g_partBytes += sz;
}
static void ErasePart(Torrent* t, std::map<int, PartPiece>::iterator it) { g_partBytes -= (int64_t)it->second.buf.size(); t->parts.erase(it); }
static void ErasePart(Torrent* t, int idx) { auto it = t->parts.find(idx); if (it != t->parts.end()) ErasePart(t, it); }
static void ClearParts(Torrent* t) { for (auto& kv : t->parts) g_partBytes -= (int64_t)kv.second.buf.size(); t->parts.clear(); }

static void RecountMissing(Torrent* t) { int n = 0; for (int i = 0; i < t->numPieces; i++) if (t->pprio[i] && !t->have[i]) n++; t->wantedMissing = n; }
static void RecountInteresting(Torrent* t, Peer* p) {
    int n = 0; if (t->hasMeta && (int)p->bits.size() == t->numPieces) for (int i = 0; i < t->numPieces; i++) if (p->bits[i] && t->pprio[i] && !t->have[i]) n++;
    p->interesting = n;
}
static void ComputePiecePrio(Torrent* t) {
    t->pprio.assign(t->numPieces, 0);
    for (auto& f : t->files) {
        if (f.prio <= 0 || f.pad || f.len == 0) continue;
        int a = (int)(f.off / t->pieceLen), b = (int)((f.off + f.len - 1) / t->pieceLen);
        for (int p = a; p <= b && p < t->numPieces; p++) if (t->pprio[p] < f.prio) t->pprio[p] = (uint8_t)f.prio;
    }
    if ((int)t->have.size() == t->numPieces) RecountMissing(t);
    for (auto p : t->peers) RecountInteresting(t, p);
    t->pickDirty = true; t->pickBuilt = 0;
    t->dirty = true;
}

static std::wstring CleanStr(const BVal& info, const char* key) {
    std::string k8 = std::string(key) + ".utf-8";
    bytes v = info.str(k8.c_str()); if (v.empty()) v = info.str(key); return FromUtf8(v);
}

static const int64_t MAXTOTAL = 1LL << 50; // 1 PiB: keeps every offset far from overflow
static bool SetupFromInfo(Torrent* t, const bytes& infoRaw, std::wstring& err) {
    BVal info; if (!BDecode(infoRaw, info) || info.t != BVal::DICT) { err = L"Invalid info dictionary"; return false; }
    int64_t pl = info.num("piece length"); bytes pieces = info.str("pieces");
    bool pure2 = info.num("meta version") == 2 && pieces.empty() && info.get("file tree");
    if (pl <= 0 || pl > 256LL * 1024 * 1024 || (!pure2 && (pieces.empty() || pieces.size() % 20))) { err = L"Invalid piece data"; return false; }
    std::wstring name = SanitizeComponent(CleanStr(info, "name"));
    std::vector<FileEnt> files; int64_t off = 0;
    const BVal* fl = info.get("files");
    if (pure2) {
        t->v2 = true; bool multi2 = false; if (!V2Setup(t, info, pl, files, off, multi2, err)) return false; t->multi = multi2;
        if (!multi2 && !files.empty()) files[0].path = name.empty() ? files[0].path : files[0].path; // single file keeps its tree name
    } else
    if (fl && fl->t == BVal::LIST) {
        for (auto& f : fl->l) {
            const BVal* pathL = f.get("path.utf-8"); if (!pathL || pathL->t != BVal::LIST) pathL = f.get("path");
            if (!pathL || pathL->t != BVal::LIST) { err = L"Bad file entry"; return false; }
            FileEnt fe; fe.len = f.num("length"); if (fe.len < 0 || fe.len > (1LL << 50)) { err = L"Bad file length"; return false; }
            for (auto& comp : pathL->l) { if (comp.t != BVal::STR || comp.s.empty()) continue; if (!fe.path.empty()) fe.path += L'\\'; fe.path += SanitizeComponent(FromUtf8(comp.s)); }
            if (fe.path.empty()) fe.path = L"_";
            bytes attr = f.str("attr"); fe.pad = attr.find('p') != bytes::npos || fe.path.find(L".____padding_file") != std::wstring::npos;
            fe.off = off; off += fe.len; files.push_back(fe); if (off > MAXTOTAL) { err = L"Bad file length"; return false; }
        }
        t->multi = true;
    } else {
        FileEnt fe; fe.len = info.num("length"); fe.path = name; fe.off = 0; off = fe.len; files.push_back(fe); t->multi = false;
    }
    if (off <= 0) { err = L"Torrent has no data"; return false; } if (off > MAXTOTAL) { err = L"Bad file length"; return false; }
    int np = pure2 ? (int)((off + pl - 1) / pl) : (int)(pieces.size() / 20);
    if (!pure2 && (off + pl - 1) / pl != np) { err = L"Piece count mismatch"; return false; }
    // keep existing priorities if the caller set them before metadata arrived
    std::vector<int> oldPrio; for (auto& f : t->files) oldPrio.push_back(f.prio);
    t->infoRaw = infoRaw; t->name = name; t->pieceLen = pl; t->total = off; t->numPieces = np; t->hashes = pure2 ? bytes() : pieces; t->files = files;
    for (size_t i = 0; i < t->files.size() && i < oldPrio.size(); i++) t->files[i].prio = oldPrio[i];
    t->isPrivate = info.num("private") == 1;
    if (!pure2) { t->hyb.clear(); if (info.num("meta version") == 2 && info.get("file tree")) { uint8_t h[32]; Sha256Bin(infoRaw.data(), infoRaw.size(), h); t->hyb.assign((char*)h, 32); } } // hybrid: computed from the data itself, never trusted from a magnet
    t->have.assign(np, false); t->haveCnt = 0; t->avail.assign(np, 0); ClearParts(t); t->writing.assign(np, 0); t->writingCnt = 0; t->storage.reset();
    t->pickDirty = true; t->pickBuilt = 0; t->privKnown = true;
    ComputePiecePrio(t);
    t->hasMeta = true;
    // apply bitfields that arrived before metadata
    for (auto p : t->peers) {
        p->bits.assign(np, false); p->haveCnt = 0;
        if (p->haveAll) { p->bits.assign(np, true); p->haveCnt = np; }
        else if (!p->pendingBitfield.empty()) {
            for (int i = 0; i < np && i / 8 < (int)p->pendingBitfield.size(); i++)
                if ((uint8_t)p->pendingBitfield[i / 8] & (0x80 >> (i % 8))) { p->bits[i] = true; p->haveCnt++; }
        }
        if (!p->dead) for (int i = 0; i < np; i++) if (p->bits[i]) t->avail[i]++;
        p->seed = p->haveCnt == np; RecountInteresting(t, p);
    }
    RecountMissing(t);
    return true;
}

static void TryHolepunch(Torrent* t, const Addr& target);
static void ConnectPeer(Torrent* t, const Addr& a, bool encrypt, bool viaUtp);
static void AddTrackerUrl(Torrent* t, const std::string& u) {
    std::string url = u; while (!url.empty() && (url.back() == ' ' || url.back() == '\r' || url.back() == '\n')) url.pop_back();
    while (!url.empty() && url[0] == ' ') url.erase(0, 1);
    if (url.compare(0, 7, "http://") && url.compare(0, 8, "https://") && url.compare(0, 6, "udp://") && !IsWsUrl(url)) return;
    for (auto& tr : t->trackers) if (tr.url == url) return;
    Tracker tr; tr.url = url; tr.ws = IsWsUrl(url); t->trackers.push_back(tr);
}

// ============================================================== storage
static std::wstring FilePath(Torrent* t, int i) {
    std::wstring base = t->saveDir; if (!base.empty() && base.back() != L'\\') base += L'\\';
    if (t->multi) base += t->name + L"\\";
    return LongPath(base + t->files[i].path);
}
static std::wstring RootPath(Torrent* t) {
    std::wstring base = t->saveDir; if (!base.empty() && base.back() != L'\\') base += L'\\';
    return base + (t->multi ? t->name : (t->files.empty() ? t->name : t->files[0].path));
}
static std::shared_ptr<Storage> GetStorage(Torrent* t);
std::shared_ptr<Storage> CoreStorage(Torrent* t) { return GetStorage(t); }
static std::shared_ptr<Storage> GetStorage(Torrent* t) {
    if (!t->storage) {
        auto st = std::make_shared<Storage>();
        for (size_t i = 0; i < t->files.size(); i++) { StorageFile f; f.path = FilePath(t, (int)i); f.len = t->files[i].len; f.off = t->files[i].off; f.pad = t->files[i].pad; st->files.push_back(f); }
        t->storage = st;
    }
    return t->storage;
}
// synchronous I/O on the engine thread (uploads, partial-piece reload)
static bool DiskIO(Torrent* t, std::map<int, HANDLE>& fh, int64_t off, char* buf, int64_t len, bool write) { return StorageIO(*GetStorage(t), fh, off, buf, len, write); }
static void DiskClose(Torrent* t) { if (t->diskCloseSent) return; t->diskCloseSent = true; t->diskPending++; DiskPost(t->id, DJ_CLOSE, nullptr, -1, 0, std::vector<uint8_t>(), bytes()); }

static void UpdateFileProgressCache(Torrent*) {}

// file done bytes (computed on demand for UI)
static int64_t FileDone(Torrent* t, const FileEnt& f) {
    if (!t->hasMeta || f.len == 0) return 0;
    int a = (int)(f.off / t->pieceLen), b = (int)((f.off + f.len - 1) / t->pieceLen); int64_t d = 0;
    for (int p = a; p <= b; p++) if (t->have[p]) {
        int64_t ps = (int64_t)p * t->pieceLen, pe = ps + PieceSize(t, p);
        d += std::min(pe, f.off + f.len) - std::max(ps, f.off);
    }
    return d;
}

static void MarkOfTheWeb(Torrent* t) {
    if (!g_set.motw) return;
    const char* z = "[ZoneTransfer]\r\nZoneId=3\r\n";
    for (size_t i = 0; i < t->files.size(); i++) {
        if (t->files[i].pad || t->files[i].prio <= 0) continue;
        std::wstring ads = FilePath(t, (int)i) + L":Zone.Identifier";
        HANDLE h = CreateFileW(ads.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(h, z, (DWORD)strlen(z), &w, nullptr); CloseHandle(h); }
    }
}

// ============================================================== resume data
static std::wstring ResumeBase(Torrent* t) { return g_dataDir + L"\\torrents\\" + FromUtf8(ToHex(t->ih)); }
// verified bytes of the whole torrent, from the piece bitfield (does not depend on the transfer counters)
static int64_t CompletedBytes(Torrent* t) { if (!t->hasMeta) return 0; int64_t n = 0; for (int i = 0; i < t->numPieces; i++) if (t->have[i]) n += PieceSize(t, i); return n; }
// a torrent that is complete on disk but has a zero transfer counter (data that was already there, or a counter lost with a killed process) must not show 0 B downloaded
static void FloorDownloaded(Torrent* t) { if (t->hasMeta && t->downloaded <= 0 && t->haveCnt > 0) t->downloaded = CompletedBytes(t); }
// queue not-yet-flushed received blocks of partial pieces for writing, so they survive a restart
static void FlushPartials(Torrent* t) {
    if (!t->hasMeta) return;
    for (auto& kv : t->parts) {
        PartPiece& pp = kv.second; int b = 0;
        while (b < pp.nblocks) {
            if (pp.st[b] != 2 || pp.flushed[b]) { b++; continue; }
            int e = b; while (e < pp.nblocks && pp.st[e] == 2 && !pp.flushed[e]) e++;
            size_t from = (size_t)b * BLOCK, to = std::min<size_t>((size_t)e * BLOCK, pp.buf.size());
            std::vector<uint8_t> data(pp.buf.begin() + from, pp.buf.begin() + to);
            for (int k = b; k < e; k++) pp.flushed[k] = 1;
            t->diskPending++; t->diskCloseSent = false;
            DiskPost(t->id, DJ_BLOCKS, GetStorage(t), kv.first, (int64_t)kv.first * t->pieceLen + (int64_t)from, std::move(data), bytes());
            b = e;
        }
    }
}
static void SavePeerCache(Torrent* t);
static bool IsTrackerDefault(Torrent* t, const std::string& url) { for (auto& tr : t->trackers) if (tr.url == url) return tr.isDefault; return false; }
static void SaveResume(Torrent* t) {
    FlushPartials(t);
    BVal d = BVal::Dict();
    d["ih"] = BVal::Str(t->ih); if (!t->ih2.empty()) d["ih2"] = BVal::Str(t->ih2); if (!t->hyb.empty()) d["hy2"] = BVal::Str(t->hyb); d["save"] = BVal::Str(ToUtf8(t->saveDir)); d["name"] = BVal::Str(ToUtf8(t->name));
    d["paused"] = BVal::Int(t->userPaused); d["dl"] = BVal::Int(t->downloaded); d["ul"] = BVal::Int(t->uploaded);
    d["added"] = BVal::Int(t->addedTime); d["completed"] = BVal::Int(t->completedTime); d["active"] = BVal::Int(t->activeSecs);
    d["seq"] = BVal::Int(t->sequential); d["ss"] = BVal::Int(t->superSeed); d["force"] = BVal::Int(t->forceStart); d["cat"] = BVal::Str(ToUtf8(t->category));
    d["dll"] = BVal::Int(t->dlLimit); d["ull"] = BVal::Int(t->ulLimit); d["q"] = BVal::Int(t->queuePos); d["fin"] = BVal::Int(t->finishedStop);
    d["src"] = BVal::Str(ToUtf8(t->source)); d["after"] = BVal::Int(t->startAfter); d["dn"] = BVal::Str(t->magnetDn); d["comment"] = BVal::Str(ToUtf8(t->comment)); d["by"] = BVal::Str(ToUtf8(t->createdBy));
    BVal tl = BVal::List(); for (auto& tr : t->trackers) if (!tr.isDefault) tl.l.push_back(BVal::Str(tr.url)); d["trackers"] = tl;
    BVal wl = BVal::List(); for (auto& w : t->webSeeds) wl.l.push_back(BVal::Str(w.url)); d["ws"] = wl;
    BVal pr = BVal::List(); for (auto& f : t->files) pr.l.push_back(BVal::Int(f.prio)); d["prio"] = pr;
    d["v"] = BVal::Int(2); d["sv"] = BVal::Int(UnixNow()); d["ss"] = BVal::Int(t->seedSecs); // v2: save time (files modified long after it are suspect), seeding seconds
    if (t->hasMeta) {
        d["np"] = BVal::Int(t->numPieces); d["tot"] = BVal::Int(t->total); d["done"] = BVal::Int(CompletedBytes(t)); // piece count / size / verified bytes: sanity checks on load
        if (t->files.size() <= 512) { BVal fs = BVal::List(); for (size_t i = 0; i < t->files.size(); i++) { int64_t sz = -1; if (!t->files[i].pad) { WIN32_FILE_ATTRIBUTE_DATA fa; if (GetFileAttributesExW(FilePath(t, (int)i).c_str(), GetFileExInfoStandard, &fa)) sz = ((int64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow; } fs.l.push_back(BVal::Int(sz)); } d["fsz"] = fs; } // on-disk size of each file at save time
        bytes bf((t->numPieces + 7) / 8, 0);
        for (int i = 0; i < t->numPieces; i++) if (t->have[i]) bf[i / 8] |= (char)(0x80 >> (i % 8));
        d["have"] = BVal::Str(bf);
        // remember peers that worked, for a quick restart
        BVal pl = BVal::Str(""); int n = 0;
        BVal pl6 = BVal::Str("");
        for (auto p : t->peers) if (p->handshook && !p->incoming && n < 100) { (p->addr.is6 ? pl6 : pl).s += p->addr.compact(); n++; }
        for (auto& kv : t->cands) if (kv.second.worked && n < 150) { bool dup = false; for (auto p : t->peers) if (p->addr == kv.first) dup = true; if (!dup) { (kv.first.is6 ? pl6 : pl).s += kv.first.compact(); n++; } }
        d["peers"] = pl; d["peers6"] = pl6;
        // partial pieces: index + bitmap of blocks already flushed to disk
        BVal parts = BVal::List();
        for (auto& kv : t->parts) {
            const PartPiece& pp = kv.second; bytes bm((pp.nblocks + 7) / 8, 0); bool any = false;
            for (int b = 0; b < pp.nblocks; b++) if (pp.st[b] == 2 && pp.flushed[b]) { bm[b / 8] |= (char)(0x80 >> (b % 8)); any = true; }
            if (any) { bytes e; PutU32(e, kv.first); parts.l.push_back(BVal::Str(e + bm)); }
        }
        for (auto& kv : t->resumeParts) if (!t->parts.count(kv.first)) { bytes e; PutU32(e, kv.first); parts.l.push_back(BVal::Str(e + bytes(kv.second.begin(), kv.second.end()))); }
        d["parts"] = parts;
    }
    { // keep the previous good resume file as .bak (at most every 5 min) so a damaged file never loses the torrent
        static std::map<int, u64> lastBak; u64 nb = NowMs(); u64& lb = lastBak[t->id];
        if (nb - lb > 300000) { lb = nb; bytes old, chk; BVal cd; std::wstring rp = ResumeBase(t) + L".resume"; if (ReadWholeFile(rp, old) && BDecode(old, cd) && cd.t == BVal::DICT) WriteWholeFileAtomic(rp + L".bak", old); }
    }
    WriteWholeFileAtomic(ResumeBase(t) + L".resume", BEncode(d)); // temp file + flush + rename: never a half-written file
    SavePeerCache(t);
    t->lastSave = NowMs();
}
// Peer cache (WP8): every address that completed a handshake (any source: tracker / DHT / PEX / LSD / manual, plus listen ports of incoming peers), up to 400 per info-hash,
// with the transport and encryption mode that worked, how many bytes it gave us and when. Entries older than 14 days or with 5 failed sessions in a row are dropped.
// Binary entry: addr (6 or 18 bytes) | lastGood u32 | rx u32 (KiB) | flags u8 (bit0 plaintext, bit1 uTP next, bit2 tcpOk, bit3 utpOk, bit4 worked) | source u8 | cfails u8
static const int PEER_CACHE_MAX = 400, PEER_CACHE_DAYS = 14, PEER_CACHE_MAXFAILS = 5;
static void SavePeerCache(Torrent* t) {
    std::vector<std::pair<int64_t, std::map<Addr, Candidate>::iterator>> v; int64_t now = UnixNow();
    for (auto it = t->cands.begin(); it != t->cands.end(); ++it) { const Candidate& c = it->second; if (!c.worked && !c.lastGood) continue; if (c.banned || c.cfails >= PEER_CACHE_MAXFAILS) continue; if (c.lastGood && now - c.lastGood > (int64_t)PEER_CACHE_DAYS * 86400) continue; v.push_back({ c.lastGood ? c.lastGood : now, it }); }
    std::sort(v.begin(), v.end(), [](const std::pair<int64_t, std::map<Addr, Candidate>::iterator>& a, const std::pair<int64_t, std::map<Addr, Candidate>::iterator>& b) { return a.first > b.first; });
    if ((int)v.size() > PEER_CACHE_MAX) v.resize(PEER_CACHE_MAX);
    bytes p4, p6;
    for (auto& e : v) {
        const Addr& a = e.second->first; Candidate& c = e.second->second; uint64_t rx = c.rx; for (auto q : t->peers) if (q->addr == a && !q->dead && q->handshook) rx += (uint64_t)std::max<int64_t>(0, q->dlTotal);
        bytes r = a.compact(); PutU32(r, (uint32_t)e.first); PutU32(r, (uint32_t)std::min<uint64_t>(rx / 1024, 0xFFFFFFFFull));
        r += (char)((c.mode == 1 ? 1 : 0) | (c.utp ? 2 : 0) | (c.tcpOk ? 4 : 0) | (c.utpOk ? 8 : 0) | (c.worked ? 16 : 0)); r += (char)c.source; r += (char)c.cfails;
        (a.is6 ? p6 : p4) += r;
    }
    BVal d = BVal::Dict(); d["v"] = BVal::Int(1); d["p4"] = BVal::Str(p4); d["p6"] = BVal::Str(p6);
    if (!v.empty() || GetFileAttributesW((ResumeBase(t) + L".peers").c_str()) != INVALID_FILE_ATTRIBUTES) WriteWholeFileAtomic(ResumeBase(t) + L".peers", BEncode(d));
}
static void LoadPeerCache(Torrent* t) {
    bytes raw; BVal d; if (!ReadWholeFile(ResumeBase(t) + L".peers", raw) || !BDecode(raw, d) || d.t != BVal::DICT) return;
    int64_t now = UnixNow();
    for (int fam = 0; fam < 2; fam++) {
        bytes b = d.str(fam ? "p6" : "p4"); size_t al = fam ? 18 : 6, el = al + 11;
        for (size_t i = 0; i + el <= b.size() && t->cands.size() <= 3000; i += el) {
            Addr a = fam ? Addr::Compact6(b.data() + i) : Addr::Compact(b.data() + i); if (!a.valid() || IpBlocked(a)) continue;
            int64_t lg = RdU32(b.data() + i + al); uint32_t rxk = RdU32(b.data() + i + al + 4); uint8_t fl = (uint8_t)b[i + al + 8], src = (uint8_t)b[i + al + 9], cf = (uint8_t)b[i + al + 10];
            if (lg && now - lg > (int64_t)PEER_CACHE_DAYS * 86400) continue; if (cf >= PEER_CACHE_MAXFAILS) continue;
            Candidate c; c.source = 0; (void)src; c.mode = (fl & 1) ? 1 : 0; c.utp = (fl & 2) != 0; c.tcpOk = (fl & 4) != 0; c.utpOk = (fl & 8) != 0; c.worked = (fl & 16) != 0; c.lastGood = lg; c.rx = rxk > 4194303 ? 0xFFFFFFFFu : rxk * 1024; c.cfails = cf;
            auto ex = t->cands.find(a); if (ex == t->cands.end()) { t->cands[a] = c; t->srcPeers[0]++; } else { c.source = ex->second.source; ex->second = c; }
        }
    }
}
static void SaveMeta(Torrent* t) {
    if (!t->hasMeta) return;
    WriteWholeFileAtomic(ResumeBase(t) + L".meta", t->infoRaw);
    if (t->v2 && !t->layers.empty()) WriteWholeFileAtomic(ResumeBase(t) + L".layers", V2SaveLayers(t));
}

// ============================================================== checking (hash verification)
static DWORD WINAPI CheckThread(LPVOID arg) {
    Torrent* t = (Torrent*)arg; std::map<int, HANDLE> fh;
    int np; int64_t pl; std::shared_ptr<Storage> st;
    { Lock l; np = t->numPieces; pl = t->pieceLen; st = GetStorage(t); }
    std::vector<char> buf((size_t)pl);
    std::vector<bool> result(np, false);
    for (int p = 0; p < np && !t->checkCancel && g_running; p++) {
        int64_t sz; bytes expect; bool skip = false;
        { Lock l; sz = PieceSize(t, p); expect = t->v2 ? V2HashSpec(t, p) : t->hashes.substr((size_t)p * 20, 20); }
        // skip pieces that lie entirely in files that do not exist (fast for fresh downloads)
        {
            int64_t s = (int64_t)p * pl, e = s + sz; bool anyExists = false;
            for (size_t i = 0; i < st->files.size(); i++) {
                const StorageFile& f = st->files[i]; if (f.off + f.len <= s || f.off >= e || f.pad) continue;
                if (GetFileAttributesW(f.path.c_str()) != INVALID_FILE_ATTRIBUTES) { anyExists = true; break; }
            }
            skip = !anyExists;
        }
        if (!skip && !expect.empty() && StorageIO(*st, fh, (int64_t)p * pl, buf.data(), sz, false) && (expect.size() == 36 ? V2Check((const uint8_t*)buf.data(), (size_t)sz, expect) : Sha1Of(buf.data(), (size_t)sz) == expect)) result[p] = true;
        t->checkProgress = (p + 1) / (double)np;
    }
    CloseFiles(fh);
    Lock l;
    if (!t->checkCancel) {
        t->have = result; t->haveCnt = 0; for (bool b : result) if (b) t->haveCnt++;
        ClearParts(t); t->resumeParts.clear(); RecountMissing(t); t->pickDirty = true; t->pickBuilt = 0;
        t->state = TS_PAUSED; // UpdateState picks the right one next tick
        FloorDownloaded(t); t->dirty = true; SaveResume(t);
    }
    CloseHandle(t->checkThread); t->checkThread = nullptr;
    return 0;
}
static void StartCheck(Torrent* t) {
    if (t->checkThread || !t->hasMeta) return;
    t->state = TS_CHECKING; t->checkProgress = 0; t->checkCancel = false;
    t->checkThread = CreateThread(nullptr, 0, CheckThread, t, 0, nullptr);
}
void V2LayersChanged(Torrent* t) {
    SaveMeta(t); t->dirty = true; t->pickDirty = true;
    if (!t->hasMeta || t->haveCnt) return;
    bool any = false; for (size_t i = 0; i < t->files.size() && !any; i++) if (!t->files[i].pad && t->files[i].len > 0 && GetFileAttributesW(FilePath(t, (int)i).c_str()) != INVALID_FILE_ATTRIBUTES) any = true;
    if (any) StartCheck(t);
}

// ============================================================== peer messages
static void SendRaw(Peer* p, const bytes& b) { p->outbuf += b; }
static void SendMsg(Peer* p, uint8_t id, const bytes& payload = bytes()) { PutU32(p->outbuf, (uint32_t)payload.size() + 1); p->outbuf += (char)id; p->outbuf += payload; }
static void SendExt(Peer* p, int extId, const bytes& payload) { bytes b; b += (char)extId; b += payload; SendMsg(p, 20, b); }

bytes MakeHandshake(const bytes& ih) {
    bytes b = "\x13" "BitTorrent protocol";
    char res[8] = {0, 0, 0, 0, 0, 0x10, 0, 0x05}; // extension protocol, fast extension (0x04), DHT (0x01)
    b.append(res, 8); b += ih; b += g_peerId; return b;
}
static void SendHandshake(Peer* p) { SendRaw(p, MakeHandshake(PeerIh(p))); p->sentHs = true; }
static void SendExtHandshake(Peer* p) {
    BVal d = BVal::Dict(); BVal m = BVal::Dict();
    m["ut_metadata"] = BVal::Int(1); if (g_set.pex && !p->t->isPrivate) m["ut_pex"] = BVal::Int(2);
    m["lt_donthave"] = BVal::Int(3); if (!p->t->isPrivate) m["lt_tex"] = BVal::Int(4); if (g_set.utp && !p->t->isPrivate) m["ut_holepunch"] = BVal::Int(5);
    d["m"] = m; d["v"] = BVal::Str(APP_NAME_A " " APP_VERSION_A); d["p"] = BVal::Int(ExtPort()); d["reqq"] = BVal::Int(500);
    if (p->t->hasMeta) d["metadata_size"] = BVal::Int((int64_t)p->t->infoRaw.size());
    SendExt(p, 0, BEncode(d));
}
// ---- super seeding (BEP 16). We hold the only full copy: every peer is told that we have nothing, then offered different pieces, and gets the next one
// once its piece shows up at somebody else. One upload of each piece is close to enough to put a full copy into the swarm.
static bool SuperOn(Torrent* t) { // another full copy was seen in the last ten minutes: no need any more
    return t->superSeed && t->hasMeta && t->numPieces > 1 && t->haveCnt == t->numPieces && t->state == TS_SEEDING && !(t->fullSeenAt && NowMs() - t->fullSeenAt < 600000);
}
static void SuperOffer(Peer* p, int slot) { // the piece the swarm needs most and this peer has not got
    Torrent* t = p->t; int best = -1; int64_t bs = 0; int n = t->numPieces, off = (int)(Rand32() % (uint32_t)n);
    if ((int)t->ssGiven.size() != n) t->ssGiven.assign(n, 0);
    if ((int)p->ssShown.size() != n) p->ssShown.assign(n, false);
    for (int k = 0; k < n; k++) { int i = (off + k) % n; if (p->ssShown[i] || ((int)p->bits.size() == n && p->bits[i])) continue; int64_t s = (int64_t)t->avail[i] * 4 + t->ssGiven[i]; if (best < 0 || s < bs) { best = i; bs = s; if (!s) break; } }
    p->ssPiece[slot] = best; p->ssOwn[slot] = 0; if (best < 0) return;
    p->ssShown[best] = true; if (t->ssGiven[best] < 65535) t->ssGiven[best]++;
    bytes b; PutU32(b, best); SendMsg(p, 4, b);
}
static void SuperCheck(Peer* p) {
    Torrent* t = p->t; u64 now = NowMs();
    for (int k = 0; k < 2 && !p->dead; k++) {
        int i = p->ssPiece[k]; if (i < 0) { SuperOffer(p, k); continue; }
        bool own = (int)p->bits.size() == t->numPieces && p->bits[i];
        if (t->avail[i] - (own ? 1 : 0) > 0) { SuperOffer(p, k); continue; } // somebody else has it now
        if (!own) continue;
        if (!p->ssOwn[k]) p->ssOwn[k] = now;
        bool taker = false; for (auto q : t->peers) if (q != p && q->handshook && !q->dead && !((int)q->bits.size() == t->numPieces && q->bits[i])) { taker = true; break; }
        if (!taker || now - p->ssOwn[k] > 20000) SuperOffer(p, k); // nobody to pass it on to, or it does not: do not make it wait for ever
    }
}
static void SuperTick(Torrent* t) {
    bool on = SuperOn(t);
    for (auto p : t->peers) {
        if (!p->ss || !p->handshook || p->dead) continue;
        if (on) { SuperCheck(p); continue; }
        if (!t->hasMeta) continue;
        bytes b; for (int i = 0; i < t->numPieces; i++) if (t->have[i] && !((int)p->ssShown.size() == t->numPieces && p->ssShown[i]) && !((int)p->bits.size() == t->numPieces && p->bits[i])) { b.clear(); PutU32(b, i); SendMsg(p, 4, b); } // back to normal: say what we really have
        p->ss = false;
    }
}
static void SuperOnHave(Torrent* t, int idx) { for (auto p : t->peers) if (p->ss && !p->dead && (p->ssPiece[0] == idx || p->ssPiece[1] == idx) && SuperOn(t)) SuperCheck(p); }

static void SendBitfield(Peer* p) {
    Torrent* t = p->t;
    if (SuperOn(t)) { p->ss = true; p->ssShown.assign(t->numPieces, false); p->ssPiece[0] = p->ssPiece[1] = -1; if (p->fastExt) SendMsg(p, 15); return; }
    if (p->fastExt) { // BEP 6: have_all / have_none replace the bitfield
        if (!t->hasMeta || t->haveCnt == 0) { SendMsg(p, 15); return; }
        if (t->haveCnt == t->numPieces) { SendMsg(p, 14); return; }
    }
    if (!t->hasMeta || t->haveCnt == 0) return;
    bytes bf((t->numPieces + 7) / 8, 0);
    for (int i = 0; i < t->numPieces; i++) if (t->have[i]) bf[i / 8] |= (char)(0x80 >> (i % 8));
    SendMsg(p, 5, bf);
}
// BEP 6 canonical allowed-fast set for a peer
static std::vector<int> AllowedFastSet(Torrent* t, uint32_t ip, int k) {
    std::vector<int> a; if (!t->hasMeta || t->numPieces <= 0) return a;
    k = std::min(k, t->numPieces);
    bytes x; PutU32(x, ip & 0xFFFFFF00u); x += t->ih;
    while ((int)a.size() < k) {
        x = Sha1Of(x.data(), x.size());
        for (int i = 0; i < 5 && (int)a.size() < k; i++) {
            int idx = (int)(RdU32(x.data() + 4 * i) % (uint32_t)t->numPieces);
            if (std::find(a.begin(), a.end(), idx) == a.end()) a.push_back(idx);
        }
    }
    return a;
}
static void SendReject(Peer* p, const Req& r) { bytes b; PutU32(b, r.piece); PutU32(b, r.begin); PutU32(b, r.len); SendMsg(p, 16, b); }
// drop their queued requests (we choke them / they lost interest); fast peers get explicit rejects
static void RejectQueued(Peer* p, bool keepAllowedFast) {
    std::deque<Req> keep;
    for (auto& r : p->theirs) {
        if (keepAllowedFast && p->allowedFastOut.count(r.piece)) { keep.push_back(r); continue; }
        if (p->fastExt) SendReject(p, r);
    }
    p->theirs.swap(keep);
}
static void Unrequest(Torrent* t, const Req& r) {
    auto it = t->parts.find(r.piece); if (it == t->parts.end()) return;
    int b = r.begin / BLOCK; if (b < 0 || b >= it->second.nblocks) return;
    if (it->second.st[b] == 1) { if (it->second.reqCnt[b] > 0) it->second.reqCnt[b]--; if (it->second.reqCnt[b] == 0) { it->second.st[b] = 0; it->second.open++; } }
}
static void ClearRequests(Peer* p) { if (p->t) for (auto& r : p->out) Unrequest(p->t, r); p->out.clear(); }

static void SetInterested(Peer* p, bool on) {
    if (p->amInterested == on) return; p->amInterested = on; SendMsg(p, on ? 2 : 3);
}
static bool PeerHasWanted(Torrent* t, Peer* p) { return t->hasMeta && p->interesting > 0; }
static bool IsComplete(Torrent* t) { return t->hasMeta && t->wantedMissing == 0; }

#ifndef _WIN32
#define DBG(...) do { if (getenv("TDEBUG")) { fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)
#else
#define DBG(...) do {} while (0)
#endif
static void KillPeer(Peer* p, bool fail = false) {
    if (p->dead) return; p->dead = true; DBG("kill %s fail=%d hs=%d err=%d", ToUtf8(p->addr.str()).c_str(), fail, p->handshook, errno);
    if (!p->incoming && p->t && !p->handshook && (fail || p->failReason >= 0 || (!p->gotHs && !p->connecting))) { // connection failure statistics for torrents.diagnose
        int r = p->failReason; if (r < 0) r = p->connecting ? CF_TIMEOUT : (p->mseTried && !p->gotHs ? CF_ENC : (!p->gotHs ? CF_CLOSED : CF_BADHS));
        if (p->utp && (r == CF_TIMEOUT || r == CF_CLOSED)) r = CF_UTP;
        p->t->cf[r]++; (p->utp ? g_diag.failUtp : g_diag.failTcp)[r]++; // WP0: the same reasons split by transport
    }
    if (!p->incoming) RepConnect(p->addr, p->handshook);
    if (p->dlTotal || p->ulTotal) RepData(p->addr, p->dlTotal, p->ulTotal);
    if (p->t) {
        Torrent* t = p->t; ClearRequests(p);
        if (t->hasMeta) { for (int i = 0; i < t->numPieces && i < (int)p->bits.size(); i++) if (p->bits[i] && t->avail[i] > 0) t->avail[i]--; t->pickDirty = true; }
        auto c = t->cands.find(p->addr);
        if (c != t->cands.end() && !p->incoming) {
            Candidate& cd = c->second;
            if (p->handshook) { cd.lastGood = UnixNow(); uint64_t rx = (uint64_t)cd.rx + (uint64_t)std::max<int64_t>(0, p->dlTotal); cd.rx = (uint32_t)std::min<uint64_t>(rx, 0xFFFFFFFFull); }
            if (fail && !p->handshook && cd.cfails < 250) cd.cfails++;
            bool tcpUp = p->utp ? UtpConnected(p->utp) : !p->connecting;
            if (!tcpUp && g_set.utp && UtpSockFor(p->addr)) {
                // link never came up. TCP -> try µTP next, but only when the failure was not a plain connect timeout (a timeout is almost always a NATed / dead address, and a second
                // 6 s attempt over µTP wasted a half-open slot: 775 of 1039 timeouts in the field data) unless PEX said the peer speaks µTP (0x04) or µTP worked before.
                // µTP -> back to TCP, and count the failure.
                if (!p->utp) {
                    bool timedOut = p->failReason == CF_TIMEOUT;
                    if (!timedOut || cd.utpOk || (cd.pexFlags & 0x04)) { cd.utp = true; cd.lastTry = 0; } else cd.fails++;
                }
                else { cd.utp = false; cd.fails++; if (cd.holeTry < 2) { cd.holeTry++; TryHolepunch(p->t, p->addr); } }
            } else if (tcpUp && !p->gotHs && p->mseTried && g_set.encryption == 1) {
                // encrypted attempt refused: retry this peer right away in plaintext
                cd.mode = 1; cd.lastTry = 0;
            } else if (tcpUp && !p->gotHs && !p->mseTried && g_set.encryption >= 1) {
                cd.mode = 0; cd.fails++; // plaintext refused too: count it, try encrypted next time
            } else if (fail) cd.fails++;
            else if (p->handshook) { cd.fails = 0; cd.cfails = 0; }
            // TCP was accepted but dropped before any handshake (peers that only want µTP do this): switch to µTP
            if (!p->utp && tcpUp && !p->gotHs && g_set.utp && UtpSockFor(p->addr) && !(p->mseTried && g_set.encryption == 1)) { cd.utp = true; cd.lastTry = 0; }
        }
        if (t->optimistic == p) t->optimistic = nullptr;
    }
    if (p->s != INVALID_SOCKET) { closesocket(p->s); p->s = INVALID_SOCKET; }
    if (p->utp) { UtpRelease(p->utp); p->utp = nullptr; }
}

// --------------------------------------------------------------- piece picking
// rarest-first order of wanted pieces, rebuilt at most once a second when availability changed
static void EnsurePickOrder(Torrent* t) {
    u64 now = NowMs();
    if (!t->pickDirty || (t->pickBuilt && now - t->pickBuilt < 1000)) return;
    std::vector<std::pair<uint64_t, int>> v; v.reserve(t->numPieces);
    for (int i = 0; i < t->numPieces; i++) {
        if (!t->pprio[i] || t->have[i]) continue;
        uint64_t key = ((uint64_t)(7 - std::min<int>(t->pprio[i], 7)) << 52) | ((uint64_t)std::min(t->avail[i], 0xFFFFF) << 24) | (Rand32() & 0xFFFFFF);
        v.push_back({key, i});
    }
    std::sort(v.begin(), v.end());
    t->pickOrder.resize(v.size()); for (size_t i = 0; i < v.size(); i++) t->pickOrder[i] = v[i].second;
    t->pickStart = 0; t->pickDirty = false; t->pickBuilt = now;
}

static bool TakeBlock(PartPiece& pp, int idx, int& pi, int& bi) {
    for (int b = 0; b < pp.nblocks; b++) if (pp.st[b] == 0) { pp.st[b] = 1; pp.reqCnt[b]++; pp.open--; pi = idx; bi = b; return true; }
    return false;
}

// only: if non-null, restrict to these pieces (allowed-fast pieces while choked)
static bool PickBlock(Torrent* t, Peer* p, int& pi, int& bi, size_t maxParts, const std::vector<int>* only) {
    auto allowed = [&](int idx) { return !only || std::find(only->begin(), only->end(), idx) != only->end(); };
    // 1. continue partial pieces (highest priority first, then most complete)
    PartPiece* bestPart = nullptr; int bestIdx = -1; int64_t bestScore = -1;
    int wLo = -1, wHi = -1; if (t->stFile >= 0 && t->pieceLen > 0 && NowMs() - t->stAt < 20000) { wLo = (int)(t->stPos / t->pieceLen); wHi = std::min<int>(t->numPieces, wLo + (int)std::max<int64_t>(8, std::min<int64_t>(64, (24LL << 20) / t->pieceLen))); } // playback window
    for (auto& kv : t->parts) {
        int idx = kv.first; PartPiece& pp = kv.second;
        if (pp.open <= 0 || !p->bits[idx] || !allowed(idx)) continue;
        int64_t score = (idx >= wLo && idx < wHi) ? 1000000000000LL - idx : t->sequential ? (int64_t)t->pprio[idx] * 100000000LL + (100000000LL - idx) : (int64_t)t->pprio[idx] * 100000000LL + pp.recv;
        if (p->dl.rate > 256 * 1024 && pp.contributors.count(p->addr.ip)) score += 50000000LL; // fast peer: finish the piece it already works on (whole pieces from one source)
        if (score > bestScore) { bestScore = score; bestPart = &pp; bestIdx = idx; }
    }
    if (bestPart && TakeBlock(*bestPart, bestIdx, pi, bi)) return true;
    // 2. start a new piece
    bool memOk = g_partBytes + DiskQueuedBytes() + t->pieceLen <= 256LL * 1024 * 1024 || t->parts.size() < 2;
    if (memOk && (t->parts.size() < maxParts || !bestPart)) {
        int best = -1;
        auto usable = [&](int i) { return t->pprio[i] && !t->have[i] && p->bits[i] && !t->writing[i] && !t->parts.count(i) && allowed(i); };
        if (only) { for (int i : *only) if (i >= 0 && i < t->numPieces && usable(i)) { best = i; break; } }
        else if (wLo >= 0) { for (int i = wLo; i < wHi && best < 0; i++) if (usable(i)) best = i; if (best < 0 && t->sequential) { for (int i = wHi; i < t->numPieces && best < 0; i++) if (usable(i)) best = i; } if (best < 0) { EnsurePickOrder(t); for (size_t k = t->pickStart; k < t->pickOrder.size(); k++) if (usable(t->pickOrder[k])) { best = t->pickOrder[k]; break; } } }
        else if (t->sequential) {
            int last = t->numPieces - 1; // container index for media often lives at the end
            if (t->haveCnt > 0 && usable(last)) best = last;
            for (int i = 0; i < t->numPieces && best < 0; i++) if (usable(i)) best = i;
        } else {
            EnsurePickOrder(t);
            auto& ord = t->pickOrder;
            while (t->pickStart < ord.size() && t->have[ord[t->pickStart]]) t->pickStart++;
            for (int sg : p->suggested) if (sg >= 0 && sg < t->numPieces && usable(sg)) { best = sg; break; } // BEP 6 suggest_piece (cheap for the peer: it has it cached)
            if (best < 0 && t->haveCnt + t->writingCnt + (int)t->parts.size() < 4 && ord.size() > t->pickStart) {
                // the first pieces are random: something tradeable fast (rarest pieces are often slowest)
                size_t n = ord.size() - t->pickStart, off = Rand32() % n;
                for (size_t k = 0; k < n; k++) { int i = ord[t->pickStart + (off + k) % n]; if (usable(i)) { best = i; break; } }
            }
            if (best < 0) for (size_t k = t->pickStart; k < ord.size(); k++) if (usable(ord[k])) { best = ord[k]; break; }
            if (best < 0 && t->pickDirty) { // order may be stale (priorities changed): fall back to a full scan
                for (int i = 0; i < t->numPieces; i++) if (usable(i)) { best = i; break; }
            }
        }
        if (best >= 0) { NewPart(t, best); PartPiece& pp = t->parts[best]; return TakeBlock(pp, best, pi, bi); }
    }
    // 3. endgame: duplicate outstanding blocks when nothing else is left
    // endgame (setting endgame, default on): few pieces left and every one is already started -> duplicate outstanding blocks (up to endgameDup copies); duplicates are cancelled on receipt
    bool anyMissingUnstarted = t->wantedMissing > (int)t->parts.size() + t->writingCnt;
    const int egDup = TuneInt("endgameDup", 3, 2, 6);
    if (!anyMissingUnstarted && TuneInt("endgame", 1, 0, 1) && !p->snubbed) {
        for (auto& kv : t->parts) {
            if (!p->bits[kv.first] || !allowed(kv.first)) continue; PartPiece& pp = kv.second;
            for (int b = 0; b < pp.nblocks; b++) {
                if (pp.st[b] != 1 || pp.reqCnt[b] >= egDup) continue;
                bool mine = false; for (auto& r : p->out) if (r.piece == kv.first && r.begin == b * BLOCK) { mine = true; break; }
                if (mine) continue;
                pp.reqCnt[b]++; pi = kv.first; bi = b; return true;
            }
        }
    }
    return false;
}

static void RequestMore(Peer* p) {
    if (p->t && p->t->needLayers) return;
    Torrent* t = p->t;
    if (!t || !t->hasMeta || !p->amInterested || p->dead || !p->handshook) return;
    if (t->state != TS_DOWNLOADING) return;
    const std::vector<int>* only = nullptr;
    if (p->peerChoking) { if (!p->fastExt || p->allowedFastIn.empty()) return; only = &p->allowedFastIn; }
    // adaptive pipeline: keep ~3 s of data (bandwidth-delay product + slack) in flight, with a slow start right after unchoke
    double rtt = p->minRtt > 0 ? p->minRtt : 0.2;
    // reqSeconds (default 4): seconds of data kept in flight; fast peers get whole pieces' worth of requests
    int depth = (int)(p->dl.rate * (TuneInt("reqSeconds", 4, 1, 15) + rtt) / BLOCK) + 4;
    if (NowMs() - p->unchokedUs < 15000 || p->blocksIn < 256) depth = std::max(depth, std::min(8 + p->blocksIn, 64));
    depth = std::min(depth, std::min(p->reqq, TuneInt("reqMaxDepth", 500, 16, 2000)));
    // memory cap: the blocks in flight to one peer stay under reqMaxMiB (default 8) and shrink when buffered piece data is high
    depth = std::min(depth, TuneInt("reqMaxMiB", 8, 1, 64) * (1 << 20) / BLOCK);
    if (g_partBytes > 192LL * 1024 * 1024) depth = std::min(depth, 32);
    // prefer-TCP balancing (libtorrent mixed_mode prefer_tcp): a uTP peer gets a shorter queue while TCP peers of this torrent are delivering
    if (p->utp && TuneInt("preferTcp", 1, 0, 1)) { int tcpFast = 0; for (auto q : t->peers) if (!q->utp && !q->dead && q->handshook && q->dl.rate > 32 * 1024) tcpFast++; if (tcpFast >= 2) depth = std::max(4, depth / 2); }
    if (p->snubbed) depth = 1;
    if (only) depth = std::min(depth, 8);
    if ((int)p->out.size() >= depth) return;
    int unchokers = 0; for (auto q : t->peers) if (!q->peerChoking && q->handshook) unchokers++;
    size_t maxParts = std::max<size_t>(12, (size_t)unchokers * 4);
    bytes msgs;
    while ((int)p->out.size() < depth) {
        int pi, bi; if (!PickBlock(t, p, pi, bi, maxParts, only)) break;
        int64_t ps = PieceSize(t, pi); int len = (int)std::min<int64_t>(BLOCK, ps - (int64_t)bi * BLOCK);
        PutU32(msgs, 13); msgs += (char)6; PutU32(msgs, pi); PutU32(msgs, bi * BLOCK); PutU32(msgs, len);
        p->out.push_back({pi, bi * BLOCK, len, NowMs()});
    }
    if (!msgs.empty()) p->outbuf += msgs;
}

static void UpdateState(Torrent* t);

static void BroadcastHave(Torrent* t, int idx) {
    bytes hv; PutU32(hv, idx);
    for (auto q : t->peers) {
        if (!q->handshook || q->dead) continue;
        SendMsg(q, 4, hv);
        if ((int)q->bits.size() == t->numPieces && q->bits[idx] && t->pprio[idx] && q->interesting > 0) q->interesting--;
        if (q->amInterested && !PeerHasWanted(t, q)) SetInterested(q, false);
    }
}

// all blocks received: hand the buffer to the disk thread (hash + write). have[] is set when the write succeeded.
static void PieceCompleted(Torrent* t, int idx) {
    auto it = t->parts.find(idx); if (it == t->parts.end()) return;
    PartPiece& pp = it->second;
    std::vector<uint8_t> data; data.swap(pp.buf); g_partBytes -= (int64_t)data.size();
    t->writeContrib[idx] = pp.contributors; if (pp.wsIdx >= 0) t->writeWs[idx] = pp.wsIdx; else t->writeWs.erase(idx);
    t->parts.erase(it);
    InsightPieceData(t, idx, data);
    t->writing[idx] = 1; t->writingCnt++; t->diskPending++; t->diskCloseSent = false;
    DiskPost(t->id, DJ_PIECE, GetStorage(t), idx, (int64_t)idx * t->pieceLen, std::move(data), t->v2 ? V2HashSpec(t, idx) : t->hashes.substr((size_t)idx * 20, 20));
}

static void OnDiskResult(const DiskResult& r) {
    Torrent* t = nullptr; for (auto x : g_torrents) if (x->id == r.tid) { t = x; break; }
    if (!t) return;
    if (t->diskPending > 0) t->diskPending--;
    if (r.type != DJ_PIECE) {
        if (r.type == DJ_BLOCKS && r.status == 2 && t->state != TS_ERROR) { /* partial flush failure is not fatal: the piece will be re-downloaded, unless the cause is a full disk or missing permission: then stop at once */
            const char* c = ClassifyIoError(r.err); if (strcmp(c, "disk_full") == 0 || strcmp(c, "permission_denied") == 0) SetTorrentError(t, c, std::wstring(strcmp(c, "disk_full") == 0 ? L"Disk full" : L"Permission denied") + L" \x2014 the torrent was paused; free space / fix access, then resume");
        }
        return;
    }
    int idx = r.piece; DBG("diskres piece=%d status=%d writing=%d", idx, r.status, idx >= 0 && idx < t->numPieces ? (int)t->writing[idx] : -1);
    if (!t->hasMeta || idx < 0 || idx >= t->numPieces || !t->writing[idx]) return;
    t->writing[idx] = 0; t->writingCnt--;
    if (r.status != 1) t->writeWs.erase(idx);
    std::set<uint32_t> contrib; auto ci = t->writeContrib.find(idx); if (ci != t->writeContrib.end()) { contrib.swap(ci->second); t->writeContrib.erase(ci); }
    if (r.status == 1) { // hash failure
        InsightBadPiece(t, idx);
        g_diag.hashFails++;
        { auto wi = t->writeWs.find(idx); if (wi != t->writeWs.end()) { int w = wi->second; t->writeWs.erase(wi); if (w >= 0 && w < (int)t->webSeeds.size()) { WebSeed& ws = t->webSeeds[w]; ws.bad++; ws.status = L"Sent data that failed the hash check"; ws.retryAt = NowMs() + (u64)std::min(60000ULL << std::min(ws.bad, 6), 3600000ULL); } } }
        t->wasted += r.len; t->downloaded = std::max<int64_t>(0, t->downloaded - r.len); t->pickDirty = true;
        t->resumeParts.erase(idx); NoteHashFailure(t, idx, contrib); // only this piece is fetched again (the picker sees it as missing); contributors get a strike
        for (auto ip : contrib) for (auto q : t->peers) if (q->addr.ip == ip) { q->hashFails++; q->badStrikes++; RepHashFail(q->addr); if (contrib.size() == 1 || q->hashFails >= (int)(2 + contrib.size() * 2)) { /* a shared bad piece is weak evidence: honest co-contributors must not be banned for it */  auto c = t->cands.find(q->addr); if (c != t->cands.end()) c->second.banned = true; KillPeer(q); } }
        return;
    }
    if (r.status == 2) {
        DWORD e = r.err; const char* c = ClassifyIoError(e); wchar_t m[200];
        swprintf(m, 200, L"%ls (error %lu) \x2014 the torrent was paused; nothing was lost", !strcmp(c, "disk_full") ? L"Disk full" : !strcmp(c, "permission_denied") ? L"Permission denied writing the files" : !strcmp(c, "file_missing") ? L"Download folder or file is missing" : L"Disk write failed", (unsigned long)e);
        SetTorrentError(t, c, m); t->pickDirty = true; return; // the failed piece stays missing and is fetched again after the user resumes
    }
    if (t->have[idx]) return;
    t->have[idx] = true; t->haveCnt++; t->dirty = true; if (t->pprio[idx]) t->wantedMissing--;
    t->resumeParts.erase(idx); InsightPieceOk(t, idx);
    BroadcastHave(t, idx);
    if (IsComplete(t)) {
        t->completedTime = UnixNow(); ClearParts(t);
        for (auto& tr : t->trackers) if (tr.startedSent && !tr.completedSent) tr.next = 0;
        CloseFiles(t->fh); DiskClose(t); MarkOfTheWeb(t);
        PushEvent(L"Download complete", t->name);
        { ProvJob j; j.name = t->name; j.hashHex = FromUtf8(ToHex(t->ih)); j.source = t->source.empty() ? L"Unknown" : t->source; j.root = RootPath(t); j.total = t->total; j.completed = t->completedTime;
          for (auto& tr : t->trackers) if (!tr.isDefault && j.trackers.size() < 400) j.trackers += (j.trackers.empty() ? L"" : L" ") + FromUtf8(tr.url);
          for (size_t i = 0; i < t->files.size(); i++) if (!t->files[i].pad && t->files[i].prio > 0) j.files.push_back({ t->files[i].path, { FilePath(t, (int)i), t->files[i].len } });
          ProvStart(j); }
        UpdateState(t); SaveResume(t); AutoOnComplete(t);
        for (auto q : t->peers) { ClearRequests(q); if (q->seed) KillPeer(q); }
    }
}

static void OnPieceData(Peer* p, const char* d, int n) {
    Torrent* t = p->t; if (n < 8 || !t->hasMeta) return;
    uint32_t uidx = RdU32(d), ubegin = RdU32(d + 4); int len = n - 8;
    int idx = (int)uidx, begin = (int)ubegin; u64 now = NowMs();
    (p->utp ? g_diag.bytesUtp : g_diag.bytesTcp) += len;
    p->dl.add(len); p->dlTotal += len; t->dl.add(len); g_dlRate.add(len); t->sessDown += len; g_sessDown += len; p->lastPiece = now; p->snubbed = false; p->blocksIn++;
    for (auto it = p->out.begin(); it != p->out.end(); ++it) if (it->piece == idx && it->begin == begin) {
        double rtt = (now - it->t) / 1000.0; p->minRtt = p->minRtt <= 0 ? rtt : std::min(rtt, p->minRtt * 1.02 + 0.001);
        p->out.erase(it); break;
    }
    if (uidx >= (uint32_t)t->numPieces || ubegin % BLOCK || t->have[idx]) { t->wasted += len; return; }
    auto pit = t->parts.find(idx); if (pit == t->parts.end()) { t->wasted += len; return; }
    PartPiece& pp = pit->second; uint32_t ub = ubegin / BLOCK; int b = (int)ub;
    if (ub >= (uint32_t)pp.nblocks) { t->wasted += len; return; }
    int expect = (int)std::min<int64_t>(BLOCK, (int64_t)pp.buf.size() - begin);
    if (len != expect || pp.st[b] == 2) { t->wasted += len; return; }
    if (pp.st[b] == 0) pp.open--;
    memcpy(&pp.buf[begin], d + 8, len); pp.st[b] = 2; pp.recv++; pp.last = now; pp.contributors.insert(p->addr.ip);
    t->downloaded += len;
    if (pp.reqCnt[b] > 1) { // endgame: cancel duplicates
        bytes c; PutU32(c, idx); PutU32(c, begin); PutU32(c, len);
        for (auto q : t->peers) { if (q == p) continue; for (auto it = q->out.begin(); it != q->out.end(); ++it) if (it->piece == idx && it->begin == begin) { SendMsg(q, 8, c); q->out.erase(it); break; } }
    }
    if (pp.recv == pp.nblocks) PieceCompleted(t, idx);
}

// --------------------------------------------------------------- ut_metadata / pex
static void CreateEmptyFiles(Torrent* t) {
    for (size_t i = 0; i < t->files.size(); i++) {
        if (t->files[i].len != 0 || t->files[i].prio <= 0 || t->files[i].pad) continue;
        std::wstring p = FilePath(t, (int)i); size_t sl = p.find_last_of(L'\\'); if (sl != std::wstring::npos) MakeDirs(p.substr(0, sl));
        HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
}
static void RemoveDefaultTrackers(Torrent* t);
static void OnMetaReady(Torrent* t) {
    t->metaPieces.clear(); t->metaReqAt.clear();
    if (t->isPrivate) RemoveDefaultTrackers(t); // BEP 27: only the torrent's own trackers
    SaveMeta(t);
    AutoOnMeta(t);
    bool anyExists = false; for (size_t i = 0; i < t->files.size() && !anyExists; i++) if (!t->files[i].pad && t->files[i].len && GetFileAttributesW(FilePath(t, (int)i).c_str()) != INVALID_FILE_ATTRIBUTES) anyExists = true;
    PushEvent(L"Metadata received", t->name);
    if (anyExists) { for (auto p : t->peers) KillPeer(p); StartCheck(t); }
    else for (auto p : t->peers) { if (p->dead || !p->handshook) continue; if (p->supportsExt) SendExtHandshake(p); if (PeerHasWanted(t, p)) SetInterested(p, true); }
    CreateEmptyFiles(t);
    SaveResume(t);
}
static bool V2MagnetToHybrid(Torrent* t, const bytes& infoRaw);
static void MetadataComplete(Torrent* t) {
    bytes all; for (auto& s : t->metaPieces) all += s;
    bool hashOk; if (!t->ih2.empty()) { uint8_t h[32]; Sha256Bin(all.data(), all.size(), h); hashOk = memcmp(h, t->ih2.data(), 32) == 0; } else hashOk = Sha1Of(all.data(), all.size()) == t->ih;
    if ((int64_t)all.size() != t->metaSize || !hashOk) { t->metaPieces.clear(); t->metaReqAt.clear(); t->metaSize = 0; return; }
    std::wstring err;
    if (!V2MagnetToHybrid(t, all)) { t->metaPieces.clear(); t->metaReqAt.clear(); t->metaSize = 0; t->error = L"This torrent is already in the list"; t->state = TS_ERROR; return; }
    if (!SetupFromInfo(t, all, err)) { t->error = L"Metadata: " + err; t->state = TS_ERROR; return; }
    OnMetaReady(t);
}

static void OnMetadataMsg(Peer* p, const bytes& payload) {
    Torrent* t = p->t; BVal d; size_t end = 0;
    BDecoder dec(payload); d = dec.parse(); end = dec.p; if (dec.err || d.t != BVal::DICT) return;
    int type = (int)d.num("msg_type", -1), piece = (int)d.num("piece", -1);
    DBG("metamsg type=%d piece=%d metaSize=%lld pieces=%d", type, piece, (long long)t->metaSize, (int)t->metaPieces.size());
    if (type == 0 && ForeignSwarm(p)) { if (p->extMeta) { BVal r = BVal::Dict(); r["msg_type"] = BVal::Int(2); r["piece"] = BVal::Int(piece); SendExt(p, p->extMeta, BEncode(r)); } return; }
    if (type == 0) {
        if (t->hasMeta && piece >= 0 && (int64_t)piece * 16384 < (int64_t)t->infoRaw.size() && p->extMeta && p->outbuf.size() < (2u << 20)) {
            BVal r = BVal::Dict(); r["msg_type"] = BVal::Int(1); r["piece"] = BVal::Int(piece); r["total_size"] = BVal::Int((int64_t)t->infoRaw.size());
            bytes out = BEncode(r) + t->infoRaw.substr((size_t)piece * 16384, 16384); SendExt(p, p->extMeta, out);
        } else if (p->extMeta) { BVal r = BVal::Dict(); r["msg_type"] = BVal::Int(2); r["piece"] = BVal::Int(piece); SendExt(p, p->extMeta, BEncode(r)); }
    } else if (type == 1) {
        if (t->hasMeta || t->metaSize <= 0 || piece < 0 || piece >= (int)t->metaPieces.size()) return;
        bytes data = payload.substr(end);
        int64_t expect = std::min<int64_t>(16384, t->metaSize - (int64_t)piece * 16384);
        if ((int64_t)data.size() != expect) return;
        t->metaPieces[piece] = data;
        bool done = true; for (auto& s : t->metaPieces) if (s.empty()) { done = false; break; }
        if (done) MetadataComplete(t);
    } else if (type == 2) {
        if (piece >= 0 && piece < (int)t->metaReqAt.size()) t->metaReqAt[piece] = 0;
    }
}

static void OnPex(Peer* p, const bytes& payload) {
    if (ForeignSwarm(p)) return; // addresses learned inside another swarm are not candidates for this one
    if (!g_set.pex || p->t->isPrivate) return;
    BVal d; if (!BDecode(payload, d) || d.t != BVal::DICT) return;
    bytes a = d.str("added"), af = d.str("added.f"); std::vector<Addr> v; std::vector<int> fl; // fl: BEP 11 flags per address, -1 = not sent
    for (size_t i = 0; i + 6 <= a.size() && v.size() < 200; i += 6) { v.push_back(Addr::Compact(a.data() + i)); fl.push_back(i / 6 < af.size() ? (uint8_t)af[i / 6] : -1); }
    bytes a6 = d.str("added6"), a6f = d.str("added6.f");
    for (size_t i = 0; i + 18 <= a6.size() && v.size() < 300; i += 18) { v.push_back(Addr::Compact6(a6.data() + i)); fl.push_back(i / 18 < a6f.size() ? (uint8_t)a6f[i / 18] : -1); }
    Torrent* t = p->t; std::set<Addr> known; for (auto& a0 : v) if (t->cands.count(a0)) known.insert(a0);
    AddPeersToTorrent(t, v, 3);
    for (size_t i = 0; i < v.size(); i++) { // flags only for addresses that PEX itself introduced and that we never tried
        if (fl[i] < 0 || known.count(v[i])) continue; auto it = t->cands.find(v[i]); if (it == t->cands.end() || it->second.lastTry || it->second.source != 3) continue;
        Candidate& cd = it->second; cd.pexFlags = (uint8_t)fl[i]; cd.pexKnown = true;
        if (g_set.encryption == 1 && !(fl[i] & 0x01)) cd.mode = 1; // peer did not announce an encryption preference: plaintext first (saves the MSE round trips); 0x01 keeps MSE first
    }
}
static void SendPex(Torrent* t, Peer* p) {
    std::map<Addr, uint8_t> now; // address -> BEP 11 flags: 0x01 prefers encryption, 0x02 seed, 0x04 uTP, 0x10 we connected to it (reachable)
    for (auto q : t->peers) {
        if (q == p || !q->handshook || q->dead || q->rtc) continue; // a WebRTC address cannot be dialled
        Addr a = q->addr; if (q->incoming) { if (!q->listenPort) continue; a.port = q->listenPort; }
        uint8_t f = 0; if (q->encrypted) f |= 0x01; if (q->seed) f |= 0x02; if (q->utp) f |= 0x04; if (!q->incoming) f |= 0x10;
        now[a] = f;
    }
    bytes added, flags, dropped, added6, flags6, dropped6; int n = 0;
    std::vector<Addr> addV, dropV;
    for (auto& kv : now) { const Addr& a = kv.first; if (!p->pexSent.count(a) && n < 50) { if (a.is6) { added6 += a.compact(); flags6 += (char)kv.second; } else { added += a.compact(); flags += (char)kv.second; } addV.push_back(a); n++; } }
    for (auto& a : p->pexSent) if (!now.count(a)) { (a.is6 ? dropped6 : dropped) += a.compact(); dropV.push_back(a); }
    if (addV.empty() && dropV.empty()) return;
    BVal d = BVal::Dict(); d["added"] = BVal::Str(added); d["added.f"] = BVal::Str(flags); d["dropped"] = BVal::Str(dropped);
    if (!added6.empty() || !dropped6.empty()) { d["added6"] = BVal::Str(added6); d["added6.f"] = BVal::Str(flags6); d["dropped6"] = BVal::Str(dropped6); }
    SendExt(p, p->extPex, BEncode(d));
    for (auto& a : addV) p->pexSent.insert(a);
    for (auto& a : dropV) p->pexSent.erase(a);
}

// ---- client identification: BEP 20 peer-id prefixes (Azureus-style "-XX1234-", Shadow/Mainline style) + the BEP 10 "v" string.
struct ClientEnt { const char* k; const wchar_t* n; };
static const ClientEnt kAzureus[] = {
    {"UT", L"\x00B5Torrent"}, {"UM", L"\x00B5Torrent Mac"}, {"UW", L"\x00B5Torrent Web"}, {"BT", L"BitTorrent"}, {"BM", L"BitTorrent Mac"}, {"BW", L"BitTorrent Web"},
    {"qB", L"qBittorrent"}, {"TR", L"Transmission"}, {"DE", L"Deluge"}, {"BI", L"BiglyBT"}, {"AZ", L"Vuze"}, {"VZ", L"Vuze"}, {"LT", L"libtorrent"}, {"lt", L"libTorrent (rTorrent)"},
    {"TX", L"Tixati"}, {"BC", L"BitComet"}, {"BL", L"BitLord"}, {"FD", L"Free Download Manager"}, {"PI", L"PicoTorrent"}, {"WW", L"WebTorrent"}, {"WD", L"WebTorrent Desktop"},
    {"KT", L"KTorrent"}, {"XL", L"Xunlei"}, {"SD", L"Thunder"}, {"FW", L"FrostWire"}, {"LW", L"LimeWire"}, {"MO", L"MonoTorrent"}, {"AG", L"Ares"}, {"AR", L"Arctic"},
    {"HL", L"Halite"}, {"BF", L"BitFlu"}, {"TB", L"Torch"}, {"7T", L"aTorrent"}, {"A2", L"aria2"}, {"AX", L"BitPump"}, {"AT", L"Artemis"}, {"BB", L"BitBuddy"}, {"BG", L"BTG"},
    {"BR", L"BitRocket"}, {"BS", L"BTSlave"}, {"BX", L"Bittorrent X"}, {"CD", L"Enhanced CTorrent"}, {"CT", L"CTorrent"}, {"DP", L"Propagate Data Client"}, {"EB", L"EBit"},
    {"ES", L"Electric Sheep"}, {"FC", L"FileCroc"}, {"FG", L"FlashGet"}, {"FX", L"Freebox"}, {"GS", L"GSTorrent"}, {"HK", L"Hekate"}, {"HN", L"Hydranode"}, {"IL", L"iLivid"},
    {"JT", L"JavaTorrent"}, {"KG", L"KGet"}, {"LH", L"LH-ABC"}, {"LP", L"Lphant"}, {"LC", L"LimeCrime"}, {"ML", L"MLDonkey"}, {"MP", L"MooPolice"}, {"MT", L"MoonlightTorrent"},
    {"NX", L"Net Transport"}, {"OS", L"OneSwarm"}, {"OT", L"OmegaTorrent"}, {"PD", L"Pando"}, {"QD", L"QQDownload"}, {"QT", L"Qt 4 Torrent"}, {"RT", L"Retriever"},
    {"RZ", L"RezTorrent"}, {"S~", L"Shareaza"}, {"SB", L"Swiftbit"}, {"SM", L"SoMud"}, {"SP", L"BitSpirit"}, {"SS", L"SwarmScope"}, {"ST", L"SymTorrent"}, {"SZ", L"Shareaza"},
    {"TN", L"Torrent.NET"}, {"TS", L"Torrentstorm"}, {"TT", L"TuoTu"}, {"UL", L"uLeecher!"}, {"VG", L"Vagaa"}, {"WT", L"BitLet"}, {"WY", L"FireTorrent"}, {"XF", L"Xfplay"},
    {"XT", L"XanTorrent"}, {"XX", L"Xtorrent"}, {"ZT", L"ZipTorrent"}, {"TE", L"Tessera"}, {"BZ", L"BITTI"}, {"NE", L"BT Next Evolution"}, {"TL", L"Tribler"}, {"TI", L"Tixati"},
};
static int VerChar(char c) { if (c >= '0' && c <= '9') return c - '0'; if (c >= 'A' && c <= 'Z') return c - 'A' + 10; if (c >= 'a' && c <= 'z') return c - 'a' + 36; return 0; }
static std::wstring VerFrom4(const char* v) { // "3550" -> 3.5.5 ; trailing build digit shown only when non-zero
    wchar_t b[40]; int a = VerChar(v[0]), c = VerChar(v[1]), d = VerChar(v[2]), e = VerChar(v[3]);
    if (e) swprintf(b, 40, L" %d.%d.%d.%d", a, c, d, e); else swprintf(b, 40, L" %d.%d.%d", a, c, d); return b;
}
// family display names matched (case-insensitively) against the BEP 10 "v" string; first match wins
static const struct { const char* needle; const wchar_t* name; } kVNames[] = {
    {"qbittorrent", L"qBittorrent"}, {"\xC2\xB5torrent", L"\x00B5Torrent"}, {"utorrent", L"\x00B5Torrent"}, {"transmission", L"Transmission"}, {"deluge", L"Deluge"},
    {"biglybt", L"BiglyBT"}, {"tixati", L"Tixati"}, {"vuze", L"Vuze"}, {"azureus", L"Vuze"}, {"libtorrent", L"libtorrent"}, {"bittorrent", L"BitTorrent"},
    {"bitcomet", L"BitComet"}, {"rtorrent", L"rTorrent"}, {"ktorrent", L"KTorrent"}, {"webtorrent", L"WebTorrent"}, {"aria2", L"aria2"}, {"fdm", L"Free Download Manager"},
    {"picotorrent", L"PicoTorrent"}, {"tribler", L"Tribler"}, {"frostwire", L"FrostWire"}, {"monotorrent", L"MonoTorrent"}, {"bitlord", L"BitLord"}, {"btg", L"BTG"},
};
static std::wstring FirstVersion(const std::string& v) { // first "N.N[.N...]" in the string
    for (size_t i = 0; i < v.size(); i++) if (isdigit((unsigned char)v[i])) {
        size_t j = i; int dots = 0; while (j < v.size() && (isdigit((unsigned char)v[j]) || (v[j] == '.' && j + 1 < v.size() && isdigit((unsigned char)v[j + 1])))) { if (v[j] == '.') dots++; j++; }
        if (dots >= 1 || j - i >= 2) return L" " + FromUtf8(v.substr(i, std::min<size_t>(j - i, 16)));
        i = j;
    }
    return L"";
}
static std::wstring ClientName(const bytes& id, const bytes& vraw) {
    std::wstring idName, idVer;
    if (id.size() >= 8 && id[0] == '-' && id[7] == '-') {
        std::string c = id.substr(1, 2);
        for (auto& e : kAzureus) if (c == e.k) { idName = e.n; break; }
        bool dig = true; for (int i = 3; i < 7; i++) if (!isalnum((unsigned char)id[i])) dig = false;
        if (idName.empty()) idName = L"Unknown (" + FromUtf8(c) + L")";
        if (dig) idVer = VerFrom4(id.data() + 3);
    } else if (id.size() >= 8 && (id[0] == 'M' || id[0] == 'Q') && isdigit((unsigned char)id[1]) && id[2] == '-') { // Mainline: M4-20-8-
        idName = id[0] == 'M' ? L"BitTorrent (mainline)" : L"Queen Bee"; size_t e = 1; std::wstring v = L" "; int n = 0;
        while (e < 8 && n < 3) { if (isdigit((unsigned char)id[e])) { size_t s = e; while (e < 8 && isdigit((unsigned char)id[e])) e++; if (n) v += L"."; v += FromUtf8(id.substr(s, e - s)); n++; } else e++; }
        idVer = v;
    } else if (id.size() >= 20 && id.compare(0, 4, "exbc") == 0) idName = L"BitComet";
    else if (id.size() >= 20 && id.compare(0, 4, "-BC0") == 0) idName = L"BitComet";
    else if (id.size() >= 4 && id.compare(0, 3, "TIX") == 0) { idName = L"Tixati"; }
    else if (id.size() >= 8 && id.compare(0, 1, "S") == 0 && (id[1] == '5' || id[1] == '6' || id[1] == '7')) idName = L"Shadow";
    else if (id.size() >= 8 && id.compare(0, 1, "O") == 0) idName = L"Opera";
    else if (id.size() >= 12 && id.compare(0, 8, "Azureus") == 0) idName = L"Vuze";
    std::wstring vName, vVer;
    if (!vraw.empty()) {
        std::string lv = vraw; for (auto& ch : lv) ch = (char)tolower((unsigned char)ch);
        for (auto& e : kVNames) if (lv.find(e.needle) != std::string::npos) { vName = e.name; break; }
        vVer = FirstVersion(vraw);
        if (vName.empty()) { std::wstring raw = FromUtf8(vraw.substr(0, 40)); if (!raw.empty()) vName = raw, vVer = L""; }
    }
    // the "v" string has the real marketing version; the peer id has the family when "v" is missing or generic
    if (!vName.empty()) { if (vVer.empty() && vName == idName) vVer = idVer; return vName + vVer; }
    if (!idName.empty()) return idName + idVer;
    return L"Unknown";
}
static void UpdateClient(Peer* p) { std::wstring n = ClientName(p->peerId, p->vstr); if (!n.empty()) p->client = n; }


// --------------------------------------------------------------- lt_donthave / lt_tex / ut_holepunch (BEP 55)
static void OnDontHave(Peer* p, const bytes& body) {
    Torrent* t = p->t; if (body.size() < 4 || !t->hasMeta) return;
    uint32_t idx = ((uint8_t)body[0] << 24) | ((uint8_t)body[1] << 16) | ((uint8_t)body[2] << 8) | (uint8_t)body[3];
    if (idx >= (uint32_t)t->numPieces || idx >= p->bits.size() || !p->bits[idx]) return; // unsigned: a number above 2^31 must not pass as negative
    p->bits[idx] = false; p->haveCnt--; if (t->avail[idx] > 0) t->avail[idx]--;
    p->seed = false; t->pickDirty = true; RecountInteresting(t, p);
}
static void SendTex(Peer* p) { // share the torrent's own trackers (never the built-in list, never for private torrents)
    Torrent* t = p->t; if (!p->extTex || t->isPrivate) return;
    BVal d = BVal::Dict(); BVal l = BVal::List(); int n = 0;
    for (auto& tr : t->trackers) { if (tr.isDefault || n >= 50) continue; l.l.push_back(BVal::Str(tr.url)); n++; }
    if (!n) return; d["added"] = l; SendExt(p, p->extTex, BEncode(d));
}
static void OnTex(Peer* p, const bytes& body) {
    Torrent* t = p->t; if (t->isPrivate || ForeignSwarm(p)) return;
    BVal d; if (!BDecode(body, d) || d.t != BVal::DICT) return;
    const BVal* a = d.get("added"); if (!a || a->t != BVal::LIST) return;
    int n = 0; for (auto& e : a->l) { if (e.t != BVal::STR || e.s.size() > 400 || n >= 30 || t->trackers.size() >= 80) break; if (UrlIsLocal(std::string(e.s.begin(), e.s.end()))) continue; /* a stranger must not point us at the router or at this PC */ AddTrackerUrl(t, std::string(e.s.begin(), e.s.end())); n++; }
}
static Addr PeerDialAddr(Peer* q) { Addr a = q->addr; if (q->incoming && q->listenPort) a.port = q->listenPort; return a; }
static void SendHole(Peer* p, int type, const Addr& a, uint32_t err = 0) {
    if (!p->extHole) return;
    bytes b; b += (char)type; b += (char)(a.is6 ? 1 : 0); b += a.compact();
    if (type == 2) PutU32(b, err);
    SendExt(p, p->extHole, b);
}
static void TryHolepunch(Torrent* t, const Addr& target) { // ask up to two connected peers that speak ut_holepunch to introduce us
    if (!g_set.utp || t->isPrivate) return; int n = 0;
    for (auto q : t->peers) { if (q->dead || !q->handshook || !q->extHole || n >= 2) continue; if (PeerDialAddr(q) == target) continue; SendHole(q, 0, target); n++; }
}
static void OnHolepunch(Peer* p, const bytes& body) {
    Torrent* t = p->t; if (t->isPrivate || !g_set.utp || body.size() < 8) return;
    int type = (uint8_t)body[0], at = (uint8_t)body[1]; size_t al = at == 1 ? 16 : 4; if (at > 1 || body.size() < 2 + al + 2) return;
    Addr a = at == 1 ? Addr::Compact6(body.data() + 2) : Addr::Compact(body.data() + 2);
    if (type == 0) { // we are the relay
        Peer* target = nullptr; for (auto q : t->peers) if (q != p && !q->dead && q->handshook && PeerDialAddr(q) == a) { target = q; break; }
        if (!target) { SendHole(p, 2, a, 1); return; }          // NoSuchPeer
        if (!target->extHole) { SendHole(p, 2, a, 3); return; } // NoSupport
        SendHole(p, 1, a); SendHole(target, 1, PeerDialAddr(p));
    } else if (type == 1) { // connect: both sides dial each other over uTP now so the NATs open
        if (!a.valid() || IpBlocked(a) || !UtpSockFor(a)) return;
        for (auto q : t->peers) if (!q->dead && PeerDialAddr(q) == a) return;
        if (!t->cands.count(a)) { Candidate c; c.source = 3; c.utp = true; t->cands[a] = c; }
        ConnectPeer(t, a, g_set.encryption >= 2 || (g_set.encryption >= 1 && NetHostile()), true);
    }
}
static void OnExtended(Peer* p, const bytes& payload) {
    if (payload.empty() || payload.size() > 512 * 1024) return; // the largest real one (a 16 KiB metadata piece, a tracker list) is far smaller
    int id = (uint8_t)payload[0]; bytes body = payload.substr(1);
    if (id == 0) {
        BVal d; if (!BDecode(body, d) || d.t != BVal::DICT) return;
        if (const BVal* m = d.get("m")) { p->extMeta = (int)m->num("ut_metadata"); p->extPex = (int)m->num("ut_pex"); p->extHole = (int)m->num("ut_holepunch"); int ot = p->extTex; p->extTex = (int)m->num("lt_tex"); if (p->extTex && !ot) SendTex(p); }
        p->metaSize = d.num("metadata_size"); int64_t rq = d.num("reqq", 250); p->reqq = (int)std::max<int64_t>(2, std::min<int64_t>(rq, 2000));
        int64_t lp = d.num("p"); if (lp > 0 && lp < 65536) p->listenPort = (uint16_t)lp;
        { bytes yip = d.str("yourip"); if (yip.size() == 4 || yip.size() == 16) DhtVoteExternalIp(yip, p->addr.ip); } // BEP 10: our address as this peer sees it (BEP 42 vote)
        if (p->incoming && p->listenPort && !ForeignSwarm(p) && !p->t->isPrivate) { // WP8: an incoming peer's listen port is a dialable address worth caching
            Addr la = p->addr; la.port = p->listenPort;
            if (la.valid() && !IpBlocked(la) && p->t->cands.size() <= 3000) { auto ci = p->t->cands.find(la); if (ci == p->t->cands.end()) { Candidate c; c.source = 5; p->t->cands[la] = c; ci = p->t->cands.find(la); } ci->second.worked = true; ci->second.lastGood = UnixNow(); p->t->pcDirty = true; }
        }
        bytes v = d.str("v"); if (!v.empty()) { p->vstr = v.substr(0, 64); UpdateClient(p); }

    } else if (id == 1) OnMetadataMsg(p, body);
    else if (id == 2) OnPex(p, body);
    else if (id == 3) OnDontHave(p, body);
    else if (id == 4) OnTex(p, body);
    else if (id == 5) OnHolepunch(p, body);
}

static void ApplyBitfield(Peer* p, const bytes& bf) {
    Torrent* t = p->t;
    if (!t->hasMeta) { p->pendingBitfield = bf; return; }
    if ((int)bf.size() < (t->numPieces + 7) / 8) { KillPeer(p); return; }
    t->pickDirty = true;
    for (int i = 0; i < t->numPieces; i++) if ((uint8_t)bf[i / 8] & (0x80 >> (i % 8))) { if (!p->bits[i]) { p->bits[i] = true; p->haveCnt++; t->avail[i]++; } }
    p->seed = p->haveCnt == t->numPieces; if (p->seed) t->fullSeenAt = NowMs(); RecountInteresting(t, p);
    if (PeerHasWanted(t, p)) SetInterested(p, true);
    if (p->ss && SuperOn(t)) SuperCheck(p);
}

static void AfterHandshake(Peer* p) {
    p->handshook = true; Torrent* t = p->t; p->chokedSince = NowMs();
    if (t->hasMeta) p->bits.assign(t->numPieces, false);
    SendBitfield(p); // must be the first message after the handshake
    if (p->supportsExt) SendExtHandshake(p);
    if (p->fastExt && t->hasMeta && t->haveCnt > 0 && t->haveCnt < t->numPieces) {
        for (int idx : AllowedFastSet(t, p->addr.ip, 10)) if (t->have[idx]) { bytes b; PutU32(b, idx); SendMsg(p, 17, b); p->allowedFastOut.insert(idx); }
    }
    if (p->supportsDht && g_set.dht && !t->isPrivate) { bytes b; PutU16(b, (uint16_t)ExtPort()); SendMsg(p, 9, b); }
    UpdateClient(p);
    auto c = t->cands.find(p->addr);
    if (c != t->cands.end()) {
        Candidate& cd = c->second; cd.fails = 0; cd.cfails = 0;
        if (!p->incoming) { // remember how this peer was reached (WP5 mode memory, WP6 prefer TCP when both work, WP8 peer cache)
            cd.worked = true; cd.lastGood = UnixNow(); if (p->utp) cd.utpOk = true; else cd.tcpOk = true; p->t->pcDirty = true;
            cd.utp = p->utp != nullptr && !cd.tcpOk; cd.mode = p->encrypted ? 0 : 1;
        }
    }
    if (!p->incoming) { t->connOk++; g_diag.connOk++; }
}

static bool HandleMessage(Peer* p, const char* d, uint32_t len) {
    if (len == 0) return true; // keep-alive
    uint8_t id = (uint8_t)d[0]; const char* pl = d + 1; uint32_t n = len - 1; Torrent* t = p->t;
    switch (id) {
    case 0: if (!p->peerChoking) { p->chokedSince = NowMs(); g_diag.chokeEvents++; } p->peerChoking = true;
            if (p->fastExt && !p->allowedFastIn.empty()) { // BEP 6: requests for allowed-fast pieces stay valid while choked (T4: do not restart the pipeline from zero)
                for (auto it = p->out.begin(); it != p->out.end();) { if (std::find(p->allowedFastIn.begin(), p->allowedFastIn.end(), it->piece) == p->allowedFastIn.end()) { Unrequest(t, *it); it = p->out.erase(it); } else ++it; }
            } else ClearRequests(p);
            break; // fast peers also send rejects; late pieces are still accepted
    case 1: p->peerChoking = false; p->unchokedUs = NowMs(); RequestMore(p); break;
    case 2: p->peerInterested = true;
            if (p->amChoking && !p->seed && (t->state == TS_DOWNLOADING || t->state == TS_SEEDING)) { // free slot? unchoke now instead of waiting for the next round
                int un = 0; for (auto q : t->peers) if (!q->amChoking && q->handshook && !q->dead) un++;
                if (un < g_set.uploadSlots) { p->amChoking = false; SendMsg(p, 1); p->lastUnchoke = NowMs(); }
            } break;
    case 3: p->peerInterested = false; RejectQueued(p, false); break;
    case 4: if (n >= 4 && t->hasMeta) { uint32_t i = RdU32(pl); if (i < (uint32_t)t->numPieces && (int)p->bits.size() == t->numPieces && !p->bits[i]) { p->bits[i] = true; p->haveCnt++; t->avail[i]++; t->pickDirty = true; if (t->pprio[i] && !t->have[i]) { p->interesting++; SetInterested(p, true); } p->seed = p->haveCnt == t->numPieces; if (p->seed && t->superSeed) t->fullSeenAt = NowMs(); if (p->amInterested) RequestMore(p); if (t->superSeed) SuperOnHave(t, (int)i); } } break;
    case 5: ApplyBitfield(p, bytes(pl, n)); break;
    case 6: if (n >= 12) {
                Req r{(int)RdU32(pl), (int)RdU32(pl + 4), (int)RdU32(pl + 8), NowMs()};
                bool valid = t->hasMeta && r.piece >= 0 && r.piece < t->numPieces && t->have[r.piece] && r.len > 0 && r.len <= 131072 && r.begin >= 0 && (int64_t)r.begin + r.len <= PieceSize(t, r.piece);
                bool mayServe = !p->amChoking || p->allowedFastOut.count(r.piece);
                if (valid && mayServe && p->theirs.size() < 1200) p->theirs.push_back(r);
                else if (p->fastExt) SendReject(p, r);
            } break;
    case 7: OnPieceData(p, pl, (int)n); RequestMore(p); break;
    case 8: if (n >= 12) { int a = (int)RdU32(pl), b = (int)RdU32(pl + 4); for (auto it = p->theirs.begin(); it != p->theirs.end(); ++it) if (it->piece == a && it->begin == b) { if (p->fastExt) SendReject(p, *it); p->theirs.erase(it); break; } } break;
    case 9: if (n >= 2 && g_set.dht) { Addr a = p->addr; a.port = RdU16(pl); DhtAddNode(a); } break;
    case 13: if (n >= 4 && t->hasMeta) { uint32_t i = RdU32(pl); if (i < (uint32_t)t->numPieces && p->suggested.size() < 16 && std::find(p->suggested.begin(), p->suggested.end(), (int)i) == p->suggested.end()) p->suggested.push_back((int)i); } break; // BEP 6 suggest_piece: preferred when we start a new piece from this peer
    case 14: p->haveAll = true; if (t->hasMeta) { bytes bf((t->numPieces + 7) / 8, (char)0xFF); ApplyBitfield(p, bf); } break; // have_all (accepted leniently)
    case 15: if (p->ss && SuperOn(t)) SuperCheck(p); break; // have_none: bits already empty
    case 16: if (n >= 12) { // reject_request
                g_diag.rejects++;
                int a = (int)RdU32(pl), b = (int)RdU32(pl + 4);
                for (auto it = p->out.begin(); it != p->out.end(); ++it) if (it->piece == a && it->begin == b) { Req r = *it; p->out.erase(it); Unrequest(t, r); break; }
                if (p->peerChoking) RequestMore(p);
            } break;
    case 17: if (n >= 4) { // allowed_fast
                int idx = (int)RdU32(pl);
                if ((!t->hasMeta || idx < t->numPieces) && p->allowedFastIn.size() < 64 && std::find(p->allowedFastIn.begin(), p->allowedFastIn.end(), idx) == p->allowedFastIn.end()) p->allowedFastIn.push_back(idx);
                if (p->peerChoking) RequestMore(p);
            } break;
    case 20: OnExtended(p, bytes(pl, n)); break;
    case 21: case 22: case 23: V2OnMessage(p, id, pl, n); break;
    default: break;
    }
    return !p->dead;
}

static const size_t MAXOUT = 16u << 20; // unsent answers one peer may make us hold
static void ProcessInput(Peer* p) {
    size_t pos = 0; bytes& in = p->inbuf;
    while (!p->dead) {
        if (!p->gotHs) {
            if (in.size() - pos < 68) break;
            const char* h = in.data() + pos;
            if (h[0] != 19 || memcmp(h + 1, "BitTorrent protocol", 19) != 0) { KillPeer(p, true); return; }
            bytes ih(h + 28, 20), pid(h + 48, 20);
            p->supportsExt = (h[25] & 0x10) != 0; p->supportsDht = (h[27] & 0x01) != 0; p->fastExt = (h[27] & 0x04) != 0;
            if (pid == g_peerId) { if (!p->incoming && p->t) { auto c = p->t->cands.find(p->addr); if (c != p->t->cands.end()) c->second.banned = true; } p->gotHs = true; KillPeer(p); return; } // connected to ourselves
            if (p->incoming) {
                Torrent* t = FindTorrentIh(ih);
                bool active = t && (t->state == TS_DOWNLOADING || t->state == TS_SEEDING || t->state == TS_METADATA);
                if (!active || (int)t->peers.size() >= g_set.maxPeersPerTorrent + 10) { KillPeer(p); return; }
                p->t = t; t->peers.push_back(p); if (ih != t->ih) p->hsIh = ih; // came through the v2 swarm: answer with the same hash
                if (t->hasMeta) p->bits.assign(t->numPieces, false);
                SendHandshake(p); g_incomingSeen = true;
            } else if (ih != PeerIh(p) && !(IhIs(p->t, ih) && !ForeignSwarm(p))) { KillPeer(p, true); return; }
            p->peerId = pid; p->gotHs = true; pos += 68;
            AfterHandshake(p);
            continue;
        }
        if (in.size() - pos < 4) break;
        uint32_t len = RdU32(in.data() + pos);
        if (len > 4 * 1024 * 1024) { KillPeer(p, true); return; }
        if (in.size() - pos - 4 < len) break;
        if (!HandleMessage(p, in.data() + pos + 4, len)) return;
        if (p->outbuf.size() > MAXOUT) { KillPeer(p); return; } // asks and asks but never reads the answers
        pos += 4 + len;
    }
    if (pos) in.erase(0, pos);
}

// --------------------------------------------------------------- uploads
static void ServeUploads(Peer* p) {
    Torrent* t = p->t; if (!t || !t->hasMeta || p->dead || !p->handshook) return;
    if (p->amChoking && p->theirs.empty()) return; // while choked only allowed-fast requests are queued
    int ulLimit = CurUlLimit();
    while (!p->theirs.empty() && p->outbuf.size() < 256 * 1024) {
        Req r = p->theirs.front();
        if (ulLimit > 0 && g_ulTokens < r.len) break;
        if (t->ulLimit > 0 && t->ulTokens < r.len) break;
        p->theirs.pop_front();
        bytes b; PutU32(b, (uint32_t)(9 + r.len)); b += (char)7; PutU32(b, r.piece); PutU32(b, r.begin);
        size_t o = b.size(); b.resize(o + r.len);
        if (!DiskIO(t, t->fh, (int64_t)r.piece * t->pieceLen + r.begin, &b[o], r.len, false)) {
            { const char* c = ClassifyIoError(GetLastError()); SetTorrentError(t, !strcmp(c, "disk_io") ? "file_missing" : c, L"Cannot read files \x2014 were they moved or deleted? Use Force recheck."); } return;
        }
        p->outbuf += b;
        p->ul.add(r.len); p->ulTotal += r.len; t->ul.add(r.len); g_ulRate.add(r.len); t->uploaded += r.len; t->sessUp += r.len; g_sessUp += r.len;
        if (ulLimit > 0) g_ulTokens -= r.len; if (t->ulLimit > 0) t->ulTokens -= r.len;
    }
}

// --------------------------------------------------------------- connection management
void AddPeersToTorrent(Torrent* t, const std::vector<Addr>& peers, int source) {
    for (auto& a : peers) {
        if (!a.valid() || IpBlocked(a)) continue;
        if (t->cands.size() > 3000) break;
        auto it = t->cands.find(a); if (it == t->cands.end()) { Candidate c; c.source = source; t->cands[a] = c; if (source >= 0 && source < 6) t->srcPeers[source]++; if (source == 3) g_diag.pexPeers++; else if (source == 4) g_diag.lsdPeers++; }
    }
}

void AddPeersAlt(Torrent* t, const std::vector<Addr>& peers, int source) { // from the v2 swarm of a hybrid torrent: say hello with the v2 hash
    if (t->hyb.size() != 32) return; std::vector<Addr> fresh; for (auto& a : peers) if (!t->cands.count(a)) fresh.push_back(a);
    AddPeersToTorrent(t, fresh, source); for (auto& a : fresh) { auto it = t->cands.find(a); if (it != t->cands.end() && !it->second.lastTry) it->second.altIh = t->hyb.substr(0, 20); }
}

#ifdef BITTI_ANDROID
#define HALF_OPEN_DEFAULT 30
#else
#define HALF_OPEN_DEFAULT 50
#endif
static int TotalPeers() { int n = (int)g_pending.size(); for (auto t : g_torrents) n += (int)t->peers.size(); return n; }

static void TuneSocket(SOCKET s) {
    u_long nb = 1; ioctlsocket(s, FIONBIO, &nb);
    int one = 1; setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (char*)&one, sizeof one); // we batch writes ourselves
    // sockBufKiB (default 0 = OS auto-tuning): explicit receive/send buffer size for peer sockets, all platforms
    { int kb = TuneInt("sockBufKiB", 0, 0, 8192); if (kb > 0) { int big = kb * 1024; setsockopt(s, SOL_SOCKET, SO_RCVBUF, (char*)&big, sizeof big); setsockopt(s, SOL_SOCKET, SO_SNDBUF, (char*)&big, sizeof big); } }
#if 0
    // Linux harness: large explicit buffers. (On Windows we leave SO_RCVBUF/SO_SNDBUF unset on purpose:
    // setting them disables receive-window auto-tuning and ideal-send-backlog, which scale far higher.)
    // Linux/Android: by default leave the buffers alone so the kernel's receive/send auto-tuning can grow them (a fixed value is capped by net.core.rmem_max and
    // switches auto-tuning off). "sockBufKiB" (settings.set) forces a fixed size for experiments.
#endif
}
static void ConnectPeer(Torrent* t, const Addr& a, bool encrypt, bool viaUtp) {
    if (IpBlocked(a) || NetBlocked()) return;
    t->connTry++; g_diag.connTry++;
    bool viaProxy = NetProxyPeers();
    if (viaProxy) viaUtp = false; // uTP cannot be tunnelled through a SOCKS5/HTTP proxy
    if (viaUtp && g_set.utp && UtpSockFor(a)) {
        UtpConn* u = UtpConnect(a); if (!u) return;
        DBG("utp connect %s enc=%d", ToUtf8(a.str()).c_str(), (int)encrypt);
        Peer* p = new Peer; p->utp = u; p->addr = a; p->t = t; p->connecting = true; p->started = p->lastRecv = p->lastSend = NowMs(); p->mseTried = encrypt;
        { auto ci = t->cands.find(a); if (ci != t->cands.end() && !ci->second.altIh.empty()) p->hsIh = ci->second.altIh; }
        t->peers.push_back(p); return;
    }
    sockaddr_storage pxa; int pxl = 0; bool px6 = false;
    if (viaProxy && !NetProxyEndpoint(pxa, pxl, px6)) return;
    bool fam6 = viaProxy ? px6 : a.is6;
    SOCKET s = socket(fam6 ? AF_INET6 : AF_INET, SOCK_STREAM, IPPROTO_TCP); if (s == INVALID_SOCKET) return;
    TuneSocket(s);
    if (!NetBindLocal(s, fam6)) { closesocket(s); return; }
    int r;
    if (viaProxy) r = connect(s, (sockaddr*)&pxa, pxl);
    else if (a.is6) { sockaddr_in6 sa = a.sa6(); r = connect(s, (sockaddr*)&sa, sizeof sa); }
    else { sockaddr_in sa = a.sa(); r = connect(s, (sockaddr*)&sa, sizeof sa); }
    if (r == SOCKET_ERROR && WSAGetLastError() != WSAEWOULDBLOCK) { closesocket(s); return; }
    DBG("connect %s enc=%d", ToUtf8(a.str()).c_str(), (int)encrypt);
    Peer* p = new Peer; p->s = s; p->addr = a; p->t = t; p->connecting = true; p->started = p->lastRecv = p->lastSend = NowMs();
    { auto ci = t->cands.find(a); if (ci != t->cands.end() && !ci->second.altIh.empty()) p->hsIh = ci->second.altIh; }
    p->mseTried = encrypt; p->px = viaProxy ? -1 : 0; // -1: TCP to the proxy in progress
    t->peers.push_back(p);
}

static bool IsActiveState(TState s);
bool RtcAttachPeer(Torrent* t, SOCKET s, const Addr& a) {
    if (!IsActiveState(t->state) || (int)t->peers.size() >= g_set.maxPeersPerTorrent + 10 || TotalPeers() >= g_set.maxPeersGlobal || IpBlocked(a) || NetBlocked()) return false;
    Peer* p = new Peer; p->s = s; p->addr = a; p->t = t; p->rtc = true; p->encrypted = true; // DTLS underneath, so no MSE on top
    p->started = p->lastRecv = p->lastSend = p->connectedAt = NowMs(); if (t->hasMeta) p->bits.assign(t->numPieces, false);
    t->peers.push_back(p); SendHandshake(p); return true;
}

// cap: most new connections this call may start (ConnectRound gives every active torrent a small guaranteed share before anyone takes the rest)
static void ManageConnections(Torrent* t, int& halfOpenBudget, int cap) {
    bool complete = IsComplete(t);
    int want = g_set.maxPeersPerTorrent; if (complete) want = std::min(want, 40);
    int cur = (int)t->peers.size();
    if (cur >= want || halfOpenBudget <= 0 || TotalPeers() >= g_set.maxPeersGlobal) return;
    std::set<Addr> connected; for (auto p : t->peers) { connected.insert(p->addr); if (p->listenPort) { Addr q = p->addr; q.port = p->listenPort; connected.insert(q); } }
    u64 now = NowMs(); int started = 0;
    // ramp up fast while the torrent has few peers; called every 250 ms
    int maxNew = std::min(std::min(want - cur, (cur < 30 || t->activeSecs < 60) ? 16 : 6), cap);
    typedef std::map<Addr, Candidate>::iterator CIt;
    // candidate order: peer-reputation sorted, cached (sorting up to 3000 candidates on every 250 ms call was the main per-pass cost, T6); rebuilt when candidates change or after 3 s
    if (t->connOrderN != t->cands.size() || now - t->connOrderAt > 3000 || t->connOrder.empty()) {
        t->connOrder.clear(); t->connOrder.reserve(t->cands.size());
        for (CIt it = t->cands.begin(); it != t->cands.end(); ++it) t->connOrder.push_back(it);
        if (RepEnabled() && t->connOrder.size() > 1) { std::vector<std::pair<double, CIt>> sc; sc.reserve(t->connOrder.size()); for (auto it : t->connOrder) sc.push_back({ RepScore(it->first), it }); std::stable_sort(sc.begin(), sc.end(), [](const std::pair<double, CIt>& a, const std::pair<double, CIt>& b) { return a.first > b.first; }); for (size_t i = 0; i < sc.size(); i++) t->connOrder[i] = sc[i].second; }
        t->connOrderAt = now; t->connOrderN = t->cands.size();
    }
    bool lonely = t->cands.size() <= 20; if (lonely) for (auto p : t->peers) if (p->handshook && !p->dead) { lonely = false; break; }
    for (int pass = 0; pass < 3 && started < maxNew && halfOpenBudget > 0; pass++) {
        for (auto itc : t->connOrder) {
            auto& kv = *itc;
            if (started >= maxNew || halfOpenBudget <= 0) break;
            Candidate& c = kv.second; if (RepEnabled() && RepScore(kv.first) < -8) { c.banned = true; continue; } if (c.banned || c.fails >= (lonely ? 7 : 3) || connected.count(kv.first)) continue;
            if (pass == 0 && !(c.worked || c.source == 0 || c.source == 4 || (c.pexFlags & 0x10))) continue; // peers that worked before / LAN / PEX-reachable first
            if (pass == 1 && c.lastTry) continue; // then never-tried
            if (c.lastTry && now - c.lastTry < (lonely ? 6000ULL << std::min(c.fails, 4) : (u64)60000 * std::max(c.fails, 1))) continue; // nobody else to ask: 6 s, 12 s, 24 s ... instead of a minute
            if (IpBlocked(kv.first)) { c.banned = true; continue; }
            static const bool testUtp = getenv("BITTI_TEST_UTP") != nullptr; // test hook: every outgoing connection over uTP
            c.lastTry = now; ConnectPeer(t, kv.first, g_set.encryption == 2 || (g_set.encryption == 1 && (c.mode == 0 || NetHostile())), c.utp || testUtp); started++; halfOpenBudget--; // on a watched path, lead with the encrypted handshake to dodge DPI (plaintext peers are still accepted)
        }
    }
}

static void Choke(Torrent* t) {
    std::vector<Peer*> v;
    for (auto p : t->peers) if (p->handshook && !p->dead && p->peerInterested && !p->seed) v.push_back(p);
    bool seeding = t->state == TS_SEEDING;
    std::sort(v.begin(), v.end(), [&](Peer* a, Peer* b) { return seeding ? a->ul.rate > b->ul.rate : a->dl.rate > b->dl.rate; });
    u64 now = NowMs();
    if (!t->optimistic || now - t->lastOptimistic > 30000) {
        std::vector<Peer*> choked; for (auto p : v) if (p->amChoking) { choked.push_back(p); if (now - p->started < 60000) { choked.push_back(p); choked.push_back(p); } } // new peers 3x as likely
        t->optimistic = choked.empty() ? nullptr : choked[Rand32() % choked.size()]; t->lastOptimistic = now;
    }
    int slots = std::max(1, g_set.uploadSlots); int n = 0; // regular slots; the optimistic unchoke is an extra slot
    std::set<Peer*> unchoke;
    for (auto p : v) { if (n < slots) { unchoke.insert(p); n++; } }
    if (t->optimistic) unchoke.insert(t->optimistic);
    for (auto p : t->peers) {
        if (!p->handshook || p->dead) continue;
        bool u = unchoke.count(p) > 0;
        if (u && p->amChoking) { p->amChoking = false; SendMsg(p, 1); p->lastUnchoke = now; }
        else if (!u && !p->amChoking) { p->amChoking = true; SendMsg(p, 0); RejectQueued(p, true); }
    }
}

static void Disconnect(Torrent* t) {
    for (auto p : t->peers) KillPeer(p); // partial pieces stay in memory (and are persisted with the resume data)
}

// partial pieces saved in the resume data: read the flushed blocks back from disk
static void RestoreParts(Torrent* t) {
    DBG("RestoreParts n=%d", (int)t->resumeParts.size());
    if (!t->hasMeta || t->resumeParts.empty()) return;
    std::map<int, std::vector<uint8_t>> rp; rp.swap(t->resumeParts);
    for (auto& kv : rp) {
        int idx = kv.first; const std::vector<uint8_t>& bm = kv.second;
        if (idx < 0 || idx >= t->numPieces || t->have[idx] || t->writing[idx] || !t->pprio[idx] || t->parts.count(idx)) continue;
        if (g_partBytes + t->pieceLen > 192LL * 1024 * 1024) break;
        NewPart(t, idx); PartPiece& pp = t->parts[idx]; bool ok = true; int b = 0;
        auto bit = [&](int k) { return k / 8 < (int)bm.size() && (bm[k / 8] & (0x80 >> (k % 8))); };
        while (b < pp.nblocks && ok) {
            if (!bit(b)) { b++; continue; }
            int e = b; while (e < pp.nblocks && bit(e)) e++;
            size_t from = (size_t)b * BLOCK, to = std::min<size_t>((size_t)e * BLOCK, pp.buf.size());
            if (!DiskIO(t, t->fh, (int64_t)idx * t->pieceLen + (int64_t)from, (char*)&pp.buf[from], (int64_t)(to - from), false)) { ok = false; break; }
            for (int k = b; k < e; k++) { pp.st[k] = 2; pp.flushed[k] = 1; pp.recv++; pp.open--; }
            b = e;
        }
        DBG("restore piece=%d ok=%d recv=%d", idx, (int)ok, pp.recv);
        if (!ok || pp.recv == 0) { ErasePart(t, idx); continue; }
        if (pp.recv == pp.nblocks) PieceCompleted(t, idx);
    }
}

// speed doctor: the one thing that holds this download back in this second (1 limit, 2 disk, 3 no peers, 4 peers have nothing we need, 5 choked, 6 remote upload speed, 7 starting)
int CoreSpeedCause(Torrent* t) {
    int dl = CurDlLimit(); if (dl > 0 && g_dlRate.rate >= dl * 1024.0 * 0.85) return 1; if (t->dlLimit > 0 && t->dl.rate >= t->dlLimit * 1024.0 * 0.85) return 1;
    if (g_partBytes + DiskQueuedBytes() + t->pieceLen > 256LL * 1024 * 1024) return 2;
    int live = 0, useful = 0, open = 0, asking = 0; for (auto p : t->peers) if (p->handshook && !p->dead) { live++; if (p->interesting > 0) { useful++; if (!p->peerChoking) { open++; if (!p->out.empty()) asking++; } } }
    for (auto& w : t->webSeeds) if (w.active > 0) return 6;
    if (!live) return 3; if (!useful) return 4; if (!open) return 5; return asking ? 6 : 7;
}
int64_t CorePieceSize(Torrent* t, int i) { return PieceSize(t, i); }
void CoreInjectPiece(Torrent* t, int idx, std::vector<uint8_t>&& data, const bytes& spec) { // a verified piece from outside the swarm takes the normal hash-and-write path
    auto it = t->parts.find(idx); if (it != t->parts.end()) ErasePart(t, it);
    t->downloaded += (int64_t)data.size(); InsightPieceData(t, idx, data); t->writing[idx] = 1; t->writingCnt++; t->diskPending++; t->diskCloseSent = false; t->pickDirty = true;
    DiskPost(t->id, DJ_PIECE, GetStorage(t), idx, (int64_t)idx * t->pieceLen, std::move(data), spec);
}
static bool IsActiveState(TState s) { return s == TS_DOWNLOADING || s == TS_SEEDING || s == TS_METADATA; }

// dependency chains: a torrent with startAfter waits until that torrent has completed (or been removed)
static bool DepPending(Torrent* t) {
    if (!t->startAfter || t->forceStart) return false;
    Torrent* d = FindTorrent(t->startAfter); if (!d || d->removeReq) { t->startAfter = 0; return false; }
    if (d->hasMeta && d->wantedMissing == 0) { t->startAfter = 0; return false; } // finished: the link is spent
    return true;
}
static void UpdateState(Torrent* t) {
    if (t->state == TS_CHECKING || t->removeReq) return;
    if (t->state == TS_ERROR) { if (t->wasActive) { Disconnect(t); } return; }
    TState ns;
    if (t->userPaused || t->moving || g_dataBlock || t->driveAway || NetBlocked()) ns = TS_PAUSED;
    else if (!t->hasMeta || t->needLayers) ns = TS_METADATA;
    else if (IsComplete(t)) {
        double ratio = t->downloaded > 0 ? (double)t->uploaded / std::max<int64_t>(t->downloaded, 1) : (double)t->uploaded / std::max<int64_t>(t->wantedSize(), 1);
        if (!t->ignoreRatio && (t->finishedStop || (g_set.seedRatio > 0 && ratio >= g_set.seedRatio && !t->forceStart) || (SeedTimeExceeded(t) && !t->forceStart))) { ns = TS_DONE; t->finishedStop = true; }
        else ns = TS_SEEDING;
    } else ns = TS_DOWNLOADING;
    t->state = ns;
}

static void ApplyQueue() {
    // order downloading torrents by queue position; only maxActiveDownloads may run
    std::vector<Torrent*> dls;
    for (auto t : g_torrents) {
        if (t->removeReq) continue;
        UpdateState(t);
        if (t->state == TS_DOWNLOADING || t->state == TS_METADATA || t->state == TS_QUEUED) { if (DepPending(t) || (t->state != TS_METADATA && SpaceHold(t))) { t->state = TS_QUEUED; continue; } dls.push_back(t); }
    }
    std::sort(dls.begin(), dls.end(), [](Torrent* a, Torrent* b) { return a->queuePos < b->queuePos; });
    int active = 0;
    u64 now = NowMs();
    for (auto t : dls) {
        // stalled torrents (active > 60 s, < 2 KiB/s) keep running but don't hold a download slot
        bool slow = t->wasActive && t->activeSince && now - t->activeSince > 60000 && t->dl.rate < 2048;
        if (t->forceStart || g_set.maxActiveDownloads <= 0 || active < g_set.maxActiveDownloads || (slow && t->wasActive)) { if (!t->forceStart && !slow) active++; }
        else t->state = TS_QUEUED;
    }
    for (auto t : g_torrents) {
        if (t->removeReq) continue;
        bool act = IsActiveState(t->state);
        if (act && !t->wasActive) {
            for (auto& tr : t->trackers) { tr.next = 0; tr.startedSent = false; tr.fails = 0; }
            t->lastDht = 0; t->lastLsd = 0; t->activeSince = NowMs(); t->zeroSince = 0;
            for (auto& kv : t->cands) if (!kv.second.banned && (kv.second.worked || kv.second.lastTry == 0)) { kv.second.lastTry = 0; kv.second.fails = 0; } // resumed: go straight back to the peers that worked
            RestoreParts(t);
        } else if (!act && t->wasActive) {
            if (t->state != TS_CHECKING) for (size_t i = 0; i < t->trackers.size(); i++) if (t->trackers[i].startedSent) StartAnnounce(t, (int)i, "stopped");
            Disconnect(t); CloseFiles(t->fh); SaveResume(t); DiskClose(t);
        }
        t->wasActive = act;
    }
}

// --------------------------------------------------------------- socket I/O
static void DoRead(Peer* p, int allowance) {
    static char buf[256 * 1024]; int want = std::min<int>((int)sizeof buf, std::max(allowance, 1));
    int n;
    if (p->utp) {
        n = UtpRecv(p->utp, buf, want);
        if (n == -1) return;
        if (n <= 0) { KillPeer(p, n < 0 && !p->handshook); return; }
    } else {
        n = recv(p->s, buf, want, 0);
        if (n == 0) { KillPeer(p); return; }
        if (n < 0) { int e = WSAGetLastError(); if (e != WSAEWOULDBLOCK) KillPeer(p); return; }
    }
    p->lastRecv = NowMs();
    if (p->px > 0) {
        int pr = ProxyFeed(p, buf, n); DBG("proxy feed n=%d -> %d px=%d out=%zu", n, pr, p->px, p->outbuf.size());
        if (pr < 0) { KillPeer(p, true); return; }
        if (pr == 1) { p->pxIn.clear(); if (p->mseTried) MseStartOutgoing(p); else SendHandshake(p); }
        return;
    }
    if (p->mse) { if (!MseOnData(p, buf, n)) { KillPeer(p); return; } }
    else if (p->encIn) { p->encIn->crypt(buf, n); p->inbuf.append(buf, n); }
    else {
        p->inbuf.append(buf, n);
        if (p->incoming && !p->plainDecided) {
            // incoming: plaintext BT handshake or an MSE key exchange?
            const bytes& in = p->inbuf; bool plain = false, enc = false;
            if ((uint8_t)in[0] != 19) enc = true;
            else if (in.size() >= 20) { if (memcmp(in.data() + 1, "BitTorrent protocol", 19) == 0) plain = true; else enc = true; }
            if (plain) { p->plainDecided = true; if (g_set.encryption >= 2) { KillPeer(p); return; } }
            else if (enc) {
                p->plainDecided = true; if (g_set.encryption <= 0) { KillPeer(p); return; }
                MseStartIncoming(p); if (!MseOnData(p, nullptr, 0)) { KillPeer(p); return; }
            } else return; // need more bytes
        }
    }
    if (CurDlLimit() > 0) g_dlTokens -= n;
    if (p->t && p->t->dlLimit > 0) p->t->dlTokens -= n;
    if (p->inbuf.size() > 8 * 1024 * 1024) { KillPeer(p); return; }
    ProcessInput(p);
}
static void DoWrite(Peer* p) {
    if (p->outbuf.empty()) return;
    MseFlushOut(p);
    if (p->utp) {
        int k = UtpSend(p->utp, p->outbuf.data(), (int)std::min<size_t>(p->outbuf.size(), 256 * 1024));
        if (k < 0) { KillPeer(p, !p->handshook); return; }
        if (k == 0) return;
        p->outbuf.erase(0, k); p->encPos -= std::min<size_t>(p->encPos, (size_t)k); p->lastSend = NowMs(); return;
    }
    int n = send(p->s, p->outbuf.data(), (int)std::min<size_t>(p->outbuf.size(), 1024 * 1024), 0);
    if (n < 0) { if (WSAGetLastError() != WSAEWOULDBLOCK) KillPeer(p); return; }
    p->outbuf.erase(0, n); p->encPos -= std::min<size_t>(p->encPos, (size_t)n); p->lastSend = NowMs();
}

void PostExtraPeers(int tid, const std::vector<Addr>& peers, int source) { EnterCriticalSection(&g_rcs); g_extraPeers.push_back({ tid * 8 + source, peers }); LeaveCriticalSection(&g_rcs); }
static void ProcessAnnounceResults() {
    std::vector<AnnounceResult> res; std::vector<std::pair<int, std::vector<Addr>>> extra;
    EnterCriticalSection(&g_rcs); res.swap(g_results); extra.swap(g_extraPeers); LeaveCriticalSection(&g_rcs);
    for (auto& e : extra) { Torrent* t = FindTorrent(e.first / 8); if (t && IsActiveState(t->state)) AddPeersToTorrent(t, e.second, e.first % 8); }
    for (auto& r : res) {
        Torrent* t = FindTorrent(r.tid); if (!t) continue;
        if (r.alt) { if (r.ok && IsActiveState(t->state)) AddPeersAlt(t, r.peers, 1); continue; } // never touches the tracker's own status line
        for (auto& tr : t->trackers) {
            if (tr.url != r.url) continue;
            tr.busy = false;
            if (r.ok) {
                tr.working = true; tr.fails = 0; tr.status = r.msg.empty() ? L"Working" : r.msg;
                tr.interval = std::max(60, std::min(r.interval > 0 ? r.interval : 1800, 3600)); tr.seeds = r.seeds; tr.leechers = r.leechers; tr.peersGot = (int)r.peers.size();
                tr.next = NowMs() + (u64)tr.interval * 1000; tr.lastOk = NowMs();
                tr.minInterval = r.minInterval > 0 ? std::min(r.minInterval, tr.interval) : std::min(tr.interval, 300);
                DBG("announce ok peers=%d", (int)r.peers.size());
                if (IsActiveState(t->state)) AddPeersToTorrent(t, r.peers, 1);
            } else {
                tr.working = false; tr.fails++; tr.status = r.msg;
                tr.next = NowMs() + (u64)std::min(30 * (1 << std::min(tr.fails, 6)), 3600) * 1000; // retry backoff 60 s, 2 min, 4 min ... capped at 1 h
            }
        }
    }
}

// --------------------------------------------------------------- move storage
struct MoveJob { Torrent* t; std::vector<std::wstring> src, dst; std::vector<std::wstring> oldDirs; std::wstring newDir; };
static bool CopyFileChunked(const std::wstring& a, const std::wstring& b, int64_t& done, int64_t total, Torrent* t) {
    HANDLE in = CreateFileW(a.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (in == INVALID_HANDLE_VALUE) return false;
    HANDLE out = CreateFileW(b.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) { CloseHandle(in); return false; }
    std::vector<char> buf(1 << 20); bool ok = true;
    for (;;) {
        if (t->moveCancel) { ok = false; break; }
        DWORD rd = 0; if (!ReadFile(in, buf.data(), (DWORD)buf.size(), &rd, nullptr)) { ok = false; break; }
        if (rd == 0) break;
        DWORD wr = 0; if (!WriteFile(out, buf.data(), rd, &wr, nullptr) || wr != rd) { ok = false; break; }
        done += rd; t->moveProgress = total ? (double)done / total : 1.0;
    }
    if (ok) FlushFileBuffers(out);
    CloseHandle(in); CloseHandle(out);
    if (!ok) DeleteFileW(b.c_str());
    return ok;
}
static DWORD WINAPI MoveThread(LPVOID arg) {
    MoveJob* j = (MoveJob*)arg; Torrent* t = j->t;
    int64_t total = 0, done = 0; std::wstring err;
    std::vector<bool> exists(j->src.size(), false);
    for (size_t i = 0; i < j->src.size(); i++) {
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (GetFileAttributesExW(j->src[i].c_str(), GetFileExInfoStandard, &fa)) { exists[i] = true; total += ((int64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow; }
        if (exists[i] && GetFileAttributesW(j->dst[i].c_str()) != INVALID_FILE_ATTRIBUTES && err.empty()) err = L"Move failed: the destination already contains " + j->dst[i];
    }
    std::vector<size_t> moved;
    for (size_t i = 0; i < j->src.size() && err.empty(); i++) {
        if (!exists[i]) continue;
        if (t->moveCancel) { err = L"Move cancelled"; break; }
        size_t sl = j->dst[i].find_last_of(L'\\'); if (sl != std::wstring::npos) MakeDirs(j->dst[i].substr(0, sl));
        WIN32_FILE_ATTRIBUTE_DATA fa; GetFileAttributesExW(j->src[i].c_str(), GetFileExInfoStandard, &fa);
        int64_t sz = ((int64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
        if (MoveFileExW(j->src[i].c_str(), j->dst[i].c_str(), MOVEFILE_WRITE_THROUGH)) { done += sz; t->moveProgress = total ? (double)done / total : 1.0; moved.push_back(i); continue; }
        // different volume (or rename refused): copy, then delete the source
        if (CopyFileChunked(j->src[i], j->dst[i], done, total, t)) { DeleteFileW(j->src[i].c_str()); moved.push_back(i); continue; }
        DWORD e = GetLastError(); wchar_t m[64]; swprintf(m, 64, L" (error %lu)", (unsigned long)e);
        err = t->moveCancel ? L"Move cancelled" : L"Move failed on " + j->src[i] + m;
    }
    if (!err.empty()) { // roll back what was already moved so the data stays in one place
        for (size_t k : moved) {
            if (!MoveFileExW(j->dst[k].c_str(), j->src[k].c_str(), MOVEFILE_WRITE_THROUGH)) { int64_t d2 = 0; if (CopyFileChunked(j->dst[k], j->src[k], d2, 0, t)) DeleteFileW(j->dst[k].c_str()); }
        }
    } else {
        for (auto& d : j->oldDirs) RemoveDirectoryW(d.c_str()); // only succeeds when empty
    }
    Lock l;
    t->moving = false; t->moveProgress = err.empty() ? 1.0 : 0.0;
    if (err.empty()) { t->saveDir = j->newDir; t->storage.reset(); PushEvent(L"Move complete", t->name); }
    else { t->error = err; t->state = TS_ERROR; PushEvent(L"Move failed", t->name + L": " + err); }
    t->dirty = true; SaveResume(t);
    CloseHandle(t->moveThread); t->moveThread = nullptr;
    delete j; return 0;
}
// engine thread: once the torrent is idle (no peers, no queued writes) start the worker
static void StartMoveIfReady(Torrent* t) {
    if (!t->moving || t->moveThread || t->checkThread || t->diskPending > 0 || t->wasActive) return;
    if (!t->hasMeta) { t->saveDir = t->moveDest; t->storage.reset(); t->moving = false; SaveResume(t); return; }
    CloseFiles(t->fh);
    MoveJob* j = new MoveJob; j->t = t; j->newDir = t->moveDest;
    std::wstring nb = t->moveDest; if (!nb.empty() && nb.back() != L'\\') nb += L'\\'; if (t->multi) nb += t->name + L"\\";
    std::set<std::wstring> dirs;
    for (size_t i = 0; i < t->files.size(); i++) {
        if (t->files[i].pad) continue;
        j->src.push_back(FilePath(t, (int)i)); j->dst.push_back(LongPath(nb + t->files[i].path));
        std::wstring rel = t->files[i].path; size_t sl = 0;
        while ((sl = rel.find(L'\\', sl)) != std::wstring::npos) { dirs.insert(rel.substr(0, sl)); sl++; }
    }
    std::wstring ob = t->saveDir; if (!ob.empty() && ob.back() != L'\\') ob += L'\\'; if (t->multi) ob += t->name + L"\\";
    std::vector<std::wstring> dv(dirs.begin(), dirs.end());
    std::sort(dv.begin(), dv.end(), [](const std::wstring& x, const std::wstring& y) { return x.size() > y.size(); }); // deepest first
    for (auto& d : dv) j->oldDirs.push_back(LongPath(ob + d));
    if (t->multi) j->oldDirs.push_back(LongPath(ob.substr(0, ob.size() - 1)));
    t->moveCancel = false;
    t->moveThread = CreateThread(nullptr, 0, MoveThread, j, 0, nullptr);
    if (!t->moveThread) { t->moving = false; t->error = L"Move failed: cannot start worker"; delete j; }
}
bool eng::MoveStorage(int id, const std::wstring& dirIn) {
    Lock l; Torrent* t = FindTorrent(id); if (!t || t->moving || t->checkThread || t->state == TS_CHECKING) return false;
    std::wstring d = dirIn; while (d.size() > 3 && (d.back() == L'\\' || d.back() == L'/')) d.pop_back();
    if (d.empty()) return false;
    std::wstring cur = t->saveDir; while (cur.size() > 3 && (cur.back() == L'\\' || cur.back() == L'/')) cur.pop_back();
    if (_wcsicmp(cur.c_str(), d.c_str()) == 0) return true;
    if (t->state == TS_ERROR) { t->error.clear(); t->state = TS_PAUSED; }
    t->moving = true; t->moveDest = d; t->moveProgress = 0; t->dirty = true;
    return true;
}

// --------------------------------------------------------------- web seeds (BEP 19, GetRight style url-list)
struct WsSeg { std::string url; int64_t from, len; size_t bufOff; bool pad; };
// one HTTP job = a run of consecutive pieces (WP2: multi-piece ranges, up to `webSeedRangeKiB`, default 4 MiB); a seed keeps `webSeedPipeline` (default 4) jobs in flight on a few keep-alive connections
struct WsJob { int tid, ws, first, np, tag; std::vector<WsSeg> segs; int64_t total; };
struct WsResult { int tid, ws, first, np, tag; bool ok; std::wstring err; bytes data; int64_t okBytes, total; };
static std::vector<WsResult> g_wsResults; static int g_wsTag = 1;
static void AddWebSeed(Torrent* t, const std::string& u) {
    if (u.compare(0, 7, "http://") && u.compare(0, 8, "https://")) return;
    for (auto& w : t->webSeeds) if (w.url == u) return;
    if (t->webSeeds.size() >= 16) return;
    WebSeed w; w.url = u; w.status = L"Idle"; t->webSeeds.push_back(w);
}
static void WebSeedCounts(Torrent* t, int& n, int& act, int64_t& by, double& rate) { n = (int)t->webSeeds.size(); act = 0; by = 0; rate = 0; for (auto& w : t->webSeeds) { if (w.active) act++; by += w.bytes; rate += w.dl.rate; } }
static std::string WsFileUrl(Torrent* t, const std::string& base, size_t fi) {
    std::string u = base;
    if (!t->multi) { if (!u.empty() && u.back() == '/') u += UrlEncode(ToUtf8(t->name)); return u; }
    if (u.empty() || u.back() != '/') u += '/';
    u += UrlEncode(ToUtf8(t->name));
    std::wstring rel = t->files[fi].path; size_t a = 0;
    for (;;) { size_t b = rel.find(L'\\', a); u += "/" + UrlEncode(ToUtf8(rel.substr(a, b == std::wstring::npos ? std::wstring::npos : b - a))); if (b == std::wstring::npos) break; a = b + 1; }
    return u;
}
static DWORD WINAPI WebSeedThread(LPVOID arg) {
    WsJob* j = (WsJob*)arg; WsResult r; r.tid = j->tid; r.ws = j->ws; r.first = j->first; r.np = j->np; r.tag = j->tag; r.ok = true; r.okBytes = 0; r.total = j->total;
    r.data.assign((size_t)j->total, 0);
    for (auto& sg : j->segs) { // segments are contiguous and in order, so okBytes is the length of the verified-delivered prefix
        if (sg.len <= 0) continue;
        if (sg.pad) { r.okBytes = (int64_t)sg.bufOff + sg.len; continue; }
        bytes part; std::wstring err;
        if (!g_running || !HttpFetchRange(sg.url, sg.from, sg.len, part, err)) { r.ok = false; r.err = err; break; }
        memcpy(&r.data[sg.bufOff], part.data(), (size_t)sg.len); r.okBytes = (int64_t)sg.bufOff + sg.len;
    }
    if (r.okBytes == 0) r.data.clear();
    { EnterCriticalSection(&g_rcs); g_wsResults.push_back(std::move(r)); LeaveCriticalSection(&g_rcs); }
    delete j; return 0;
}
static void ReleaseWsPart(Torrent* t, int idx, int tag) {
    auto it = t->parts.find(idx); if (it == t->parts.end() || it->second.wsTag != tag) return;
    PartPiece& pp = it->second; pp.wsTag = 0; pp.wsIdx = -1;
    for (int b = 0; b < pp.nblocks; b++) if (pp.st[b] == 1) { if (pp.reqCnt[b] > 0) pp.reqCnt[b]--; if (pp.reqCnt[b] == 0) { pp.st[b] = 0; pp.open++; } }
    if (pp.recv == 0 && pp.open == pp.nblocks) ErasePart(t, it);
}
static void WebSeedSchedule(Torrent* t) {
    if (t->webSeeds.empty() || !t->hasMeta || t->state != TS_DOWNLOADING) return;
    u64 now = NowMs();
    // a request that has not answered for 3 minutes gives its pieces back (the thread's late answer is then dropped)
    { std::vector<std::pair<int, int>> stale; for (auto& kv : t->parts) if (kv.second.wsTag && now > kv.second.last && now - kv.second.last > 180000) stale.push_back({ kv.first, kv.second.wsTag }); for (auto& sp : stale) ReleaseWsPart(t, sp.first, sp.second); }
    const int pipeline = TuneInt("webSeedPipeline", 4, 1, 8), maxSeeds = TuneInt("webSeedConns", 4, 1, 8);
    const int64_t target = (int64_t)TuneInt("webSeedRangeKiB", 4096, 256, 16384) * 1024, inflightCap = 64LL << 20;
    int64_t inflightAll = 0; int seedsBusy = 0; for (auto& w : t->webSeeds) { inflightAll += w.inflight; if (w.active) seedsBusy++; }
    int wLo = -1; if (t->stFile >= 0 && t->pieceLen > 0 && now - t->stAt < 20000) wLo = (int)(t->stPos / t->pieceLen); // streaming: fetch ahead of the playback position
    auto cand = [&](int i) { return t->pprio[i] && !t->have[i] && !t->writing[i] && !t->parts.count(i); };
    for (size_t w = 0; w < t->webSeeds.size(); w++) {
        WebSeed& ws = t->webSeeds[w];
        if (ws.retryAt && now < ws.retryAt) continue;
        if (ws.active == 0 && seedsBusy >= maxSeeds) continue; // at most `maxSeeds` seeds work at the same time (libtorrent: max_web_seed_connections 3)
        while (ws.active < pipeline) {
            if (g_partBytes + DiskQueuedBytes() + std::max<int64_t>(target, t->pieceLen) > 256LL * 1024 * 1024 || inflightAll >= inflightCap) return;
            int first = -1;
            if (wLo >= 0) for (int i = wLo; i < t->numPieces && first < 0; i++) if (cand(i)) first = i; // sequential from the playback window
            if (first < 0) { // pieces no peer has are the most valuable; otherwise the first wanted piece (sequential reads are ideal for HTTP)
                for (int i = 0; i < t->numPieces; i++) if (cand(i)) { if (first < 0) first = i; if (t->avail[i] == 0) { first = i; break; } }
            }
            if (first < 0) return;
            int np = 0; int64_t total = 0;
            while (first + np < t->numPieces && cand(first + np) && (np == 0 || total + PieceSize(t, first + np) <= std::max<int64_t>(target, t->pieceLen))) { total += PieceSize(t, first + np); np++; }
            if (np == 0) return;
            int tag = g_wsTag++;
            for (int k = 0; k < np; k++) { NewPart(t, first + k); PartPiece& pp = t->parts[first + k]; for (int b = 0; b < pp.nblocks; b++) { pp.st[b] = 1; pp.reqCnt[b] = 1; } pp.open = 0; pp.wsTag = tag; pp.wsIdx = (int)w; }
            WsJob* j = new WsJob; j->tid = t->id; j->ws = (int)w; j->first = first; j->np = np; j->tag = tag; j->total = total;
            int64_t off = (int64_t)first * t->pieceLen, end = off + total;
            for (size_t fi = 0; fi < t->files.size(); fi++) {
                const FileEnt& f = t->files[fi]; if (f.off + f.len <= off || f.len == 0) continue; if (f.off >= end) break;
                int64_t a = std::max(off, f.off), b = std::min(end, f.off + f.len);
                WsSeg sg; sg.url = WsFileUrl(t, ws.url, fi); sg.from = a - f.off; sg.len = b - a; sg.bufOff = (size_t)(a - off); sg.pad = f.pad; j->segs.push_back(sg);
            }
            HANDLE h = CreateThread(nullptr, 64 * 1024, WebSeedThread, j, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
            if (!h) { delete j; for (int k = 0; k < np; k++) ReleaseWsPart(t, first + k, tag); return; }
            CloseHandle(h); if (ws.active == 0) seedsBusy++; ws.active++; ws.inflight += total; inflightAll += total; ws.status = L"Downloading";
        }
    }
}
static void ProcessWebSeedResults() {
    std::vector<WsResult> res; EnterCriticalSection(&g_rcs); res.swap(g_wsResults); LeaveCriticalSection(&g_rcs);
    for (auto& r : res) {
        Torrent* t = nullptr; for (auto x : g_torrents) if (x->id == r.tid) t = x;
        if (!t || r.ws >= (int)t->webSeeds.size()) continue;
        WebSeed& ws = t->webSeeds[r.ws]; if (ws.active > 0) ws.active--; ws.inflight = std::max<int64_t>(0, ws.inflight - r.total);
        if (!r.ok) {
            u64 wait = 0; { size_t ra = r.err.find(L"Retry-After "); if (ra != std::wstring::npos) wait = (u64)std::min<long>(3600, std::max<long>(1, wcstol(r.err.c_str() + ra + 12, nullptr, 10))) * 1000; }
            if (r.okBytes == 0) { ws.fails++; ws.retryAt = NowMs() + (wait ? wait : (u64)std::min(30000ULL << std::min(ws.fails - 1, 7), 3600000ULL)); }
            ws.status = L"Failed: " + r.err;
        } else { ws.fails = 0; ws.retryAt = 0; if (ws.bad == 0) ws.status = L"Working"; }
        for (int k = 0; k < r.np; k++) {
            int piece = r.first + k; if (piece >= t->numPieces) break;
            int64_t off = (int64_t)k * t->pieceLen, sz = PieceSize(t, piece);
            auto it = t->parts.find(piece); bool mine = it != t->parts.end() && it->second.wsTag == r.tag;
            if (off + sz > r.okBytes) { if (mine) ReleaseWsPart(t, piece, r.tag); continue; } // this piece was not (fully) delivered
            if (!mine || t->have[piece]) { t->wasted += sz; continue; }
            PartPiece& pp = it->second; pp.wsTag = 0; // wsIdx stays: blame for a hash failure
            int newBytes = 0;
            for (int b = 0; b < pp.nblocks; b++) if (pp.st[b] != 2) { size_t o = (size_t)b * BLOCK, l = std::min<size_t>(BLOCK, pp.buf.size() - o); memcpy(&pp.buf[o], &r.data[(size_t)off + o], l); pp.st[b] = 2; pp.recv++; newBytes += (int)l; }
            pp.open = 0;
            ws.bytes += newBytes; ws.dl.add(newBytes); g_diag.bytesWeb += newBytes;
            t->downloaded += newBytes; t->dl.add(newBytes); g_dlRate.add(newBytes); t->sessDown += newBytes; g_sessDown += newBytes;
            PieceCompleted(t, piece);
        }
        WebSeedSchedule(t);
    }
}

// re-query every peer source now (trackers honour their min interval), optionally retry failed candidates
static void FindMore(Torrent* t, bool resetCands) {
    u64 now = NowMs();
    for (auto& tr : t->trackers) {
        if (tr.busy) continue;
        if (tr.ws) { tr.next = 0; continue; }
        if (!tr.lastOk || now - tr.lastOk >= (u64)std::max(tr.minInterval, 30) * 1000) tr.next = now;
    }
    t->lastDht = 0; t->lastLsd = 0;
    if (resetCands) for (auto& kv : t->cands) if (!kv.second.banned) { kv.second.lastTry = 0; kv.second.fails = 0; }
}

// connection attempts: runs every 250 ms so a fresh torrent reaches its peers within seconds.
// Fairness (WP5): the half-open budget used to go to the first torrent in the list. Now the start index rotates every round and every active torrent first gets a
// guaranteed share of 2 attempts per round; whatever is left is handed out in the same rotating order.
static size_t g_connRR = 0;
static void ConnectRound() {
    int halfOpen = 0; for (auto t : g_torrents) for (auto p : t->peers) if (p->connecting) halfOpen++;
    int rate = TuneInt("connRate", 40, 5, 300), maxHalf = TuneInt("maxHalfOpen", HALF_OPEN_DEFAULT, 10, 400); // new connection attempts per second overall / simultaneous half-open sockets
    int halfOpenBudget = std::min(std::max(0, maxHalf - halfOpen), std::max(1, (rate + 3) / 4)); // this runs 4 times a second
    std::vector<Torrent*> act; for (auto t : g_torrents) if (!t->removeReq && IsActiveState(t->state)) act.push_back(t);
    if (act.empty()) return;
    size_t n = act.size(), start = g_connRR++ % n;
    if (n > 1) for (size_t k = 0; k < n && halfOpenBudget > 0; k++) ManageConnections(act[(start + k) % n], halfOpenBudget, 2);
    for (size_t k = 0; k < n && halfOpenBudget > 0; k++) ManageConnections(act[(start + k) % n], halfOpenBudget, 1 << 20);
}

static bool g_udpStamps = false; static int g_udpRcvGranted = 0; // WP6: SO_TIMESTAMPNS accepted / receive buffer the kernel really granted
// ---- network change watcher: Wi-Fi <-> mobile data, new address, VPN up/down
static std::string g_routeSig; static u64 g_routeAt = 0, g_startedAt = 0;
void TrackerListRefreshSoon(); // engine_extra.cpp
static void OnNetworkChanged(const std::string& from, const std::string& to) {
    g_diag.netChanges++;
    fprintf(stderr, "[net] route changed (%s -> %s): refreshing DNS, DHT, trackers and peers\n", from.c_str(), to.c_str());
    DnsFlushNegative(); DhtNetworkChanged(); TrackerHealthReset(); TrackerListRefreshSoon();
    std::string f4 = from.substr(0, from.find('|')), t4 = to.substr(0, to.find('|'));
    bool kill = !t4.empty() && !f4.empty() && f4 != t4; // our IPv4 source address changed: every TCP connection on the old address is dead
    u64 now = NowMs();
    for (auto t : g_torrents) {
        if (kill) for (auto p : t->peers) if (!p->dead) KillPeer(p);
        t->starveStep = 0; t->starveNext = now + 2000; if (IsActiveState(t->state)) FindMore(t, true);
    }
    if (kill) { for (auto p : g_pending) if (!p->dead) KillPeer(p); g_incomingSeen = false; }
    if (!NetProxyActive() && !NetBound()) { if (g_set.upnp && g_port) StartUpnp(g_port); if (g_set.natpmp && g_port) { StopNatPmp(); StartNatPmp(g_port); } }
}
static void NetworkWatch(u64 now) {
    if (now - g_routeAt < 2000) return; g_routeAt = now;
    std::string sig = LocalRouteSig();
    if (g_routeSig.empty()) { g_routeSig = sig; return; }
    if (sig == g_routeSig) return;
    std::string old = g_routeSig; g_routeSig = sig;
    if (sig == "|") { fprintf(stderr, "[net] offline\n"); return; } // wait for the next network
    OnNetworkChanged(old, sig);
}

// ---- diagnostics / statistics
static void FillSessionStats(SessionStatsSnap& s) {
    u64 now = NowMs(); s = SessionStatsSnap();
    for (auto t : g_torrents) {
        if (t->removeReq) continue; s.torrents++; s.dlRate += t->dl.rate; s.ulRate += t->ul.rate;
        if (IsActiveState(t->state)) { s.active++; for (auto& tr : t->trackers) { s.trkTotal++; if (tr.working) s.trkWorking++; } }
        for (auto p : t->peers) { if (p->dead) continue; if (p->connecting) s.halfOpen++; else if (p->handshook) { s.peers++; if (p->seed) s.seeds++; } }
    }
    for (auto p : g_pending) if (!p->dead && p->connecting) s.halfOpen++;
    s.connecting = s.halfOpen; s.sessDown = g_sessDown; s.sessUp = g_sessUp;
    DhtStatsT d; DhtStats(d); s.dhtNodes = d.nodes; s.dhtKnown = d.known; s.dhtLookups = d.lookups; s.dhtSent = d.sent; s.dhtRecv = d.recv; s.dhtBootstrapped = d.bootstrapped;
    s.trkOk = g_diag.trkOk; s.trkFail = g_diag.trkFail; s.trkPeers = g_diag.trkPeers; s.pexPeers = g_diag.pexPeers; s.dhtPeers = g_diag.dhtPeers; s.lsdPeers = g_diag.lsdPeers;
    DnsStatsT n; DnsStats(n); s.dnsHit = n.hit; s.dnsMiss = n.miss; s.dnsFail = n.fail; s.dnsJoined = n.joined; s.dnsProxy = n.viaProxy; s.dnsDirect = n.viaDirect; s.dnsDoh = n.viaDoh; s.dnsStatic = n.viaStatic; s.dnsCache = n.cacheSize; s.dnsNeg = n.negCached;
    s.connTry = g_diag.connTry; s.connOk = g_diag.connOk; for (auto t : g_torrents) for (int i = 0; i < 8; i++) s.fail[i] += t->cf[i];
    s.port = g_port; s.incomingSeen = g_incomingSeen; s.netChanges = g_diag.netChanges; s.uptimeSec = g_startedAt ? (int64_t)((now - g_startedAt) / 1000) : 0;
    s.upnp = g_upnpStatus; s.natpmp = g_natpmpStatus; s.route = FromUtf8(g_routeSig);
    // ---- WP0 throughput doctor: who is actually allowed to send to us, per transport, and where the engine thread / disk spend their time
    for (auto t : g_torrents) {
        if (t->removeReq) continue; s.wasted += t->wasted;
        for (auto p : t->peers) {
            if (p->dead || p->connecting) continue;
            if (!p->handshook) { s.handshaking++; if (p->mse) s.mseStage++; continue; }
            if (p->peerChoking) s.chokingUs++; else s.unchokedUs++;
            if (p->amInterested) s.interestedSent++;
            s.outReqs += (int)p->out.size();
            if (p->utp) { s.peersUtp++; s.rateUtp += p->dl.rate; } else { s.peersTcp++; s.rateTcp += p->dl.rate; }
            double kb = p->dl.rate / 1024; s.hist[kb < 10 ? 0 : kb < 50 ? 1 : kb < 200 ? 2 : 3]++;
        }
        for (auto& w : t->webSeeds) s.rateWeb += w.dl.rate;
        for (auto& w : t->webSeeds) if (w.active) s.webActive++;
    }
    s.bytesTcp = g_diag.bytesTcp; s.bytesUtp = g_diag.bytesUtp; s.webBytes = g_diag.bytesWeb; s.chokeEvents = g_diag.chokeEvents; s.chokePerMin = g_chokePerMin;
    s.loopAvgMs = g_loop.pubAvg; s.loopMaxMs = g_loop.pubMax; s.partBytes = g_partBytes;
    { DiskStatsT ds; DiskStats(ds); s.diskQueued = ds.queued; s.diskWritten = ds.written; s.diskJobs = ds.jobs; s.diskJobAvgMs = ds.avgMs; s.diskJobMaxMs = ds.maxMs; }
    s.hashFails = g_diag.hashFails; s.reqTimeouts = g_diag.reqTimeouts; s.rejects = g_diag.rejects;
    for (int i = 0; i < 8; i++) { s.failTcp[i] = g_diag.failTcp[i]; s.failUtp[i] = g_diag.failUtp[i]; }
    s.dht6Nodes = d.nodes6; s.dht6Known = d.known6; s.dhtIdCompliant = d.idCompliant; s.dhtExtIp4 = FromUtf8(d.extIp4); s.dhtExtIp6 = FromUtf8(d.extIp6); s.dhtScrapes = d.scrapes;
    UtpStats(s.utpMtu4, s.utpMtu6, s.utpAckImmediate); s.utpRcvBuf = g_udpRcvGranted; s.utpTimestamps = g_udpStamps;
}
// one line every 10 s in engine.log (stderr is mirrored by the app): is the engine finding peers, and if not, which source is broken?
static void EngineLog(u64 now) {
    static u64 last = 0; if (now - last < 10000) return; last = now;
    if (!TuneInt("statLog", 1, 0, 1)) return;
    SessionStatsSnap s; FillSessionStats(s);
    fprintf(stderr, "[stat] up=%llds dl=%.0fK/s ul=%.0fK/s peers=%d seeds=%d half-open=%d conn=%d/%d fail(to/rf/un/cl/hs/enc/utp/oth)=%d/%d/%d/%d/%d/%d/%d/%d | dht nodes=%d known=%d lookups=%d sent=%lld recv=%lld peers=%d | trk ok=%d fail=%d peers=%d working=%d/%d | pex=%d lsd=%d | dns hit=%d miss=%d fail=%d proxy=%d direct=%d doh=%d static=%d | port=%d in=%d net=%s\n",
        (long long)s.uptimeSec, s.dlRate / 1024, s.ulRate / 1024, s.peers, s.seeds, s.halfOpen, s.connOk, s.connTry, s.fail[0], s.fail[1], s.fail[2], s.fail[3], s.fail[4], s.fail[5], s.fail[6], s.fail[7],
        s.dhtNodes, s.dhtKnown, s.dhtLookups, (long long)s.dhtSent, (long long)s.dhtRecv, s.dhtPeers, s.trkOk, s.trkFail, s.trkPeers, s.trkWorking, s.trkTotal, s.pexPeers, s.lsdPeers,
        s.dnsHit, s.dnsMiss, s.dnsFail, s.dnsProxy, s.dnsDirect, s.dnsDoh, s.dnsStatic, s.port, (int)s.incomingSeen, ToUtf8(s.route).c_str());
    // WP0: unchoked/choking peers, interested sent, outstanding requests, handshaking / in MSE; per-transport peers, KB/s and MB so far; rate histogram of peers (0-10/10-50/50-200/200+ KB/s);
    // choke events per minute; engine loop pass avg/max (10 s window); disk queue / part buffers / written / job ms; wasted bytes, hash fails, request timeouts, rejects;
    // failures by transport (to/rf/un/cl/hs/enc/utp/oth); web seeds KB/s and MB
    fprintf(stderr, "[stat+] unch=%d choked=%d intr=%d outreq=%d hs=%d mse=%d | tcp=%d@%.0fK/s,%.1fMB utp=%d@%.0fK/s,%.1fMB web=%.0fK/s,%.1fMB(%d) | hist=%d/%d/%d/%d | chokes/min=%d | loop avg=%.1fms max=%.1fms | disk q=%.1fMiB parts=%.1fMiB wr=%.1fMiB jobs=%lld job=%.1f/%.1fms | waste=%.1fMiB hashfail=%d reqto=%d rej=%d | ftcp=%d/%d/%d/%d/%d/%d/%d/%d futp=%d/%d/%d/%d/%d/%d/%d/%d | dht6=%d/%d id42=%d\n",
        s.unchokedUs, s.chokingUs, s.interestedSent, s.outReqs, s.handshaking, s.mseStage, s.peersTcp, s.rateTcp / 1024, s.bytesTcp / 1048576.0, s.peersUtp, s.rateUtp / 1024, s.bytesUtp / 1048576.0, s.rateWeb / 1024, s.webBytes / 1048576.0, s.webActive,
        s.hist[0], s.hist[1], s.hist[2], s.hist[3], s.chokePerMin, s.loopAvgMs, s.loopMaxMs, s.diskQueued / 1048576.0, s.partBytes / 1048576.0, s.diskWritten / 1048576.0, (long long)s.diskJobs, s.diskJobAvgMs, s.diskJobMaxMs,
        s.wasted / 1048576.0, s.hashFails, s.reqTimeouts, s.rejects, s.failTcp[0], s.failTcp[1], s.failTcp[2], s.failTcp[3], s.failTcp[4], s.failTcp[5], s.failTcp[6], s.failTcp[7], s.failUtp[0], s.failUtp[1], s.failUtp[2], s.failUtp[3], s.failUtp[4], s.failUtp[5], s.failUtp[6], s.failUtp[7], s.dht6Nodes, s.dht6Known, (int)s.dhtIdCompliant);
    int shown = 0;
    for (auto t : g_torrents) {
        if (t->removeReq || !IsActiveState(t->state) || t->state == TS_SEEDING || shown >= 4) continue; shown++;
        int live = 0, seeds = 0; for (auto p : t->peers) if (p->handshook && !p->dead) { live++; if (p->seed) seeds++; }
        int tw = 0; for (auto& tr : t->trackers) if (tr.working) tw++;
        int unch = 0, intr = 0, outr = 0, ntcp = 0, nutp = 0; double rtcp = 0, rutp = 0, rweb = 0; for (auto p : t->peers) if (p->handshook && !p->dead) { if (!p->peerChoking) unch++; if (p->amInterested) intr++; outr += (int)p->out.size(); if (p->utp) { nutp++; rutp += p->dl.rate; } else { ntcp++; rtcp += p->dl.rate; } }
        for (auto& w : t->webSeeds) rweb += w.dl.rate;
        fprintf(stderr, "[stat] #%d %s: live=%d seeds=%d cands=%d tried=%d trackers=%d/%d dl=%.0fK/s starveStep=%d unch=%d intr=%d outreq=%d tcp=%d@%.0fK/s utp=%d@%.0fK/s web=%.0fK/s\n", t->id, ToUtf8(t->name).substr(0, 40).c_str(), live, seeds, (int)t->cands.size(), [&]() { int n = 0; for (auto& kv : t->cands) if (kv.second.lastTry) n++; return n; }(), tw, (int)t->trackers.size(), t->dl.rate / 1024, t->starveStep, unch, intr, outr, ntcp, rtcp / 1024, nutp, rutp / 1024, rweb / 1024);
    }
    fflush(stderr);
}

extern int g_ipFilterGen;
static int g_ipFilterSeen = 0;

static void Tick(double secs) {
    u64 now = NowMs();
    g_annBudget = TuneInt("announceRate", 30, 5, 300);
    { // WP0: 60 s choke-event ring and the 10 s main-loop window
        g_chokeRing[g_chokeIdx % 61] = g_diag.chokeEvents; g_chokeIdx++; int old = g_chokeRing[g_chokeIdx % 61]; g_chokePerMin = g_chokeIdx > 60 ? (int)g_diag.chokeEvents - old : (int)g_diag.chokeEvents;
        if (!g_loop.winStart) g_loop.winStart = now;
        if (now - g_loop.winStart >= 10000) { g_loop.pubAvg = g_loop.n ? g_loop.sumMs / g_loop.n : 0; g_loop.pubMax = g_loop.maxMs; g_loop.sumMs = g_loop.maxMs = 0; g_loop.n = 0; g_loop.winStart = now; }
    }
    NetProxyUdpTick(); if (NetPoll()) NetReroute();
    ApplyQueue();
    bool ipCheck = g_ipFilterSeen != g_ipFilterGen; g_ipFilterSeen = g_ipFilterGen;
    int lsdBudget = 4;
    const int connTimeout = TuneInt("connTimeoutMs", 10000, 2000, 30000);
    const int mseTimeout = TuneInt("mseTimeoutMs", 5000, 1500, 30000), hsTimeout = TuneInt("hsTimeoutMs", 8000, 2000, 30000), utpSynTimeout = TuneInt("utpSynTimeoutMs", 3000, 1000, 15000);
    NetworkWatch(now); EngineLog(now);
    for (auto t : g_torrents) {
        if (t->removeReq) continue;
        now = NowMs();
        t->dl.tick(secs); t->ul.tick(secs);
        for (auto p : t->peers) { p->dl.tick(secs); p->ul.tick(secs); }
        for (auto& w : t->webSeeds) w.dl.tick(secs);
        if (t->moving) StartMoveIfReady(t);
        if (t->recheckReq && t->diskPending == 0 && !t->moving && !t->driveAway) { t->recheckReq = false; if (t->hasMeta && t->state != TS_CHECKING) { if (t->wasActive) for (size_t i = 0; i < t->trackers.size(); i++) if (t->trackers[i].startedSent) StartAnnounce(t, (int)i, "stopped"); Disconnect(t); CloseFiles(t->fh); t->wasActive = false; if (t->state == TS_ERROR) t->error.clear(); StartCheck(t); } }
        if (ipCheck) {
            for (auto p : t->peers) if (!p->dead && IpBlocked(p->addr)) KillPeer(p);
            for (auto& kv : t->cands) if (IpBlocked(kv.first)) kv.second.banned = true;
        }
        if (!IsActiveState(t->state)) continue;
        t->activeSecs++;
#ifndef _WIN32
        if (getenv("TCHECK") && t->hasMeta) { int64_t acc = 0; for (int i = 0; i < t->numPieces; i++) if (t->have[i] || t->writing[i]) acc += PieceSize(t, i); for (auto& kv : t->parts) acc += (int64_t)kv.second.recv * BLOCK; DBG("check acc=%lld down=%lld parts=%d", (long long)acc, (long long)t->downloaded, (int)t->parts.size()); }
#endif
        // trackers (each announces on its own worker thread, all in parallel)
        int live = 0; for (auto p : t->peers) if (p->handshook && !p->dead) live++;
        bool starving = live < 10 && !IsComplete(t);
        std::vector<std::pair<double, size_t>> due;
        for (size_t i = 0; i < t->trackers.size(); i++) {
            Tracker& tr = t->trackers[i]; if (tr.ws) continue;
            // few peers: re-announce early, but never sooner than the tracker's min interval (and at least 2 minutes)
            if (starving && !tr.busy && tr.working && tr.lastOk && now < tr.next && now - tr.lastOk > (u64)std::max(tr.minInterval, 120) * 1000) tr.next = now;
            if (tr.busy || now < tr.next) continue;
            // WP3 health table: a public tracker that failed 5 times in a row (across all torrents) is skipped for 10 minutes; the torrent's own trackers and a manual reannounce are never skipped
            if (tr.isDefault && !tr.force && TrackerHealthSkip(tr.url)) { tr.status = L"Skipped: no answer (will retry later)"; tr.next = now + 120000; continue; }
            due.push_back({ tr.isDefault ? TrackerHealthScore(tr.url) * (tr.tail && !tr.working ? 0.1 : 1.0) : 2.0, i }); // the torrent's own trackers first, then the healthiest public ones
        }
        std::stable_sort(due.begin(), due.end(), [](const std::pair<double, size_t>& a, const std::pair<double, size_t>& b) { return a.first > b.first; });
        for (auto& dv : due) {
            Tracker& tr = t->trackers[dv.second];
            if (tr.tail && !tr.working && !tr.force && AnnounceLoad() >= 56) continue; // unverified trackers never use the last 40 announce slots, so good ones start at once
            if (g_annBudget <= 0 && !tr.force) break; // global announce rate cap; the rest starts on the next tick
            const char* ev = !tr.startedSent ? "started" : (t->completedTime && !tr.completedSent && IsComplete(t) ? "completed" : "");
            if (!tr.startedSent) tr.startedSent = true; else if (*ev && !strcmp(ev, "completed")) tr.completedSent = true;
            tr.busy = true; tr.force = false; tr.status = L"Announcing\x2026"; tr.next = now + 3600000; StartAnnounce(t, (int)dv.second, ev); g_annBudget--;
        }
        // stalled: no peers for a minute -> ask every source again and retry failed candidates
        if (t->state == TS_DOWNLOADING || t->state == TS_METADATA) {
            if (live == 0) { if (!t->zeroSince) t->zeroSince = now; } else t->zeroSince = 0;
            if (t->zeroSince && now - t->zeroSince > 60000 && now - t->lastStallFix > 60000) { t->lastStallFix = now; FindMore(t, true); }
        }
        if (live > 0) t->lastLive = now;
        // starved (< 5 connected peers, not complete): nudge every source again after 15 s, 30 s, 60 s, 2 min, 4 min, then every 5 min
        if ((t->state == TS_DOWNLOADING || t->state == TS_METADATA) && !IsComplete(t)) {
            if (live >= 5) { t->starveStep = 0; t->starveNext = 0; }
            else {
                if (!t->starveNext) t->starveNext = now + 15000;
                if (now >= t->starveNext) { FindMore(t, t->starveStep >= 1); t->starveStep++; t->starveNext = now + std::min<u64>(300000, 15000ULL << std::min(t->starveStep, 5)); }
            }
        }
        // peer turnover: at the peer cap with spare candidates, replace a few useless peers (never the fastest)
        if (t->state == TS_DOWNLOADING && now - t->lastTurnover > 60000) {
            t->lastTurnover = now;
            int want = g_set.maxPeersPerTorrent;
            if ((int)t->peers.size() >= want * 9 / 10) {
                int spare = 0; for (auto& kv : t->cands) if (!kv.second.banned && kv.second.fails < 3 && (!kv.second.lastTry || now - kv.second.lastTry > 60000)) spare++;
                if (spare > 10) {
                    std::vector<Peer*> v; for (auto p : t->peers) if (p->handshook && !p->dead) v.push_back(p);
                    std::sort(v.begin(), v.end(), [](Peer* a, Peer* b) { return a->dl.rate > b->dl.rate; });
                    int drop = std::max(1, (int)v.size() / 20);
                    // score by delivered bytes: after the trial period (dropTrialSec, default 60 s) the slowest unchoked peers that deliver almost nothing are replaced from the pool
                    if (TuneInt("dropSlow", 1, 0, 1)) {
                        u64 trial = (u64)TuneInt("dropTrialSec", 60, 20, 600) * 1000;
                        for (size_t k = v.size(); k-- > 5 && drop > 0;) { Peer* p = v[k]; if (p->seed && IsComplete(t)) continue; if (now - p->started > trial && p->amInterested && !p->peerChoking && p->dl.rate < 2048 && p->dlTotal < (int64_t)256 * 1024 && p != t->optimistic) { KillPeer(p); drop--; } }
                    }
                    for (size_t k = 5; k < v.size() && drop > 0; k++) {
                        Peer* p = v[k];
                        bool useless = (p->peerChoking && now - p->chokedSince > 60000 && !p->peerInterested) || (!p->amInterested && !p->peerInterested && now - p->started > 60000);
                        if (useless) { KillPeer(p); drop--; }
                    }
                }
            }
        }
        // LSD
        if (g_set.lsd && !t->isPrivate && lsdBudget > 0 && (!t->lastLsd || now - t->lastLsd > 300000)) { t->lastLsd = now; lsdBudget--; LsdAnnounce(t); }
        // DHT
        if (g_set.dht && !t->isPrivate) {
            u64 every = live < 5 ? 30000 : live < 20 ? 60000 : 600000;
            if (!t->lastDht || now - t->lastDht > every) { t->lastDht = now; if (!DhtGetPeers(t)) t->lastDht = now > every - 5000 ? now - (every - 5000) : 1; } // routing table empty: try again in 5 s
        }
        // timeouts and housekeeping
        for (auto p : t->peers) {
            if (p->dead) continue;
            now = NowMs(); // fresh per peer: timestamps set earlier in this tick must not underflow
            if (p->connecting) { u64 lim = p->utp ? std::min<u64>((u64)connTimeout, (u64)utpSynTimeout) : (u64)connTimeout; if (now - p->started > lim) { p->failReason = p->utp ? CF_UTP : CF_TIMEOUT; KillPeer(p, true); } continue; }
            if (!p->incoming && !p->gotHs) { // WP5: a link that came up but never completes the handshake frees its slot after 8 s (plain) / 5 s per MSE step; was a flat 15 s
                u64 base = p->connectedAt ? p->connectedAt : p->started; bool slow = p->px != 0; // proxied peers need the tunnel set-up first
                if (p->mse && !slow && now - p->mse->started > (u64)mseTimeout) { KillPeer(p, true); continue; }
                if (now - base > (slow ? 15000ULL : (p->mseTried ? (u64)(hsTimeout + mseTimeout) : (u64)hsTimeout))) { KillPeer(p, true); continue; }
            }
            if (!p->handshook && now - p->started > 30000) { KillPeer(p, true); continue; }
            if (now - p->lastRecv > (u64)TuneInt("peerIdleSec", 120, 20, 600) * 1000) { KillPeer(p); continue; } // keep-alives arrive every ~120 s, so values below 120 also drop quiet idle peers
            if (now - p->lastSend > 100000) { bytes k(4, 0); SendRaw(p, k); p->lastSend = now; }
            if (!p->out.empty() && now - p->lastPiece > (u64)TuneInt("reqStallMs", 20000, 5000, 120000) && now - p->out.front().t > (u64)TuneInt("reqStallMs", 20000, 5000, 120000)) { g_diag.reqTimeouts += (int)p->out.size(); ClearRequests(p); p->snubbed = true; } // piece timeout: re-request elsewhere
            else if (!p->out.empty() && now - p->out.front().t > 60000) { g_diag.reqTimeouts++; Req r = p->out.front(); p->out.pop_front(); Unrequest(t, r); } // request timeout
            if (t->state == TS_SEEDING && p->seed) { KillPeer(p); continue; }
            if (t->state == TS_SEEDING && !p->peerInterested && now - p->started > 300000 && (int)t->peers.size() > 20) { KillPeer(p); continue; }
            if (p->handshook && p->amInterested) RequestMore(p);
            // first PEX shortly after the handshake (pexFirstMs, default 5 s), then every 60 s
            if (p->handshook && p->extPex && g_set.pex && !t->isPrivate && now - p->started > (u64)TuneInt("pexFirstMs", 5000, 1000, 60000) && (!p->lastPex || now - p->lastPex > 60000)) { p->lastPex = now; SendPex(t, p); }
        }
        // metadata size: majority vote among peers (robust to one lying peer)
        if (!t->hasMeta && t->metaSize == 0) {
            std::map<int64_t, int> votes; for (auto p : t->peers) if (p->handshook && !p->dead && p->extMeta && p->metaSize > 0 && p->metaSize < 64LL * 1024 * 1024) votes[p->metaSize]++;
            int best = 0; for (auto& kv : votes) if (kv.second > best) { best = kv.second; t->metaSize = kv.first; }
            if (t->metaSize > 0) { int n = (int)((t->metaSize + 16383) / 16384); t->metaPieces.assign(n, bytes()); t->metaReqAt.assign(n, 0); }
        }
        // drop partial pieces nobody has touched for 10 minutes and that have no outstanding requests
        for (auto it = t->parts.begin(); it != t->parts.end();) {
            bool req = false; for (auto s : it->second.st) if (s == 1) { req = true; break; }
            if (!req && now > it->second.last && now - it->second.last > 600000) { auto nx = std::next(it); ErasePart(t, it); it = nx; } else ++it;
        }
        // metadata requests
        if (!t->hasMeta && t->metaSize > 0) {
            for (auto p : t->peers) {
                if (!p->handshook || p->dead || !p->extMeta || p->metaSize != t->metaSize) continue;
                // all capable peers in parallel: each takes up to 3 pieces nobody asked for in the last 10 s
                int sent = 0; size_t np = t->metaPieces.size(), start = np ? Rand32() % np : 0;
                for (size_t k = 0; k < np && sent < 3; k++) {
                    size_t i = (start + k) % np;
                    if (!t->metaPieces[i].empty() || (t->metaReqAt[i] && now - t->metaReqAt[i] < (u64)TuneInt("metaRetryMs", 4000, 1000, 20000))) continue; // slow piece: ask another peer as well
                    BVal r = BVal::Dict(); r["msg_type"] = BVal::Int(0); r["piece"] = BVal::Int((int64_t)i);
                    SendExt(p, p->extMeta, BEncode(r)); t->metaReqAt[i] = now; p->lastMetaReq = now; sent++;
                }
            }
        }
        if (now - t->lastChoke > 10000) { t->lastChoke = now; Choke(t); }
        V2Tick(t);
        WebSeedSchedule(t);
        if (now - t->lastSave > (u64)((t->state == TS_DOWNLOADING || t->state == TS_METADATA) ? std::max(10, g_set.resumeSaveSecs) * 1000 : 90000)) SaveResume(t); // 30 s (setting) while downloading, 90 s otherwise; atomic temp+rename
        else if (t->pcDirty && now - t->lastPcSave > 15000) { t->pcDirty = false; t->lastPcSave = now; SavePeerCache(t); } // WP8: a new good peer reaches the disk within 15 s, not only at the 90 s resume save (the daemon can be killed any time)
    }
    // pending incoming timeouts
    for (auto p : g_pending) if (!p->dead && now - p->started > 20000) KillPeer(p);
    g_dlRate.tick(secs); g_ulRate.tick(secs);
    double dsum = 0, usum = 0; for (auto t : g_torrents) { dsum += t->dl.rate; usum += t->ul.rate; }
    { static int64_t lastD = 0, lastU = 0; AcctAdd(g_sessDown - lastD, g_sessUp - lastU); lastD = g_sessDown; lastU = g_sessUp; AcctEnforce(); AcctFlush(false); }
    g_histDl.push_back((float)dsum); g_histUl.push_back((float)usum);
    while (g_histDl.size() > 300) g_histDl.pop_front(); while (g_histUl.size() > 300) g_histUl.pop_front();
    if (g_set.dht) DhtTick();
    if (g_settingsDirty) { g_settingsDirty = false; SaveSettings(); }
}

static DWORD WINAPI RecycleThread(LPVOID arg) {
    std::wstring* root = (std::wstring*)arg;
    SHFILEOPSTRUCTW op = {}; op.wFunc = FO_DELETE; op.pFrom = root->c_str(); op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    SHFileOperationW(&op); // to the Recycle Bin, so it can be restored
    delete root; return 0;
}
static void Sweep() {
    // pending first: promoted peers are owned by their torrent and must not be freed here
    for (size_t i = 0; i < g_pending.size();) {
        Peer* p = g_pending[i];
        if (p->t) { g_pending[i] = g_pending.back(); g_pending.pop_back(); }
        else if (p->dead) { delete p; g_pending[i] = g_pending.back(); g_pending.pop_back(); }
        else i++;
    }
    for (auto t : g_torrents) {
        auto& v = t->peers;
        for (size_t i = 0; i < v.size();) { if (v[i]->dead) { delete v[i]; v[i] = v.back(); v.pop_back(); } else i++; }
    }
    // removals
    for (size_t i = 0; i < g_torrents.size();) {
        Torrent* t = g_torrents[i];
        if (!t->removeReq || t->checkThread || t->moveThread) { if (t->removeReq && t->checkThread) t->checkCancel = true; i++; continue; }
        if (!t->removeKilled) {
            t->removeKilled = true;
            for (size_t k = 0; k < t->trackers.size(); k++) if (t->trackers[k].startedSent && t->wasActive) StartAnnounce(t, (int)k, "stopped");
            for (auto p : t->peers) { KillPeer(p); delete p; } t->peers.clear();
            ClearParts(t); CloseFiles(t->fh); t->diskCloseSent = false; DiskClose(t);
        }
        if (t->diskPending > 0) { i++; continue; } // queued writes / handle close still in flight
        std::wstring rb = ResumeBase(t); DeleteFileW((rb + L".resume").c_str()); DeleteFileW((rb + L".meta").c_str()); DeleteFileW((rb + L".peers").c_str()); DeleteFileW((rb + L".resume.bak").c_str()); DeleteFileW((rb + L".diary").c_str()); DeleteFileW((rb + L".layers").c_str());
        if (t->removeReq == 2 && t->hasMeta) {
            std::wstring* root = new std::wstring(RootPath(t)); root->push_back(0); root->push_back(0); // double-null for SHFileOperation
            HANDLE h = CreateThread(nullptr, 0, RecycleThread, root, 0, nullptr); if (h) CloseHandle(h); else delete root;
        }
        delete t; g_torrents.erase(g_torrents.begin() + i);
    }
}

static void PromotePending() {
    for (auto p : g_pending) if (p->t && !p->dead) { /* already added to t->peers in ProcessInput */ }
}

static void WatchFolder() {
    if (g_set.watchDir.empty()) return;
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((g_set.watchDir + L"\\*.torrent").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    std::vector<std::wstring> found;
    do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) found.push_back(g_set.watchDir + L"\\" + fd.cFileName); } while (FindNextFileW(h, &fd));
    FindClose(h);
    static std::map<std::wstring, int> tries;
    std::wstring dir = g_set.downloadDir; bool paused = g_set.startPaused;
    for (auto& f : found) {
        bytes data; if (!ReadWholeFile(f, data)) continue;
        std::wstring err;
        int id = eng::AddTorrentData(data, dir, paused, err); // recursive lock is fine (CRITICAL_SECTION)
        if (id) { MoveFileExW(f.c_str(), (f + L".added").c_str(), MOVEFILE_REPLACE_EXISTING); tries.erase(f); }
        else if (++tries[f] >= 6) { MoveFileExW(f.c_str(), (f + L".invalid").c_str(), MOVEFILE_REPLACE_EXISTING); tries.erase(f); } // still being written? retry ~30 s
    }
}

// under a SOCKS5 UDP association every datagram arrives from the relay, wrapped: strip the header and recover the real sender
static inline int UnwrapRelay(char* buf, int n, Addr& from) {
    if (n <= 0) return n;
    sockaddr_storage relay; int rlen; if (!NetProxyUdpReady(relay, rlen)) return n;
    bool fromRelay = false;
    if (relay.ss_family == AF_INET && !from.is6) { sockaddr_in* r = (sockaddr_in*)&relay; fromRelay = from.ip == ntohl(r->sin_addr.s_addr) && from.port == ntohs(r->sin_port); }
    else if (relay.ss_family == AF_INET6 && from.is6) { sockaddr_in6* r = (sockaddr_in6*)&relay; fromRelay = memcmp(from.ip6, &r->sin6_addr, 16) == 0 && from.port == ntohs(r->sin6_port); }
    if (!fromRelay) return -2; // somebody talking to our real address: an answer would tie it to the proxy's
    int p = NetProxyUdpParse(buf, n, from); return p <= 0 ? -2 : p; // malformed / fragmented
}
// one datagram + sender (+ kernel arrival timestamp on Linux/Android: ageUs = how long it sat in the socket buffer before we read it)
static int RecvDgram(SOCKET us, char* buf, int cap, Addr& from, uint32_t& ageUs) {
    ageUs = 0;
#ifndef _WIN32
    sockaddr_storage ss; iovec iov; iov.iov_base = buf; iov.iov_len = (size_t)cap; alignas(8) char ctl[160];
    msghdr mh; memset(&mh, 0, sizeof mh); mh.msg_name = &ss; mh.msg_namelen = sizeof ss; mh.msg_iov = &iov; mh.msg_iovlen = 1; mh.msg_control = ctl; mh.msg_controllen = sizeof ctl;
    int n = (int)recvmsg(us, &mh, 0); if (n <= 0) return n;
    from = ss.ss_family == AF_INET6 ? Addr::From6(*(sockaddr_in6*)&ss) : Addr::From(*(sockaddr_in*)&ss);
    if (g_udpStamps) for (cmsghdr* c = CMSG_FIRSTHDR(&mh); c; c = CMSG_NXTHDR(&mh, c)) if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SO_TIMESTAMPNS) {
        timespec ts, nw; memcpy(&ts, CMSG_DATA(c), sizeof ts); clock_gettime(CLOCK_REALTIME, &nw);
        int64_t d = ((int64_t)nw.tv_sec - (int64_t)ts.tv_sec) * 1000000 + ((int64_t)nw.tv_nsec - (int64_t)ts.tv_nsec) / 1000; if (d > 0 && d < 5000000) ageUs = (uint32_t)d;
    }
    return UnwrapRelay(buf, n, from);
#else
    sockaddr_storage ss; socklen_t fl = sizeof ss; int n = recvfrom(us, buf, cap, 0, (sockaddr*)&ss, &fl); if (n <= 0) return n;
    from = ss.ss_family == AF_INET6 ? Addr::From6(*(sockaddr_in6*)&ss) : Addr::From(*(sockaddr_in*)&ss); return UnwrapRelay(buf, n, from);
#endif
}
static void TuneUdpSocket(SOCKET u) {
    int big = 1 << 20; setsockopt(u, SOL_SOCKET, SO_RCVBUF, (char*)&big, sizeof big);
#ifndef _WIN32
    int on = 1; if (setsockopt(u, SOL_SOCKET, SO_TIMESTAMPNS, &on, sizeof on) == 0) g_udpStamps = true;
    int got = 0; socklen_t gl = sizeof got; if (getsockopt(u, SOL_SOCKET, SO_RCVBUF, &got, &gl) == 0) g_udpRcvGranted = got; // the kernel may grant less than asked (rmem_max); Linux reports double the usable size
#endif
}
static DWORD WINAPI EngineThread(LPVOID) {
    u64 lastTick = NowMs(), lastLoop = NowMs(), lastWatch = 0, lastConnect = 0;
    std::vector<PollFd> fds; std::vector<std::pair<Peer*, size_t>> polled; // peer, its place in fds
    auto watch = [&](SOCKET s, short ev) { PollFd p = {}; p.fd = s; p.events = ev; fds.push_back(p); return fds.size() - 1; };
#ifdef _WIN32
    fd_set* es = new fd_set; // refused connections: WSAPoll keeps quiet about them before Windows 10 2004
#endif
    while (g_running) {
        polled.clear(); fds.clear(); const size_t NONE = (size_t)-1; size_t iL[2] = { NONE, NONE }, iU[2] = { NONE, NONE }, iLsd = NONE;
#ifdef _WIN32
        FD_ZERO(es);
#endif
        {
            Lock l;
            u64 now = NowMs(); double dt = (now - lastLoop) / 1000.0; lastLoop = now;
            int dlL = CurDlLimit(), ulL = CurUlLimit();
            g_dlTokens = dlL > 0 ? std::min(g_dlTokens + dlL * 1024.0 * dt, dlL * 1024.0) : 0;
            g_ulTokens = ulL > 0 ? std::min(g_ulTokens + ulL * 1024.0 * dt, std::max(ulL * 1024.0, 163840.0)) : 0;
            for (auto t : g_torrents) {
                if (t->dlLimit > 0) t->dlTokens = std::min(t->dlTokens + t->dlLimit * 1024.0 * dt, t->dlLimit * 1024.0);
                if (t->ulLimit > 0) t->ulTokens = std::min(t->ulTokens + t->ulLimit * 1024.0 * dt, std::max(t->ulLimit * 1024.0, 163840.0));
            }
            if (g_listen != INVALID_SOCKET) iL[0] = watch(g_listen, POLLIN);
            if (g_listen6 != INVALID_SOCKET) iL[1] = watch(g_listen6, POLLIN);
            if (g_udp != INVALID_SOCKET) iU[0] = watch(g_udp, POLLIN);
            if (g_udp6 != INVALID_SOCKET) iU[1] = watch(g_udp6, POLLIN);
            if (LsdSocket() != INVALID_SOCKET) iLsd = watch(LsdSocket(), POLLIN);
            auto add = [&](Peer* p) {
                if (p->dead || p->s == INVALID_SOCKET) return;
                if (p->connecting) {
                    polled.push_back({ p, watch(p->s, POLLOUT) });
#ifdef _WIN32
                    FD_SET(p->s, es);
#endif
                    return;
                }
                ServeUploads(p);
                bool canRead = true;
                if (dlL > 0 && g_dlTokens <= 0) canRead = false;
                if (p->t && p->t->dlLimit > 0 && p->t->dlTokens <= 0) canRead = false;
                short ev = (canRead ? POLLIN : 0) | (p->outbuf.empty() ? 0 : POLLOUT);
                if (ev) polled.push_back({ p, watch(p->s, ev) }); // held back by a limit with nothing to send: not watched, or a closed connection would wake us all the time
            };
            for (auto t : g_torrents) for (auto p : t->peers) add(p);
            for (auto p : g_pending) add(p);
        }
        int r = fds.empty() ? (Sleep(30), 0) : PollSockets(fds.data(), fds.size(), 30);
        if (r < 0) Sleep(30);
#ifdef _WIN32
        if (es->fd_count > 0) { timeval z = { 0, 0 }; if (select(0, nullptr, nullptr, es, &z) > 0) r = 1; else FD_ZERO(es); }
#endif
        auto readable = [&](size_t i) { return i != NONE && (fds[i].revents & (POLLIN | POLLHUP | POLLERR)) != 0; };
        {
            Lock l;
            if (r > 0) {
                for (int fam = 0; fam < 2; fam++) {
                    SOCKET ls = fam ? g_listen6 : g_listen; if (ls == INVALID_SOCKET || !readable(iL[fam]) || (SOCKET)fds[iL[fam]].fd != ls) continue;
                    for (int k = 0; k < 16; k++) {
                        sockaddr_storage ss; socklen_t sl = sizeof ss; SOCKET s = accept(ls, (sockaddr*)&ss, &sl);
                        if (s == INVALID_SOCKET) break;
                        if (TotalPeers() >= g_set.maxPeersGlobal || !NetIncomingAllowed() || NetBlocked()) { closesocket(s); continue; }
                        Addr from = ss.ss_family == AF_INET6 ? Addr::From6(*(sockaddr_in6*)&ss) : Addr::From(*(sockaddr_in*)&ss);
                        if (IpBlocked(from)) { closesocket(s); continue; }
                        TuneSocket(s);
                        Peer* p = new Peer; p->s = s; p->addr = from; p->incoming = true; p->started = p->lastRecv = p->lastSend = NowMs();
                        g_pending.push_back(p);
                    }
                }
                bool gotUdp = false;
                for (int fam = 0; fam < 2; fam++) {
                    SOCKET us = fam ? g_udp6 : g_udp;
                    if (us == INVALID_SOCKET || !readable(iU[fam])) continue;
                    char buf[4096];
                    for (int k = 0; k < 256; k++) {
                        Addr af; uint32_t ageUs = 0; int n = RecvDgram(us, buf, sizeof buf, af, ageUs); if (n == -2) continue; if (n <= 0) break; // -2: dropped, read on
                        gotUdp = true;
                        if (buf[0] == 'd') DhtOnPacket(buf, n, af); // BEP 5 over IPv4 and BEP 32 over IPv6
                        else if (g_set.utp && UtpLooksLike(buf, n)) {
                            UtpSetArrivalAge(ageUs); // kernel receive time (SO_TIMESTAMPNS): the delay we echo back must not include our own scheduling latency
                            UtpConn* nc = UtpOnPacket(buf, n, af);
                            if (nc) {
                                if (TotalPeers() >= g_set.maxPeersGlobal || IpBlocked(af)) { UtpRelease(nc); continue; }
                                UtpAccept(nc);
                                Peer* p = new Peer; p->utp = nc; p->addr = af; p->incoming = true; p->started = p->lastRecv = p->lastSend = NowMs();
                                g_pending.push_back(p);
                            }
                        }
                    }
                }
                if (gotUdp && g_set.utp) UtpFlushAcks(); // answer the whole datagram batch with ACKs at once instead of waiting for the end of the loop pass (T2)
                if (LsdSocket() != INVALID_SOCKET && readable(iLsd)) LsdOnReadable();
                int dlL = CurDlLimit();
                for (auto& pw : polled) {
                    Peer* p = pw.first; if (p->dead || (SOCKET)fds[pw.second].fd != p->s) continue;
                    const short re = fds[pw.second].revents;
                    if (p->connecting) {
#ifdef _WIN32
                        if (FD_ISSET(p->s, es)) { p->failReason = CF_REFUSED; KillPeer(p, true); continue; }
#endif
                        if (re & (POLLOUT | POLLERR | POLLHUP)) {
                            int soerr = 0; socklen_t el = sizeof soerr; getsockopt(p->s, SOL_SOCKET, SO_ERROR, (char*)&soerr, &el);
                            if (soerr) {
#ifdef _WIN32
                                p->failReason = soerr == 10061 ? CF_REFUSED : soerr == 10060 ? CF_TIMEOUT : (soerr == 10051 || soerr == 10065) ? CF_UNREACH : CF_OTHER;
#else
                                p->failReason = soerr == ECONNREFUSED ? CF_REFUSED : soerr == ETIMEDOUT ? CF_TIMEOUT : (soerr == ENETUNREACH || soerr == EHOSTUNREACH) ? CF_UNREACH : soerr == ECONNRESET ? CF_CLOSED : CF_OTHER;
#endif
                                KillPeer(p, true); continue; }
                            p->connecting = false; p->lastRecv = p->connectedAt = NowMs();
                            if (p->px) ProxyBegin(p);
                            else if (p->mseTried) MseStartOutgoing(p); else SendHandshake(p);
                        }
                        continue;
                    }
                    if ((re & (POLLIN | POLLHUP | POLLERR)) && (fds[pw.second].events & POLLIN)) {
                        int allow = 65536;
                        if (dlL > 0) allow = std::min(allow, (int)std::max(g_dlTokens, 4096.0));
                        if (p->t && p->t->dlLimit > 0) allow = std::min(allow, (int)std::max(p->t->dlTokens, 4096.0));
                        DoRead(p, allow);
                    }
                    if (!p->dead && (re & (POLLOUT | POLLERR)) && !p->outbuf.empty()) DoWrite(p);
                }
            }
            if (g_set.utp && UtpCount() > 0) {
                std::vector<Peer*> up;
                for (auto t : g_torrents) for (auto p : t->peers) if (p->utp && !p->dead) up.push_back(p);
                for (auto p : g_pending) if (p->utp && !p->dead && !p->t) up.push_back(p);
                int dlL2 = CurDlLimit();
                for (auto p : up) {
                    if (p->dead) continue;
                    if (p->connecting) {
                        if (UtpFailed(p->utp)) { p->failReason = CF_UTP; KillPeer(p, true); continue; }
                        if (!UtpConnected(p->utp)) continue;
                        p->connecting = false; p->lastRecv = p->connectedAt = NowMs();
                        if (p->mseTried) MseStartOutgoing(p); else SendHandshake(p);
                    } else if (UtpFailed(p->utp) && !UtpReadable(p->utp)) { KillPeer(p, !p->handshook); continue; }
                    for (int k = 0; k < 8 && !p->dead && UtpReadable(p->utp); k++) {
                        if ((dlL2 > 0 && g_dlTokens <= 0) || (p->t && p->t->dlLimit > 0 && p->t->dlTokens <= 0)) break;
                        int allow = 65536;
                        if (dlL2 > 0) allow = std::min(allow, (int)std::max(g_dlTokens, 4096.0));
                        if (p->t && p->t->dlLimit > 0) allow = std::min(allow, (int)std::max(p->t->dlTokens, 4096.0));
                        DoRead(p, allow);
                    }
                    if (p->dead) continue;
                    ServeUploads(p);
                    if (!p->outbuf.empty()) DoWrite(p);
                }
                UtpTick();
            }
            // flush any freshly queued output without waiting a full cycle
            for (auto t : g_torrents) for (auto p : t->peers) if (!p->dead && !p->connecting && !p->outbuf.empty() && p->s != INVALID_SOCKET) DoWrite(p);
            ProcessAnnounceResults();
            { DiskResult dr; while (DiskPopResult(dr)) OnDiskResult(dr); }
            ProcessWebSeedResults();
            u64 now = NowMs();
            if (now - lastTick >= 1000) { double secs = (now - lastTick) / 1000.0; lastTick = now; Tick(secs); }
            if (now - lastConnect >= 250) { lastConnect = now; ConnectRound(); for (auto t : g_torrents) SuperTick(t); }
            { static u64 lastAuto = 0; if (now - lastAuto >= 1000) { lastAuto = now; AutoTick(now); RtcTick(now); } RtcPump(); }
            if (now - lastWatch >= 5000) { lastWatch = now; WatchFolder(); }
            Sweep();
        }
    }
#ifdef _WIN32
    delete es;
#endif
    return 0;
}

// ============================================================== start / stop
static void OpenSockets() {
    if (!NetUdpAllowed() || NetBlocked()) { // strict proxy / kill switch: no listening sockets at all
        g_port = g_set.port; sockaddr_storage relay; int rl; if (NetBlocked() || !NetProxyUdpReady(relay, rl)) return;
        bool v6 = relay.ss_family == AF_INET6; SOCKET u = socket(relay.ss_family, SOCK_DGRAM, IPPROTO_UDP); if (u == INVALID_SOCKET) return; // one outgoing UDP socket on a random port, used only to talk to the proxy's relay
        sockaddr_in a4 = {}; a4.sin_family = AF_INET; a4.sin_addr.s_addr = INADDR_ANY; NetListenAddr4(a4); a4.sin_port = 0;
        sockaddr_in6 a6 = {}; a6.sin6_family = AF_INET6; a6.sin6_addr = in6addr_any; if (v6 && !NetListenAddr6(a6)) { closesocket(u); return; } a6.sin6_port = 0;
        if (bind(u, v6 ? (sockaddr*)&a6 : (sockaddr*)&a4, v6 ? (int)sizeof a6 : (int)sizeof a4) != 0) { closesocket(u); return; }
        u_long nb = 1; ioctlsocket(u, FIONBIO, &nb); TuneUdpSocket(u); DWORD no = FALSE, br; WSAIoctl(u, _WSAIOW(IOC_VENDOR, 12), &no, sizeof no, nullptr, 0, &br, nullptr, nullptr);
        (v6 ? g_udp6 : g_udp) = u; return;
    }
    for (int attempt = 0; attempt < 20; attempt++) {
        int port = g_set.port + attempt;
        SOCKET l = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in sa = {}; sa.sin_family = AF_INET; sa.sin_port = htons((u_short)port); sa.sin_addr.s_addr = INADDR_ANY; NetListenAddr4(sa);
        BOOL ex = TRUE; setsockopt(l, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (char*)&ex, sizeof ex);
        if (bind(l, (sockaddr*)&sa, sizeof sa) == 0 && listen(l, 64) == 0) {
            SOCKET u = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if (bind(u, (sockaddr*)&sa, sizeof sa) == 0) {
                u_long nb = 1; ioctlsocket(l, FIONBIO, &nb); ioctlsocket(u, FIONBIO, &nb);
                TuneUdpSocket(u);
                // ignore ICMP port-unreachable resets on the UDP socket
                DWORD no = FALSE, br; WSAIoctl(u, _WSAIOW(IOC_VENDOR, 12), &no, sizeof no, nullptr, 0, &br, nullptr, nullptr);
                g_listen = l; g_udp = u; g_port = port;
                // IPv6 listener on the same port (optional: fails quietly where IPv6 is unavailable)
                SOCKET l6 = socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP);
                if (l6 != INVALID_SOCKET) {
                    int on = 1; setsockopt(l6, IPPROTO_IPV6, IPV6_V6ONLY, (char*)&on, sizeof on);
                    sockaddr_in6 s6 = {}; s6.sin6_family = AF_INET6; s6.sin6_port = htons((u_short)port); s6.sin6_addr = in6addr_any;
                    if (!NetListenAddr6(s6)) { closesocket(l6); }
                    else if (bind(l6, (sockaddr*)&s6, sizeof s6) == 0 && listen(l6, 64) == 0) {
                        u_long nb6 = 1; ioctlsocket(l6, FIONBIO, &nb6); g_listen6 = l6;
                        SOCKET u6 = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
                        if (u6 != INVALID_SOCKET) {
                            setsockopt(u6, IPPROTO_IPV6, IPV6_V6ONLY, (char*)&on, sizeof on);
                            if (bind(u6, (sockaddr*)&s6, sizeof s6) == 0) {
                                ioctlsocket(u6, FIONBIO, &nb6); TuneUdpSocket(u6);
                                DWORD no6 = FALSE, br6; WSAIoctl(u6, _WSAIOW(IOC_VENDOR, 12), &no6, sizeof no6, nullptr, 0, &br6, nullptr, nullptr);
                                g_udp6 = u6;
                            } else closesocket(u6);
                        }
                    }
                    else closesocket(l6);
                }
                return;
            }
            closesocket(u);
        }
        closesocket(l);
    }
}
static void CloseSockets() {
    if (g_listen != INVALID_SOCKET) closesocket(g_listen); if (g_udp != INVALID_SOCKET) closesocket(g_udp); if (g_listen6 != INVALID_SOCKET) closesocket(g_listen6); if (g_udp6 != INVALID_SOCKET) closesocket(g_udp6);
    g_listen = g_udp = g_listen6 = g_udp6 = INVALID_SOCKET;
}
// network route changed (proxy / adapter / adapter address): drop every connection and re-open sockets on the new route
static void NetReroute() {
    for (auto t : g_torrents) for (auto p : t->peers) if (!p->dead) KillPeer(p);
    for (auto p : g_pending) if (!p->dead) KillPeer(p);
    CloseSockets(); g_port = 0; OpenSockets(); g_incomingSeen = false; DhtNetworkChanged();
    if (g_port && g_port != g_set.port) g_set.port = g_port;
    if (g_set.lsd && NetUdpAllowed() && !NetBound() && !NetProxyActive()) LsdOpen(); else LsdClose();
    StopUpnp(); StopNatPmp();
    if (!NetProxyActive() && !NetBound()) { if (g_set.upnp && g_port) StartUpnp(g_port); if (g_set.natpmp && g_port) StartNatPmp(g_port); }
    for (auto t : g_torrents) { for (auto& tr : t->trackers) tr.next = 0; }
}

// every file that should hold verified data must exist and be long enough
static bool FilesLookIntact(Torrent* t, int64_t savedAt = 0, const BVal* savedSizes = nullptr) {
    for (size_t i = 0; i < t->files.size(); i++) {
        const FileEnt& f = t->files[i]; if (f.pad || f.len == 0) continue;
        int a = (int)(f.off / t->pieceLen), b = (int)((f.off + f.len - 1) / t->pieceLen);
        int64_t need = 0;
        for (int p = b; p >= a; p--) {
            bool part = t->resumeParts.count(p) > 0;
            if (!t->have[p] && !part) continue;
            int64_t pe = part ? (int64_t)p * t->pieceLen + 1 : (int64_t)p * t->pieceLen + PieceSize(t, p);
            need = std::min(f.off + f.len, pe) - f.off; break;
        }
        if (need <= 0) continue;
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (!GetFileAttributesExW(FilePath(t, (int)i).c_str(), GetFileExInfoStandard, &fa)) return false;
        int64_t sz = ((int64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
        if (sz < need) return false;
        // validate against the resume data: a file modified long after the resume data was written (another program touched it), or one that no longer has the size recorded at save time
        // although the torrent has no write in progress for it, can hold data that no longer matches the bitfield. Data written between the last save and a crash is newer by seconds only (tolerance 10 min).
        if (savedAt > 0) { int64_t mt = (int64_t)((((uint64_t)fa.ftLastWriteTime.dwHighDateTime << 32) | fa.ftLastWriteTime.dwLowDateTime) / 10000000ULL) - 11644473600LL; if (mt > savedAt + 600) return false; }
        if (savedSizes && i < savedSizes->l.size() && savedSizes->l[i].t == BVal::INT && savedSizes->l[i].i >= 0 && sz < savedSizes->l[i].i - 0 && sz < f.len) return false; // shrank since the save
    }
    return true;
}

std::vector<std::string> PublicTrackers(); bool TrackerIsTail(const std::string& u); // engine_extra.cpp
static void AddDefaultTrackers(Torrent* t) {
    if (t->isPrivate) return; // BEP 27
    std::vector<std::string> list; if (g_set.addPublicTrackers) list = PublicTrackers();
    for (auto& u : ExtraTrackers()) list.push_back(u); // user-defined extra trackers (setting extraTrackers) go to every non-private torrent
    std::set<std::string> have; for (auto& tr : t->trackers) have.insert(tr.url);
    for (auto& u : list) {
        if (!have.insert(u).second) continue;
        Tracker tr; tr.url = u; tr.isDefault = true; tr.tail = TrackerIsTail(u);
        if (t->wasActive) tr.next = 0;
        t->trackers.push_back(tr);
    }
}
void ApplyPublicTrackersAll() { for (auto t : g_torrents) if (!t->removeReq) AddDefaultTrackers(t); }
static void RemoveDefaultTrackers(Torrent* t) {
    for (size_t i = 0; i < t->trackers.size();) { if (t->trackers[i].isDefault) t->trackers.erase(t->trackers.begin() + i); else i++; }
}

// A v2-only magnet can turn out to name a hybrid torrent. Its pieces are then downloaded the v1 way, and both swarms are joined.
static bool V2MagnetToHybrid(Torrent* t, const bytes& infoRaw) {
    if (!t->v2 || t->ih2.size() != 32) return true; BVal info; if (!BDecode(infoRaw, info) || info.str("pieces").empty()) return true;
    bytes v1 = Sha1Of(infoRaw.data(), infoRaw.size()); for (auto o : g_torrents) if (o != t && !o->removeReq && IhIs(o, v1)) return false; // already in the list under its v1 hash
    std::wstring rb = ResumeBase(t); for (auto x : { L".resume", L".meta", L".peers", L".resume.bak", L".layers", L".diary" }) DeleteFileW((rb + x).c_str());
    bytes old = t->ih; t->hyb = t->ih2; t->ih = v1; t->ih2.clear(); t->v2 = false; t->dirty = true; if (t->magnetDn.empty()) t->magnetDn = ToHex(old);
    for (auto p : t->peers) if (p->hsIh.empty()) p->hsIh = old; for (auto& c : t->cands) if (c.second.altIh.empty()) c.second.altIh = old; return true;
}
static void LoadTorrents() {
    std::wstring dir = g_dataDir + L"\\torrents";
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((dir + L"\\*.resume").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        bytes raw; BVal d; if (!ReadWholeFile(dir + L"\\" + fd.cFileName, raw) || !BDecode(raw, d) || d.t != BVal::DICT) {
            raw.clear(); d = BVal(); // damaged resume file: fall back to the last good copy (.bak)
            if (!ReadWholeFile(dir + L"\\" + fd.cFileName + L".bak", raw) || !BDecode(raw, d) || d.t != BVal::DICT) continue;
        }
        bytes ih = d.str("ih"); if (ih.size() != 20 || FindTorrentIh(ih)) continue;
        Torrent* t = new Torrent; t->id = g_nextId++; t->ih = ih; { bytes i2 = d.str("ih2"); if (i2.size() == 32) { t->ih2 = i2; t->v2 = true; } bytes hy = d.str("hy2"); if (hy.size() == 32) t->hyb = hy; }
        t->saveDir = FromUtf8(d.str("save")); t->name = FromUtf8(d.str("name")); t->userPaused = d.num("paused") != 0;
        t->downloaded = d.num("dl"); t->uploaded = d.num("ul"); t->seedSecs = d.num("ss"); t->addedTime = d.num("added"); t->completedTime = d.num("completed"); t->activeSecs = d.num("active");
        t->sequential = d.num("seq") != 0; t->superSeed = d.num("ss") != 0; t->forceStart = d.num("force") != 0; t->category = FromUtf8(d.str("cat"));
        t->dlLimit = (int)d.num("dll"); t->ulLimit = (int)d.num("ull"); t->queuePos = (int)d.num("q"); t->finishedStop = d.num("fin") != 0;
        t->source = FromUtf8(d.str("src")); t->startAfter = (int)d.num("after"); t->magnetDn = d.str("dn"); t->comment = FromUtf8(d.str("comment")); t->createdBy = FromUtf8(d.str("by"));
        if (const BVal* tl = d.get("trackers")) for (auto& u : tl->l) if (u.t == BVal::STR) AddTrackerUrl(t, u.s);
        if (const BVal* wl = d.get("ws")) for (auto& u : wl->l) if (u.t == BVal::STR) AddWebSeed(t, u.s);
        bytes meta;
        bool metaOk = false; if (ReadWholeFile(ResumeBase(t) + L".meta", meta)) { if (!t->ih2.empty()) { uint8_t h[32]; Sha256Bin(meta.data(), meta.size(), h); metaOk = memcmp(h, t->ih2.data(), 32) == 0; } else metaOk = Sha1Of(meta.data(), meta.size()) == ih; }
        if (metaOk) {
            bool wasV2 = t->v2; V2MagnetToHybrid(t, meta); bool conv = wasV2 && !t->v2; // saved by a version before 2.1.2
            std::wstring err; if (t->v2) { bytes lr; if (ReadWholeFile(ResumeBase(t) + L".layers", lr)) V2LoadLayers(t, lr); }
            if (SetupFromInfo(t, meta, err)) {
                if (conv) SaveMeta(t);
                if (const BVal* pr = d.get("prio")) for (size_t i = 0; i < pr->l.size() && i < t->files.size(); i++) t->files[i].prio = (int)pr->l[i].i;
                ComputePiecePrio(t);
                bytes bf = d.str("have");
                if ((int)bf.size() == (t->numPieces + 7) / 8) for (int i = 0; i < t->numPieces; i++) if ((uint8_t)bf[i / 8] & (0x80 >> (i % 8))) { t->have[i] = true; t->haveCnt++; }
                RecountMissing(t);
                if (t->completedTime && t->wantedMissing == 0) for (auto& tr : t->trackers) tr.completedSent = true;
                if (const BVal* pl = d.get("parts")) for (auto& e : pl->l) {
                    if (e.t != BVal::STR || e.s.size() < 5) continue;
                    int idx = (int)RdU32(e.s.data()); if (idx < 0 || idx >= t->numPieces || t->have[idx]) continue;
                    t->resumeParts[idx] = std::vector<uint8_t>(e.s.begin() + 4, e.s.end());
                }
                if ((t->haveCnt > 0 || !t->resumeParts.empty()) && DriveMissingNow(t)) t->driveAway = true; // the drive is not connected: keep the verified-piece map and wait for it
                else if ((t->haveCnt > 0 || !t->resumeParts.empty()) && !FilesLookIntact(t, d.num("v") >= 2 ? d.num("sv") : 0, d.get("fsz"))) t->recheckReq = true; // files missing / truncated / changed behind our back: only then a full recheck
                else FloorDownloaded(t);
                { int64_t np0 = d.num("np"); if (np0 && np0 != t->numPieces) { t->have.assign(t->numPieces, false); t->haveCnt = 0; t->resumeParts.clear(); RecountMissing(t); t->recheckReq = true; } } // piece count differs from the saved bitfield: do not trust it

            } else { t->error = err; t->state = TS_ERROR; }
        }
        bytes pl = d.str("peers"); std::vector<Addr> v; for (size_t i = 0; i + 6 <= pl.size(); i += 6) v.push_back(Addr::Compact(pl.data() + i));
        bytes pl6 = d.str("peers6"); for (size_t i = 0; i + 18 <= pl6.size(); i += 18) v.push_back(Addr::Compact6(pl6.data() + i));
        AddPeersToTorrent(t, v, 0);
        LoadPeerCache(t); // WP8: richer per-peer memory (transport, mode, quality); fills in what the old resume list lacks
        AddDefaultTrackers(t);
        g_torrents.push_back(t);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(g_torrents.begin(), g_torrents.end(), [](Torrent* a, Torrent* b) { return a->queuePos < b->queuePos; });
    for (size_t i = 0; i < g_torrents.size(); i++) g_torrents[i]->queuePos = (int)i;
}

bool CoreFilesIntact(Torrent* t) { return FilesLookIntact(t); }
bool eng::Start(const std::wstring& dataDir) {
    InitializeCriticalSection(&g_cs); InitializeCriticalSection(&g_rcs);
    WSADATA wd; if (WSAStartup(MAKEWORD(2, 2), &wd) != 0) return false;
    g_dataDir = dataDir; MakeDirs(dataDir); MakeDirs(dataDir + L"\\torrents");
    g_peerId = APP_PEERID; g_peerId += RandBytes(12);
    for (size_t i = 8; i < 20; i++) g_peerId[i] = "0123456789abcdefghijklmnopqrstuvwxyz"[(uint8_t)g_peerId[i] % 36];
    g_startedAt = NowMs(); LoadSettings(); { auto it = g_set.x.find("extraTrackers"); if (it != g_set.x.end()) SetExtraTrackersText(it->second); } NetApply(g_set); AcctInit(); ProvInit();
#ifdef BITTI_ANDROID
    if (getenv("BITTI_OFFLINE")) g_set.XSet("offline", 1); if (getenv("BITTI_HOLD")) NetHold(true); // a VPN binding or proxy is on: wait for the app's settings
    // Android daemon switches (set by android_main from its command line): UPnP/NAT-PMP on unless disabled, local discovery only when the app holds a multicast lock
    if (getenv("BITTI_NO_UPNP")) { g_set.upnp = false; g_set.natpmp = false; } else { g_set.upnp = true; g_set.natpmp = true; }
    g_set.lsd = getenv("BITTI_LSD") != nullptr;
#endif
    OpenSockets();
    if (g_port && g_port != g_set.port) { g_set.port = g_port; }
    SaveSettings();
    bytes dht; ReadWholeFile(dataDir + L"\\dht.dat", dht); DhtInit(dht);
    if (g_set.ipFilter && !g_set.ipFilterPath.empty()) eng::LoadIpFilter(g_set.ipFilterPath);
    DiskStart();
    LoadTorrents(); AutoInit();
    if (g_set.lsd && NetUdpAllowed() && !NetBound() && !NetProxyActive()) LsdOpen();
    g_running = true;
    StartTrackerListUpdater(); InsightStart();
    if (!NetProxyActive() && !NetBound()) { if (g_set.upnp && g_port) StartUpnp(g_port); if (g_set.natpmp && g_port) StartNatPmp(g_port); } else if (!NetProxyActive() && g_set.natpmp && g_port) StartNatPmp(g_port); // bound to a VPN adapter: ask its gateway for the forwarded port
    g_thread = CreateThread(nullptr, 0, EngineThread, nullptr, 0, nullptr);
    return g_port != 0;
}

static void DbgCheck(const char* where) {
#ifndef _WIN32
    if (!getenv("TCHECK")) return;
    for (auto t : g_torrents) if (t->hasMeta) { int64_t acc = 0; for (int i = 0; i < t->numPieces; i++) if (t->have[i] || t->writing[i]) acc += PieceSize(t, i); for (auto& kv : t->parts) acc += (int64_t)kv.second.recv * BLOCK; { int rb = 0; for (auto& kv : t->parts) rb += kv.second.recv; int wc = 0; for (int i = 0; i < t->numPieces; i++) wc += t->writing[i]; DBG("%s acc=%lld down=%lld parts=%d have=%d wcnt=%d wflags=%d rb=%d", where, (long long)acc, (long long)t->downloaded, (int)t->parts.size(), t->haveCnt, t->writingCnt, wc, rb); } }
#else
    (void)where;
#endif
}
void eng::Stop() {
    if (!g_running) return;
    eng::RpcStop(); eng::IrcStop();
    { Lock l; DbgCheck("stop0"); AcctFlush(true); }
    g_running = false;
    WaitForSingleObject(g_thread, 5000); RtcStop();
    { Lock l; AutoShutdown(); }
    { Lock l; DbgCheck("stop1"); }
    { Lock l; for (auto t : g_torrents) { t->checkCancel = true; t->moveCancel = true; } }
    for (int k = 0; k < 6000; k++) { // a running storage move finishes or rolls back first
        bool busy = false; { Lock l; for (auto t : g_torrents) if (t->moveThread) busy = true; }
        if (!busy) break; Sleep(50);
    }
    {
        Lock l;
        for (auto t : g_torrents) {
            for (size_t i = 0; i < t->trackers.size(); i++) if (!t->trackers[i].ws && t->trackers[i].startedSent && IsActiveState(t->state)) StartAnnounce(t, (int)i, "stopped");
            FlushPartials(t);
            { int rb = 0; for (auto& kv : t->parts) rb += kv.second.recv; DBG("pre-stop parts=%d recvblocks=%d have=%d writing=%d down=%lld", (int)t->parts.size(), rb, t->haveCnt, t->writingCnt, (long long)t->downloaded); }
        }
    }
    DiskStop(); // completes every queued piece / partial-block write
    {
        Lock l;
        DiskResult dr; while (DiskPopResult(dr)) OnDiskResult(dr);
        for (auto t : g_torrents) { { int rb = 0; for (auto& kv : t->parts) rb += kv.second.recv; DBG("stop save parts=%d recvblocks=%d have=%d writing=%d wasted=%lld down=%lld", (int)t->parts.size(), rb, t->haveCnt, t->writingCnt, (long long)t->wasted, (long long)t->downloaded); } SaveResume(t); CloseFiles(t->fh); }
        WriteWholeFileAtomic(g_dataDir + L"\\dht.dat", DhtSave());
        SaveSettings();
        LsdClose();
    }
    StopUpnp(); StopNatPmp();
    Sleep(300); // let "stopped" announces leave
}

Settings eng::GetSettings() { Lock l; return g_set; }
static DWORD WINAPI IpFilterThread(LPVOID arg) { std::wstring* p = (std::wstring*)arg; eng::LoadIpFilter(*p); delete p; return 0; }
void eng::SetSettings(const Settings& s) {
    Lock l; bool portChange = s.port != g_set.port;
    bool lsdChange = s.lsd != g_set.lsd, pubChange = s.addPublicTrackers != g_set.addPublicTrackers;
    { auto oe = g_set.x.find("extraTrackers"); auto ne = s.x.find("extraTrackers"); std::string o = oe == g_set.x.end() ? "" : oe->second, n = ne == s.x.end() ? "" : ne->second; if (o != n) { pubChange = true; SetExtraTrackersText(n); } } // WP9: global extra trackers
    bool ipfChange = s.ipFilter != g_set.ipFilter || s.ipFilterPath != g_set.ipFilterPath;
    g_set = s; g_settingsDirty = true;
    bool netChg = NetApply(g_set);
    if (g_set.encryption < 0 || g_set.encryption > 2) g_set.encryption = 1;
    if (lsdChange) { if (g_set.lsd && NetUdpAllowed() && !NetBound() && !NetProxyActive()) LsdOpen(); else LsdClose(); }
    if (netChg && !portChange) NetReroute();
    if (pubChange) for (auto t : g_torrents) { RemoveDefaultTrackers(t); AddDefaultTrackers(t); }
    if (ipfChange) {
        std::wstring* path = new std::wstring(g_set.ipFilter ? g_set.ipFilterPath : L"");
        HANDLE h = CreateThread(nullptr, 0, IpFilterThread, path, 0, nullptr); if (h) CloseHandle(h); else delete path;
    }
    if (g_set.maxPeersGlobal > 2000) g_set.maxPeersGlobal = 2000; if (g_set.maxPeersPerTorrent < 5) g_set.maxPeersPerTorrent = 5; if (g_set.uploadSlots < 1) g_set.uploadSlots = 1;
    if (portChange && s.port > 0 && s.port < 65536) {
        if (g_listen != INVALID_SOCKET) closesocket(g_listen); if (g_udp != INVALID_SOCKET) closesocket(g_udp); if (g_listen6 != INVALID_SOCKET) closesocket(g_listen6); if (g_udp6 != INVALID_SOCKET) closesocket(g_udp6);
        g_listen = g_udp = g_listen6 = g_udp6 = INVALID_SOCKET; g_port = 0; OpenSockets(); g_set.port = g_port; g_incomingSeen = false;
        if (!NetProxyActive() && !NetBound()) { if (g_set.upnp && g_port) StartUpnp(g_port); StopNatPmp(); if (g_set.natpmp && g_port) StartNatPmp(g_port); }
    }
}

// ============================================================== API: adding
struct MetaJob { bytes ih; std::string url; }; // a .torrent address named by the magnet itself (xs=)
static DWORD WINAPI MagnetSourceThread(LPVOID arg);
static int FinishAdd(Torrent* t, const std::wstring& saveDir, bool paused, const std::wstring& category) {
    t->id = g_nextId++; t->saveDir = (saveDir.empty() || saveDir.find_first_not_of(L" ") == std::wstring::npos) ? g_set.downloadDir : saveDir; t->userPaused = paused; t->category = category;
    { bool cs = false; t->saveDir = AutoPreAdd(t, t->saveDir, cs); t->crossSeed = cs; if (t->hasMeta) AutoOnMeta(t); }
    t->addedTime = UnixNow(); int maxq = -1; for (auto o : g_torrents) maxq = std::max(maxq, o->queuePos); t->queuePos = maxq + 1;
    AddDefaultTrackers(t);
    g_torrents.push_back(t);
    if (t->hasMeta) {
        SaveMeta(t);
        bool anyExists = false; for (size_t i = 0; i < t->files.size() && !anyExists; i++) if (!t->files[i].pad && GetFileAttributesW(FilePath(t, (int)i).c_str()) != INVALID_FILE_ATTRIBUTES) anyExists = true;
        if (anyExists) StartCheck(t);
        CreateEmptyFiles(t);
    }
    SaveResume(t);
    return t->id;
}

static Torrent* ParseTorrentData(const bytes& data, std::wstring& err) {
    BDecoder dec(data); BVal root = dec.parse();
    if (dec.err || root.t != BVal::DICT || !dec.infoEnd) { err = L"Not a valid .torrent file"; return nullptr; }
    bytes infoRaw = data.substr(dec.infoStart, dec.infoEnd - dec.infoStart);
    Torrent* t = new Torrent; t->ih = Sha1Of(infoRaw.data(), infoRaw.size());
    { BVal iv; if (BDecode(infoRaw, iv) && iv.num("meta version") == 2 && iv.str("pieces").empty()) { // pure v2: the 20-byte swarm id is the truncated SHA-256
        uint8_t h[32]; Sha256Bin(infoRaw.data(), infoRaw.size(), h); t->ih2.assign((char*)h, 32); t->ih = t->ih2.substr(0, 20); t->v2 = true;
        if (const BVal* pl = root.get("piece layers")) if (pl->t == BVal::DICT) for (auto& kv : pl->d) if (kv.second.t == BVal::STR) t->layers[kv.first] = kv.second.s; } }
    if (!SetupFromInfo(t, infoRaw, err)) { delete t; return nullptr; }
    if (const BVal* al = root.get("announce-list")) for (auto& tier : al->l) for (auto& u : tier.l) if (u.t == BVal::STR) AddTrackerUrl(t, u.s);
    bytes ann = root.str("announce"); if (!ann.empty()) AddTrackerUrl(t, ann);
    t->comment = FromUtf8(root.str("comment.utf-8", root.str("comment"))); t->createdBy = FromUtf8(root.str("created by"));
    if (const BVal* ul = root.get("url-list")) {
        if (ul->t == BVal::STR) AddWebSeed(t, ul->s);
        else if (ul->t == BVal::LIST) for (auto& u : ul->l) if (u.t == BVal::STR) AddWebSeed(t, u.s);
    }
    return t;
}

bool eng::PeekTorrent(const bytes& data, std::wstring& name, std::vector<FileSnap>& files, std::wstring& err, std::wstring* hashHex) {
    Torrent* t = ParseTorrentData(data, err); if (!t) return false;
    name = t->name; files.clear();
    for (auto& f : t->files) if (!f.pad) { FileSnap s; s.path = f.path; s.size = f.len; s.prio = 1; files.push_back(s); }
    if (hashHex) *hashHex = FromUtf8(ToHex(t->ih));
    delete t; return true;
}

static int AddTorrentDataSrc(const bytes& data, const std::wstring& saveDir, bool paused, std::wstring& err, const std::vector<int>* prios, const std::wstring& category, const std::wstring& src);
int eng::AddTorrentData(const bytes& data, const std::wstring& saveDir, bool paused, std::wstring& err, const std::vector<int>* prios, const std::wstring& category) { return AddTorrentDataSrc(data, saveDir, paused, err, prios, category, L".torrent data (from a link, RSS or another app)"); }
static int AddTorrentDataSrc(const bytes& data, const std::wstring& saveDir, bool paused, std::wstring& err, const std::vector<int>* prios, const std::wstring& category, const std::wstring& src) {
    Torrent* t = ParseTorrentData(data, err); if (!t) return 0; t->source = src;
    Lock l;
    if (BeingRemoved(t->ih)) { err = L"This torrent is still being removed \x2014 try again in a moment"; delete t; return 0; }
    Torrent* ex = FindTorrentIh(t->ih); if (!ex && t->hyb.size() == 32) ex = FindTorrentIh(t->hyb.substr(0, 20));
    if (ex) {
        for (auto& tr : t->trackers) AddTrackerUrl(ex, tr.url);
        for (auto& w : t->webSeeds) AddWebSeed(ex, w.url);
        if (!ex->hasMeta && V2MagnetToHybrid(ex, t->infoRaw)) { std::wstring e2; if (SetupFromInfo(ex, t->infoRaw, e2)) OnMetaReady(ex); }
        err = L"This torrent is already in the list"; int id = ex->id; delete t; return id;
    }
    if (prios) { size_t k = 0; for (auto& f : t->files) { if (f.pad) continue; if (k < prios->size()) f.prio = (*prios)[k]; k++; } ComputePiecePrio(t); }
    return FinishAdd(t, saveDir, paused, category);
}
int eng::AddTorrentFile(const std::wstring& path, const std::wstring& saveDir, bool paused, std::wstring& err, const std::vector<int>* prios, const std::wstring& category) {
    bytes data; if (!ReadWholeFile(path, data)) { err = L"Cannot read file"; return 0; }
    size_t sl = path.find_last_of(L"\\/"); return AddTorrentDataSrc(data, saveDir, paused, err, prios, category, L".torrent file: " + (sl == std::wstring::npos ? path : path.substr(sl + 1)));
}

// itorrents.org was taken over in 2026 and handed out altered torrents. The hash check would refuse them, but asking alone gives away what is wanted.
bool KnownBadSource(const std::string& url) {
    size_t a = url.find("://"); if (a == std::string::npos) return false; std::string h = url.substr(a + 3); h = h.substr(0, h.find_first_of("/?#")); size_t at = h.rfind('@'); if (at != std::string::npos) h = h.substr(at + 1); h = h.substr(0, h.find(':'));
    for (auto& c : h) c = (char)tolower((unsigned char)c); while (!h.empty() && h.back() == '.') h.pop_back(); const std::string bad = "itorrents.org"; return h == bad || (h.size() > bad.size() && h.compare(h.size() - bad.size() - 1, std::string::npos, "." + bad) == 0);
}
int eng::AddMagnet(const std::string& uriIn, const std::wstring& saveDir, bool paused, std::wstring& err, const std::wstring& category) {
    bytes ih2m;
    std::string uri = uriIn; while (!uri.empty() && isspace((unsigned char)uri.back())) uri.pop_back(); while (!uri.empty() && isspace((unsigned char)uri[0])) uri.erase(0, 1);
    bytes ih; std::string dn; std::vector<std::string> trs, wss, pes, xss; std::string so;
    // a bare 40-hex or 32-base32 info-hash is accepted too
    if (uri.size() == 40 && FromHex(uri, ih)) {}
    else if (uri.size() == 32 && FromBase32(uri, ih) && ih.size() == 20) {}
    else {
        if (_strnicmp(uri.c_str(), "magnet:?", 8) != 0) { err = L"Not a magnet link"; return 0; }
        size_t pos = 8;
        while (pos < uri.size()) {
            size_t amp = uri.find('&', pos); if (amp == std::string::npos) amp = uri.size();
            std::string kv = uri.substr(pos, amp - pos); pos = amp + 1;
            size_t eq = kv.find('='); if (eq == std::string::npos) continue;
            std::string k = kv.substr(0, eq), v = UrlDecode(kv.substr(eq + 1));
            if (k == "xt" || k.compare(0, 3, "xt.") == 0) {
                if (_strnicmp(v.c_str(), "urn:btih:", 9) == 0) { std::string h = v.substr(9); bytes b; if (h.size() == 40 && FromHex(h, b)) ih = b; else if (h.size() == 32 && FromBase32(h, b) && b.size() == 20) ih = b; }
                else if (_strnicmp(v.c_str(), "urn:btmh:1220", 13) == 0 && v.size() == 13 + 64) { bytes b; if (FromHex(v.substr(13), b)) ih2m = b; }
            } else if (k == "dn") dn = v;
            else if (k == "so") so = v.substr(0, 4000); // BEP 53: only these files
            else if (k == "ws" || k.compare(0, 3, "ws.") == 0) wss.push_back(v);
            else if (k == "tr" || k.compare(0, 3, "tr.") == 0) trs.push_back(v);
            else if (k == "x.pe" || k.compare(0, 5, "x.pe.") == 0) { if (pes.size() < 16 && v.size() < 270) pes.push_back(v); } // ip:port, [ipv6]:port or host:port (handled by eng::AddPeer below)
            else if (k == "xs" || k.compare(0, 3, "xs.") == 0) { if (xss.size() < 3 && v.size() < 600 && (!_strnicmp(v.c_str(), "http://", 7) || !_strnicmp(v.c_str(), "https://", 8))) xss.push_back(v); } // exact source: a .torrent URL named by the magnet itself ('as' is ignored)
        }
    }
    bytes hyb; if (ih.size() != 20 && ih2m.size() == 32) ih = ih2m.substr(0, 20); else { hyb.swap(ih2m); } // btmh only: v2 swarm. Both hashes: a hybrid torrent, both swarms
    if (ih.size() != 20) { err = L"The magnet link has no valid BitTorrent info-hash (btih or btmh)"; return 0; }
    Lock l;
    if (BeingRemoved(ih)) { err = L"This torrent is still being removed \x2014 try again in a moment"; return 0; }
    Torrent* ex = FindTorrentIh(ih); if (!ex && hyb.size() == 32) ex = FindTorrentIh(hyb.substr(0, 20)); if (ex) { for (auto& u : trs) AddTrackerUrl(ex, u); for (auto& hp : pes) eng::AddPeer(ex->id, hp); err = L"This torrent is already in the list"; return ex->id; }
    Torrent* t = new Torrent; t->ih = ih; t->ih2 = ih2m; t->v2 = !ih2m.empty(); t->hyb = hyb; t->magnetDn = dn; t->selectOnly = so; t->source = L"Magnet link";
    t->name = dn.empty() ? FromUtf8(ToHex(ih)) : SanitizeComponent(FromUtf8(dn));
    for (auto& u : trs) AddTrackerUrl(t, u);
    for (auto& u : wss) AddWebSeed(t, u);
    int newId = FinishAdd(t, saveDir, paused, category);
    for (auto& hp : pes) eng::AddPeer(newId, hp); // numeric addresses are added at once; a host name is resolved on a worker thread
    for (auto& u : xss) if (!KnownBadSource(u)) { HANDLE h = CreateThread(nullptr, 0, MagnetSourceThread, new MetaJob{ ih, u }, 0, nullptr); if (h) CloseHandle(h); }
    return newId;
}

// ============================================================== API: control
struct PeerResolveJob { int id; std::string host; int port; };
static DWORD WINAPI PeerResolveThread(LPVOID arg) {
    PeerResolveJob* j = (PeerResolveJob*)arg; if (NetBlocked() || NetProxyPeers()) { delete j; return 0; } // the lookup itself would go around the proxy
    addrinfo hints = {}, *res = nullptr; hints.ai_family = AF_UNSPEC; hints.ai_socktype = SOCK_STREAM; std::vector<Addr> v;
    if (NetLookup(j->host.c_str(), std::to_string(j->port).c_str(), &hints, &res) == 0 && res) {
        for (addrinfo* p = res; p && v.size() < 4; p = p->ai_next) { if (p->ai_family == AF_INET) { Addr a = Addr::From(*(sockaddr_in*)p->ai_addr); v.push_back(a); } else if (p->ai_family == AF_INET6) v.push_back(Addr::From6(*(sockaddr_in6*)p->ai_addr)); }
        freeaddrinfo(res);
    }
    { Lock l; if (Torrent* t = FindTorrent(j->id)) { AddPeersToTorrent(t, v, 0); for (auto& a : v) { auto it = t->cands.find(a); if (it != t->cands.end()) { it->second.lastTry = 0; it->second.fails = 0; it->second.banned = false; } } } }
    delete j; return 0;
}
// manual peer: "1.2.3.4:6881", "[::1]:6881" or "host.example:6881" (names are resolved on a worker thread, so the call never blocks)
bool eng::AddPeer(int id, const std::string& hostPort) {
    Lock l; Torrent* t = FindTorrent(id); if (!t) return false;
    size_t col = hostPort.rfind(':'); if (col == std::string::npos) return false;
    std::string h = hostPort.substr(0, col); if (h.size() > 2 && h[0] == '[') h = h.substr(1, h.size() - 2);
    int port = atoi(hostPort.c_str() + col + 1); if (port <= 0 || port > 65535 || h.empty() || h.size() > 253) return false;
    Addr a; a.port = (uint16_t)port; in_addr v4; in6_addr v6;
    if (inet_pton(AF_INET, h.c_str(), &v4) == 1) a.ip = ntohl(v4.s_addr); else if (inet_pton(AF_INET6, h.c_str(), &v6) == 1) { a.is6 = true; memcpy(a.ip6, &v6, 16); a.hash6(); }
    else { // a host name
        for (char ch : h) if (!(isalnum((unsigned char)ch) || ch == '-' || ch == '.' || ch == '_')) return false;
        PeerResolveJob* j = new PeerResolveJob{ id, h, port }; HANDLE th = CreateThread(nullptr, 256 * 1024, PeerResolveThread, j, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr); if (th) { CloseHandle(th); return true; } delete j; return false;
    }
    AddPeersToTorrent(t, { a }, 0);
    auto it = t->cands.find(a); if (it != t->cands.end()) { it->second.lastTry = 0; it->second.fails = 0; it->second.banned = false; }
    return true;
}
void eng::Pause(int id) { Lock l; if (Torrent* t = FindTorrent(id)) { t->userPaused = true; if (t->state == TS_ERROR) t->state = TS_PAUSED; t->dirty = true; } }
void eng::Resume(int id) { Lock l; if (Torrent* t = FindTorrent(id)) { if (t->state == TS_DONE) t->ignoreRatio = true; if (t->userPaused && t->reality >= 3) t->realityOk = true; t->userPaused = false; t->finishedStop = false; if (t->state == TS_ERROR) { t->error.clear(); t->state = TS_PAUSED; } t->dirty = true; } }
void eng::PauseAll() { Lock l; for (auto t : g_torrents) t->userPaused = true; }
void eng::ResumeAll() { Lock l; for (auto t : g_torrents) { t->userPaused = false; if (t->state == TS_ERROR) { t->error.clear(); t->state = TS_PAUSED; } } }
void eng::SetForceStart(int id, bool on) { Lock l; if (Torrent* t = FindTorrent(id)) { t->forceStart = on; if (on) { t->userPaused = false; t->finishedStop = false; } } }
void eng::Remove(int id, bool del) { Lock l; if (Torrent* t = FindTorrent(id)) { t->removeReq = del ? 2 : 1; t->checkCancel = true; t->moveCancel = true; } }
void eng::Recheck(int id) { Lock l; if (Torrent* t = FindTorrent(id)) t->recheckReq = true; }
// the magnet's own .torrent address: accepted only if SHA-1(info) matches the magnet. File lists otherwise come from peers; BITTI asks no public cache.
static DWORD WINAPI MagnetSourceThread(LPVOID arg) {
    MetaJob* job = (MetaJob*)arg; bytes* ih = &job->ih; const std::string& url = job->url;
    bytes body; std::wstring err;
    if (HttpFetch(url, body, err, 64 << 20)) {
        BDecoder dec(body); BVal root = dec.parse();
        if (!dec.err && root.t == BVal::DICT && dec.infoEnd) {
            bytes info = body.substr(dec.infoStart, dec.infoEnd - dec.infoStart);
            if (Sha1Of(info.data(), info.size()) == *ih) {
                Lock l; Torrent* t = FindTorrentIh(*ih); std::wstring e2;
                if (t && !t->hasMeta && SetupFromInfo(t, info, e2)) OnMetaReady(t);
            }
        }
    }
    delete job; return 0;
}
void eng::FindMorePeers(int id) { Lock l; if (Torrent* t = FindTorrent(id)) { FindMore(t, true); } }
void eng::Reannounce(int id) { Lock l; if (Torrent* t = FindTorrent(id)) { for (auto& tr : t->trackers) if (!tr.busy) { tr.next = 0; tr.force = true; } t->lastDht = 0; } } // force: a manual reannounce ignores the tracker health table
void eng::SetSequential(int id, bool on) { Lock l; if (Torrent* t = FindTorrent(id)) t->sequential = on; }
void eng::SetSuperSeed(int id, bool on) { // people who are connected already know what we have: only new connections are treated this way
    Lock l; if (Torrent* t = FindTorrent(id)) { t->superSeed = on; t->dirty = true; }
}
void eng::SetTorrentLimits(int id, int d, int u) { Lock l; if (Torrent* t = FindTorrent(id)) { t->dlLimit = std::max(0, d); t->ulLimit = std::max(0, u); } }
void eng::SetCategory(int id, const std::wstring& c) { Lock l; if (Torrent* t = FindTorrent(id)) { t->category = c; SaveResume(t); } }
void eng::AddTrackers(int id, const std::vector<std::string>& urls) { Lock l; if (Torrent* t = FindTorrent(id)) { for (auto& u : urls) AddTrackerUrl(t, u); SaveResume(t); } }
static bool ValidTrackerUrl(const std::string& u) { if (u.size() < 9 || u.size() > 300) return false; if (u.find_first_of(" \t\r\n") != std::string::npos) return false; return !u.compare(0, 7, "http://") || !u.compare(0, 8, "https://") || !u.compare(0, 6, "udp://") || IsWsUrl(u); }
int eng::AddTrackersEx(int id, const std::vector<std::string>& urls, std::vector<std::string>& rejected, bool& isPrivate) {
    Lock l; Torrent* t = FindTorrent(id); isPrivate = false; if (!t) return -1;
    if (t->isPrivate) { isPrivate = true; for (auto& u : urls) rejected.push_back(u); return 0; } // BEP 27: a private torrent only ever talks to its own trackers
    int n = 0;
    for (auto u : urls) {
        while (!u.empty() && isspace((unsigned char)u.back())) u.pop_back(); while (!u.empty() && isspace((unsigned char)u[0])) u.erase(0, 1);
        if (!ValidTrackerUrl(u)) { rejected.push_back(u); continue; }
        bool have = false; for (auto& tr : t->trackers) if (tr.url == u) { have = true; if (tr.isDefault) { tr.isDefault = false; tr.manual = true; n++; } } // a built-in entry the user adds by hand becomes the user's own (never skipped, kept in the resume data)
        if (have) continue;
        Tracker tr; tr.url = u; tr.ws = IsWsUrl(u); tr.manual = true; tr.next = 0; t->trackers.push_back(tr); n++;
    }
    if (n) SaveResume(t);
    return n;
}
int eng::RemoveTracker(int id, const std::string& url) {
    Lock l; Torrent* t = FindTorrent(id); if (!t) return 0;
    for (size_t i = 0; i < t->trackers.size(); i++) if (t->trackers[i].url == url) {
        if (t->trackers[i].isDefault) return -1;
        t->trackers.erase(t->trackers.begin() + i); SaveResume(t); return 1;
    }
    return 0;
}
void eng::GetWebSeeds(int id, std::vector<WebSeedSnap>& out) {
    Lock l; out.clear(); Torrent* t = FindTorrent(id); if (!t) return;
    for (auto& w : t->webSeeds) { WebSeedSnap s; s.url = FromUtf8(w.url); s.status = w.status; s.bytes = w.bytes; s.rate = w.dl.rate; s.active = w.active; s.fails = w.fails; out.push_back(s); }
}
bool eng::DhtScrape(int id, int64_t& seeds, int64_t& peers, int64_t& ageSec, bool& pending) {
    Lock l; Torrent* t = FindTorrent(id); if (!t) return false; u64 now = NowMs();
    seeds = t->dhtSeeds; peers = t->dhtPeersEst; ageSec = t->dhtScrapeAt ? (int64_t)((now - t->dhtScrapeAt) / 1000) : -1; pending = t->dhtScrapeAsked && (!t->dhtScrapeAt || t->dhtScrapeAsked > t->dhtScrapeAt);
    if (!t->isPrivate && g_set.dht && (!t->dhtScrapeAsked || now - t->dhtScrapeAsked > 300000) && DhtScrapeStart(t)) { t->dhtScrapeAsked = now; pending = true; }
    return true;
}
void eng::SetFilePriority(int id, int fi, int prio) {
    Lock l; Torrent* t = FindTorrent(id); if (!t) return;
    int k = 0;
    for (auto& f : t->files) { if (f.pad) continue; if (k == fi) { f.prio = prio; break; } k++; }
    if (t->hasMeta) {
        ComputePiecePrio(t);
        for (auto it = t->parts.begin(); it != t->parts.end();) { if (!t->pprio[it->first]) { auto nx = std::next(it); ErasePart(t, it); it = nx; } else ++it; }
        for (auto p : t->peers) { if (!p->handshook || p->dead) continue; for (auto it = p->out.begin(); it != p->out.end();) { if (!t->pprio[it->piece]) it = p->out.erase(it); else ++it; } SetInterested(p, PeerHasWanted(t, p)); }
        CreateEmptyFiles(t);
        if (!IsComplete(t)) { t->finishedStop = false; if (t->state == TS_SEEDING || t->state == TS_DONE) t->state = TS_PAUSED; }
    }
    SaveResume(t);
}
void eng::MoveQueue(int id, int delta) {
    Lock l; std::vector<Torrent*> v = g_torrents;
    std::sort(v.begin(), v.end(), [](Torrent* a, Torrent* b) { return a->queuePos < b->queuePos; });
    int i = -1; for (int k = 0; k < (int)v.size(); k++) if (v[k]->id == id) i = k; if (i < 0) return;
    int j = delta <= -1000 ? 0 : delta >= 1000 ? (int)v.size() - 1 : std::max(0, std::min((int)v.size() - 1, i + delta));
    Torrent* t = v[i]; v.erase(v.begin() + i); v.insert(v.begin() + j, t);
    for (size_t k = 0; k < v.size(); k++) v[k]->queuePos = (int)k;
}
std::string eng::GetMagnet(int id) {
    Lock l; Torrent* t = FindTorrent(id); if (!t) return "";
    std::string m = t->v2 && t->ih2.size() == 32 ? "magnet:?xt=urn:btmh:1220" + ToHex(t->ih2) + "&dn=" + UrlEncode(ToUtf8(t->name)) : "magnet:?xt=urn:btih:" + ToHex(t->ih) + (t->hyb.size() == 32 ? "&xt=urn:btmh:1220" + ToHex(t->hyb) : "") + "&dn=" + UrlEncode(ToUtf8(t->name));
    for (auto& tr : t->trackers) m += "&tr=" + UrlEncode(tr.url);
    return m;
}
bool eng::ExportTorrent(int id, const std::wstring& path) {
    Lock l; Torrent* t = FindTorrent(id); if (!t || !t->hasMeta) return false;
    if (t->v2) { bytes v = V2BuildTorrent(t); return !v.empty() && WriteWholeFileAtomic(path, v); }
    bytes o = "d";
    if (!t->trackers.empty()) {
        BVal a = BVal::Str(t->trackers[0].url); o += "8:announce"; o += BEncode(a);
        BVal al = BVal::List(); for (auto& tr : t->trackers) { BVal tier = BVal::List(); tier.l.push_back(BVal::Str(tr.url)); al.l.push_back(tier); }
        o += "13:announce-list"; o += BEncode(al);
    }
    if (!t->comment.empty()) { o += "7:comment"; o += BEncode(BVal::Str(ToUtf8(t->comment))); }
    o += "10:created by"; o += BEncode(BVal::Str(APP_NAME_A " " APP_VERSION_A));
    o += "4:info"; o += t->infoRaw; o += "e";
    return WriteWholeFileAtomic(path, o);
}

// ============================================================== API: snapshots
static void Snap(Torrent* t, TorrentSnap& s) {
    s.id = t->id; s.name = t->name; s.savePath = t->hasMeta ? RootPath(t) : t->saveDir; s.error = t->error; s.category = t->category; s.comment = t->comment; s.createdBy = t->createdBy;
    s.source = t->source; s.startAfter = t->startAfter; if (t->startAfter) { Torrent* dd = FindTorrent(t->startAfter); if (dd) { s.startAfterName = dd->name; s.waitingOnOther = !(dd->hasMeta && dd->wantedMissing == 0); } }
    s.hashHex = FromUtf8(ToHex(t->ih)); s.vaulted = t->vaulted; s.wfStatus = t->wfStatus; s.mergedWith = t->mergedWith; s.state = t->state; s.hasMeta = t->hasMeta; s.isPrivate = t->isPrivate; s.sequential = t->sequential; s.superSeed = t->superSeed; s.superNow = SuperOn(t); s.forceStart = t->forceStart;
    s.totalSize = t->total; s.pieceLen = t->pieceLen; s.numPieces = t->numPieces; s.havePieces = t->haveCnt;
    s.downloaded = t->downloaded; s.uploaded = t->uploaded; s.dlRate = t->dl.rate; s.ulRate = t->ul.rate; s.queuePos = t->queuePos;
    s.addedTime = t->addedTime; s.completedTime = t->completedTime; s.activeSecs = t->activeSecs; s.dlLimit = t->dlLimit; s.ulLimit = t->ulLimit;
    s.checkProgress = t->checkProgress; s.moving = t->moving; s.moveProgress = t->moveProgress;
    s.completedBytes = CompletedBytes(t); s.errorCode = t->error.empty() ? std::string() : (t->errCode.empty() ? std::string("error") : t->errCode); s.hashFailures = t->hashFailTotal; s.badPeers = (int)t->badStrikes.size(); s.seedSecs = t->seedSecs; s.stallRecoveries = t->wdCount; s.stalled = t->wdSince && NowMs() - t->wdSince >= 60000;
    if (IsActiveState(t->state) && !IsComplete(t)) s.noPeersReason = NoPeersReason(t, &s.noPeersText);
    if (t->hasMeta) {
        int64_t want = 0, done = 0;
        for (int i = 0; i < t->numPieces; i++) if (t->pprio[i]) { int64_t ps = PieceSize(t, i); want += ps; if (t->have[i]) done += ps; }
        for (auto& kv : t->parts) if (t->pprio[kv.first]) done += std::min<int64_t>((int64_t)kv.second.recv * BLOCK, PieceSize(t, kv.first));
        if (t->writingCnt) for (int i = 0; i < t->numPieces; i++) if (t->writing[i] && t->pprio[i]) done += PieceSize(t, i);
        s.wantedSize = want; s.wantedDone = std::min(done, want); s.progress = want ? (double)s.wantedDone / want : 1.0;
        // availability: copies of the rarest piece among connected peers
        int mn = INT32_MAX; int above = 0, nw = 0; for (int i = 0; i < t->numPieces; i++) if (t->pprio[i]) { nw++; int a = t->avail[i] + (t->have[i] ? 1 : 0); if (a < mn) mn = a; }
        if (mn == INT32_MAX) mn = 0; for (int i = 0; i < t->numPieces; i++) if (t->pprio[i] && t->avail[i] + (t->have[i] ? 1 : 0) > mn) above++;
        s.availability = mn + (nw ? (double)above / nw : 0);
    } else if (t->metaSize > 0) { int got = 0; for (auto& m : t->metaPieces) if (!m.empty()) got++; s.progress = 0; s.checkProgress = t->metaPieces.empty() ? 0 : (double)got / t->metaPieces.size(); }
    for (auto p : t->peers) if (p->handshook && !p->dead) { if (p->seed) s.seeds++; else s.peers++; }
    for (auto& tr : t->trackers) { if (tr.seeds > s.swarmSeeds) s.swarmSeeds = tr.seeds; if (tr.leechers > s.swarmPeers) s.swarmPeers = tr.leechers; s.trackersTotal++; if (tr.working) s.trackersWorking++; }
    s.knownPeers = (int)t->cands.size(); for (auto& kv : t->cands) if (kv.second.lastTry) s.triedPeers++;
    s.connectable = g_incomingSeen;
    WebSeedCounts(t, s.webSeeds, s.webSeedsActive, s.webSeedBytes, s.webSeedRate);
    s.ratio = (double)t->uploaded / std::max<int64_t>(t->downloaded > 0 ? t->downloaded : (t->hasMeta ? s.wantedSize : 1), 1);
    InsightSnap(t, s); if (!IsActiveState(t->state)) s.dlRate = s.ulRate = 0; // the averages fade out over seconds; a paused torrent has no speed
    s.eta = (s.dlRate > 512 && s.wantedSize > s.wantedDone) ? (int64_t)((s.wantedSize - s.wantedDone) / s.dlRate) : -1;
}
void eng::GetList(std::vector<TorrentSnap>& out) {
    Lock l; out.clear();
    for (auto t : g_torrents) if (!t->removeReq) { TorrentSnap s; Snap(t, s); out.push_back(s); }
}
bool eng::GetTorrent(int id, TorrentSnap& out) { Lock l; Torrent* t = FindTorrent(id); if (!t) return false; Snap(t, out); return true; }
void eng::GetFiles(int id, std::vector<FileSnap>& out) {
    Lock l; out.clear(); Torrent* t = FindTorrent(id); if (!t) return;
    for (auto& f : t->files) if (!f.pad) { FileSnap s; s.path = f.path; s.size = f.len; s.prio = f.prio; s.done = FileDone(t, f); s.verdict = t->hasMeta ? FileVerdict(t, f, s.missing) : 0; out.push_back(s); }
}
void eng::GetPeers(int id, std::vector<PeerSnap>& out) {
    Lock l; out.clear(); Torrent* t = FindTorrent(id); if (!t) return;
    for (auto p : t->peers) {
        if (!p->handshook || p->dead) continue;
        PeerSnap s; s.addr = p->addr.str(); s.client = p->client; s.dl = p->dl.rate; s.ul = p->ul.rate; s.downloaded = p->dlTotal; s.uploaded = p->ulTotal; s.incoming = p->incoming;
        s.progress = t->hasMeta && t->numPieces ? (double)p->haveCnt / t->numPieces : 0;
        std::wstring f;
        if (!p->peerChoking && p->amInterested) f += L"D"; else if (p->amInterested) f += L"d";
        if (!p->amChoking && p->peerInterested) f += L"U"; else if (p->peerInterested) f += L"u";
        if (p->incoming) f += L"I"; if (p->snubbed) f += L"S"; if (p->extPex) f += L"X"; if (p->encrypted) f += L"E"; if (p->fastExt) f += L"F";
        if (p->utp) f += L"P"; s.flags = f; s.transport = p->rtc ? L"WebRTC" : p->utp ? L"\x00B5TP" : L"TCP"; s.encrypted = p->encrypted; out.push_back(s);
    }
    std::sort(out.begin(), out.end(), [](const PeerSnap& a, const PeerSnap& b) { return a.dl + a.ul > b.dl + b.ul; });
}
void eng::GetTrackers(int id, std::vector<TrackerSnap>& out) {
    Lock l; out.clear(); Torrent* t = FindTorrent(id); if (!t) return; u64 now = NowMs();
    for (auto& tr : t->trackers) {
        TrackerSnap s; s.url = FromUtf8(tr.url); s.status = tr.status; s.seeds = tr.seeds; s.leechers = tr.leechers; s.peersGot = tr.peersGot; s.working = tr.working; s.isDefault = tr.isDefault; s.manual = tr.manual;
        s.nextIn = (tr.busy || !IsActiveState(t->state)) ? -1 : (tr.next > now ? (int64_t)((tr.next - now) / 1000) : 0); out.push_back(s);
    }
}
void eng::GetPieces(int id, std::vector<uint8_t>& out) {
    Lock l; out.clear(); Torrent* t = FindTorrent(id); if (!t || !t->hasMeta) return;
    out.resize(t->numPieces);
    for (int i = 0; i < t->numPieces; i++) out[i] = t->have[i] ? 2 : (t->pprio[i] ? 0 : 3);
    for (auto& kv : t->parts) if (!t->have[kv.first]) out[kv.first] = 1;
    if (t->writingCnt) for (int i = 0; i < t->numPieces; i++) if (t->writing[i]) out[i] = 1;
}
void eng::GetHistory(std::vector<float>& dl, std::vector<float>& ul) { Lock l; dl.assign(g_histDl.begin(), g_histDl.end()); ul.assign(g_histUl.begin(), g_histUl.end()); }
EngineStats eng::GetStats() {
    Lock l; EngineStats s;
    for (auto t : g_torrents) { s.dlRate += t->dl.rate; s.ulRate += t->ul.rate; for (auto p : t->peers) if (p->handshook && !p->dead) s.peers++; if (IsActiveState(t->state)) s.active++; }
    s.dhtNodes = DhtNodeCount(); s.port = g_port; s.upnpStatus = g_upnpStatus;
    if (!g_natpmpStatus.empty()) s.upnpStatus += L" \x00B7 " + g_natpmpStatus; s.sessDown = g_sessDown; s.sessUp = g_sessUp;
    s.portStatus = g_port == 0 ? L"Port unavailable" : (g_incomingSeen ? L"Reachable" : L"Listening");
    return s;
}
void eng::GetSessionStats(SessionStatsSnap& out) { Lock l; FillSessionStats(out); }
bool eng::GetDiag(int id, DiagSnap& d) {
    Lock l; Torrent* t = FindTorrent(id); if (!t) return false; u64 now = NowMs(); d = DiagSnap();
    for (auto p : t->peers) { if (p->dead) continue; if (p->connecting) d.connecting++; else if (p->handshook) { d.live++; if (p->seed) d.seeds++; if (p->incoming) d.incoming++; } else d.handshaking++; }
    std::map<std::wstring, int> errs;
    for (auto& tr : t->trackers) {
        d.trackersTotal++;
        if (tr.working) d.trackersWorking++; else if (tr.busy) d.trackersBusy++; else if (tr.fails > 0) { d.trackersFailing++; errs[tr.status.empty() ? L"Failed" : tr.status]++; } else d.trackersPending++;
    }
    for (auto& kv : errs) d.trackerErrors.push_back({ kv.first, kv.second });
    std::sort(d.trackerErrors.begin(), d.trackerErrors.end(), [](const std::pair<std::wstring, int>& a, const std::pair<std::wstring, int>& b) { return a.second > b.second; }); if (d.trackerErrors.size() > 6) d.trackerErrors.resize(6);
    d.candKnown = (int)t->cands.size();
    for (auto& kv : t->cands) { if (kv.second.lastTry) d.candTried++; if (kv.second.banned) d.candBanned++; else if (!kv.second.lastTry) d.candFresh++; if (kv.second.worked) d.candWorked++; }
    for (int i = 0; i < 6; i++) d.candBySource[i] = t->srcPeers[i];
    d.connTry = t->connTry; d.connOk = t->connOk; for (int i = 0; i < 8; i++) d.fail[i] = t->cf[i];
    d.lastLiveAgoSec = t->lastLive ? (int)((now - t->lastLive) / 1000) : -1; d.starveStep = t->starveStep;
    d.dhtOn = g_set.dht && !t->isPrivate; d.pexOn = g_set.pex && !t->isPrivate; d.lsdOn = g_set.lsd && !t->isPrivate; d.isPrivate = t->isPrivate; d.hasMeta = t->hasMeta; d.incomingSeen = g_incomingSeen; d.dhtNodes = DhtNodeCount();
    d.port = g_port; d.upnp = g_upnpStatus; d.natpmp = g_natpmpStatus;
    for (auto p : t->peers) { if (p->dead || p->connecting) continue; if (!p->handshook) { if (p->mse) d.mseStage++; continue; }
        if (p->peerChoking) d.chokingUs++; else d.unchokedUs++; if (p->amInterested) d.interestedSent++; d.outReqs += (int)p->out.size();
        if (p->utp) { d.peersUtp++; d.rateUtp += p->dl.rate; } else { d.peersTcp++; d.rateTcp += p->dl.rate; }
        double kb = p->dl.rate / 1024; d.hist[kb < 10 ? 0 : kb < 50 ? 1 : kb < 200 ? 2 : 3]++; }
    d.wasted = t->wasted; WebSeedCounts(t, d.webSeeds, d.webSeedsActive, d.webSeedBytes, d.rateWeb);
    static const wchar_t* names[] = { L"paused", L"queued", L"checking", L"metadata", L"downloading", L"seeding", L"error", L"finished" }; d.state = names[(int)t->state < 8 ? (int)t->state : 0];
    return true;
}
bool eng::SetStartAfter(int id, int afterId) {
    Lock l; Torrent* t = FindTorrent(id); if (!t) return false;
    if (afterId == 0) { t->startAfter = 0; t->dirty = true; return true; }
    if (afterId == id) return false;
    Torrent* d = FindTorrent(afterId); if (!d) return false;
    for (Torrent* c = d; c; c = c->startAfter ? FindTorrent(c->startAfter) : nullptr) if (c->id == id) return false; // would form a cycle
    t->startAfter = afterId; t->dirty = true; return true;
}
bool eng::DataLimitReached() { Lock l; return g_dataBlock; }
bool eng::PopEvent(std::wstring& a, std::wstring& b) { Lock l; if (g_events.empty()) return false; a = g_events.front().first; b = g_events.front().second; g_events.pop_front(); return true; }
bool eng::AllDownloadsFinished() {
    Lock l; bool any = false;
    for (auto t : g_torrents) { if (t->removeReq) continue; if (t->state == TS_DOWNLOADING || t->state == TS_METADATA || t->state == TS_QUEUED || t->state == TS_CHECKING) return false; if (t->completedTime) any = true; }
    return any;
}

// ============================================================== torrent creation
static void CollectFiles(const std::wstring& root, const std::wstring& rel, std::vector<std::pair<std::wstring, int64_t>>& out) {
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW(LongPath(root + (rel.empty() ? L"" : L"\\" + rel) + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    std::vector<std::wstring> dirs;
    do {
        std::wstring n = fd.cFileName; if (n == L"." || n == L"..") continue;
        if (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
        std::wstring r = rel.empty() ? n : rel + L"\\" + n;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) dirs.push_back(r);
        else out.push_back({r, ((int64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow});
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    for (auto& d : dirs) CollectFiles(root, d, out);
}

bool eng::CreateTorrent(const std::wstring& srcIn, const std::vector<std::string>& trackers, const std::string& comment, bool isPrivate, int64_t pieceLen, const std::wstring& outFile, volatile double* progress, volatile bool* cancel, std::wstring& err) {
    std::wstring src = srcIn; while (!src.empty() && (src.back() == L'\\' || src.back() == L'/')) src.pop_back();
    DWORD attr = GetFileAttributesW(LongPath(src).c_str()); if (attr == INVALID_FILE_ATTRIBUTES) { err = L"Source not found"; return false; }
    bool dir = (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
    std::wstring name = src.substr(src.find_last_of(L"\\/") + 1);
    std::vector<std::pair<std::wstring, int64_t>> files;
    if (dir) { CollectFiles(src, L"", files); std::sort(files.begin(), files.end()); }
    else { WIN32_FILE_ATTRIBUTE_DATA fa; GetFileAttributesExW(LongPath(src).c_str(), GetFileExInfoStandard, &fa); files.push_back({L"", ((int64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow}); }
    int64_t total = 0; for (auto& f : files) total += f.second;
    if (files.empty() || total == 0) { err = L"Nothing to share (empty)"; return false; }
    if (pieceLen <= 0) { pieceLen = 16384; while (pieceLen < 16 * 1024 * 1024 && total / pieceLen > 1500) pieceLen *= 2; }
    bytes pieces; std::vector<char> buf((size_t)pieceLen); size_t fill = 0; int64_t doneBytes = 0;
    std::vector<char> rb(1 << 20);
    for (auto& f : files) {
        std::wstring path = dir ? src + L"\\" + f.first : src;
        HANDLE h = CreateFileW(LongPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (h == INVALID_HANDLE_VALUE) { err = L"Cannot read " + path; return false; }
        int64_t left = f.second;
        while (left > 0) {
            if (cancel && *cancel) { CloseHandle(h); err = L"Cancelled"; return false; }
            DWORD want = (DWORD)std::min<int64_t>(left, (int64_t)rb.size()), got = 0;
            if (!ReadFile(h, rb.data(), want, &got, nullptr) || got == 0) { CloseHandle(h); err = L"Read error on " + path; return false; }
            size_t off = 0;
            while (off < got) {
                size_t n = std::min<size_t>(got - off, (size_t)pieceLen - fill); memcpy(&buf[fill], &rb[off], n); fill += n; off += n;
                if (fill == (size_t)pieceLen) { pieces += Sha1Of(buf.data(), fill); fill = 0; }
            }
            left -= got; doneBytes += got; if (progress) *progress = (double)doneBytes / total;
        }
        CloseHandle(h);
    }
    if (fill) pieces += Sha1Of(buf.data(), fill);
    BVal info = BVal::Dict(); info["name"] = BVal::Str(ToUtf8(name)); info["piece length"] = BVal::Int(pieceLen); info["pieces"] = BVal::Str(pieces);
    if (isPrivate) info["private"] = BVal::Int(1);
    if (dir) {
        BVal fl = BVal::List();
        for (auto& f : files) {
            BVal fe = BVal::Dict(); fe["length"] = BVal::Int(f.second); BVal pl = BVal::List();
            std::wstring r = f.first; size_t s = 0; while (true) { size_t b = r.find(L'\\', s); pl.l.push_back(BVal::Str(ToUtf8(r.substr(s, b == std::wstring::npos ? std::wstring::npos : b - s)))); if (b == std::wstring::npos) break; s = b + 1; }
            fe["path"] = pl; fl.l.push_back(fe);
        }
        info["files"] = fl;
    } else info["length"] = BVal::Int(total);
    BVal root = BVal::Dict(); root["info"] = info;
    std::vector<std::string> trs; for (auto& u : trackers) { std::string x = u; while (!x.empty() && isspace((unsigned char)x.back())) x.pop_back(); while (!x.empty() && isspace((unsigned char)x[0])) x.erase(0, 1); if (!x.empty()) trs.push_back(x); }
    if (!trs.empty()) {
        root["announce"] = BVal::Str(trs[0]);
        BVal al = BVal::List(); for (auto& u : trs) { BVal tier = BVal::List(); tier.l.push_back(BVal::Str(u)); al.l.push_back(tier); } root["announce-list"] = al;
    }
    if (!comment.empty()) root["comment"] = BVal::Str(comment);
    root["created by"] = BVal::Str(APP_NAME_A " " APP_VERSION_A); root["creation date"] = BVal::Int(UnixNow());
    if (!WriteWholeFileAtomic(outFile, BEncode(root))) { err = L"Cannot write the .torrent file"; return false; }
    return true;
}

// ---- bridges for the automation module (engine_auto.cpp)
void CoreComputePrio(Torrent* t) { ComputePiecePrio(t); }
void CoreAddTracker(Torrent* t, const std::string& u) { AddTrackerUrl(t, u); }
std::wstring CoreRoot(Torrent* t) { return RootPath(t); }
std::wstring CoreFilePath(Torrent* t, int i) { return FilePath(t, i); }
void CoreSaveResume(Torrent* t) { SaveResume(t); }
void CorePushEvent(const std::wstring& a, const std::wstring& b) { PushEvent(a, b); }
bool CoreIsComplete(Torrent* t) { return IsComplete(t); }
void CoreStartCheck(Torrent* t) { StartCheck(t); }
void CoreFindMore(Torrent* t, bool resetCands) { FindMore(t, resetCands); }
void CoreKillPeer(Peer* p, bool fail) { KillPeer(p, fail); }
bool CoreIncomingSeen() { return g_incomingSeen; }
// connectivity changed (called by eng::NetworkChanged with g_cs held): same recovery as the route watcher, plus a listener rebind when the sockets are gone or the stack is bound to an adapter
void CoreNetworkChanged() {
    std::string sig = LocalRouteSig(), old = g_routeSig.empty() ? sig : g_routeSig; g_routeSig = sig; g_routeAt = NowMs();
    if (sig == "|") return; // offline: the next call (when the network is back) does the work
    bool need = g_listen == INVALID_SOCKET || (NetUdpAllowed() && !NetBlocked() && g_udp == INVALID_SOCKET) || NetBound();
    if (need) NetReroute();
    OnNetworkChanged(old, sig);
    for (auto t : g_torrents) { for (auto& kv : t->cands) if (!kv.second.banned) { kv.second.lastTry = 0; kv.second.fails = 0; kv.second.cfails = 0; } for (auto& tr : t->trackers) { tr.fails = 0; tr.next = 0; } t->wdSince = 0; t->wdStep = 0; t->wdNext = 0; }
}
void CoreAdoptCandidate(Torrent* t, const Addr& a, const bytes& altIh) {
    if (!a.valid() || IpBlocked(a) || t->cands.size() > 3000) return;
    if (t->cands.find(a) == t->cands.end()) { Candidate c; c.source = 5; c.altIh = altIh; t->cands[a] = c; }
}

// ---- streaming support (engine_rpc.cpp): data of one file, only what is already verified on disk
static int RealFileIndex(Torrent* t, int k) { int n = 0; for (size_t i = 0; i < t->files.size(); i++) { if (t->files[i].pad) continue; if (n == k) return (int)i; n++; } return -1; }
bool eng::StreamFileInfo(int id, int fileIdx, std::wstring& name, int64_t& size, bool& complete) {
    Lock l; Torrent* t = FindTorrent(id); if (!t || !t->hasMeta) return false; int fi = RealFileIndex(t, fileIdx); if (fi < 0) return false;
    name = t->files[fi].path; size = t->files[fi].len; complete = true;
    int64_t a = t->files[fi].off, b = a + size; if (size > 0) for (int64_t p = a / t->pieceLen; p <= (b - 1) / t->pieceLen && p < t->numPieces; p++) if (!t->have[(int)p]) { complete = false; break; }
    return true;
}
// returns bytes copied (0 = not downloaded yet; the piece picker is steered to this position); eof when off is past the end
int64_t eng::StreamRead(int id, int fileIdx, int64_t off, char* buf, int64_t len, bool& eof) {
    Lock l; eof = false; Torrent* t = FindTorrent(id); if (!t || !t->hasMeta) return -1; int fi = RealFileIndex(t, fileIdx); if (fi < 0) return -1;
    FileEnt& f = t->files[fi]; if (off >= f.len) { eof = true; return 0; }
    if (f.prio == 0) { f.prio = 1; ComputePiecePrio(t); CreateEmptyFiles(t); if (!IsComplete(t)) { t->finishedStop = false; if (t->state == TS_SEEDING || t->state == TS_DONE) t->state = TS_PAUSED; } }
    if (t->userPaused && !IsComplete(t)) { t->userPaused = false; t->finishedStop = false; if (t->state == TS_PAUSED) t->state = TS_QUEUED; t->forceStart = true; }
    t->stFile = fi; t->stPos = f.off + off; t->stAt = NowMs();
    int64_t n = std::min<int64_t>(len, f.len - off), got = 0;
    while (got < n) {
        int64_t abs = f.off + off + got; int piece = (int)(abs / t->pieceLen); if (piece >= t->numPieces || !t->have[piece]) break;
        int64_t pend = std::min<int64_t>((int64_t)(piece + 1) * t->pieceLen, f.off + f.len); got += std::min<int64_t>(pend - abs, n - got);
    }
    if (got <= 0) return 0;
    if (!DiskIO(t, t->fh, f.off + off, buf, got, false)) return -1;
    return got;
}
