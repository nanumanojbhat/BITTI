// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// internal.h - engine internals shared between engine translation units
#pragma once
#include <array>
#ifdef _WIN32
#undef FD_SETSIZE
#define FD_SETSIZE 1024
#include <winsock2.h>
#include <ws2tcpip.h>
#endif
#include "engine.h"
#include <deque>
#include <set>
#include <algorithm>
#include <memory>
#include <functional>
#include <atomic>

#ifdef _WIN32
typedef WSAPOLLFD PollFd;
static inline int PollSockets(PollFd* p, size_t n, int ms) { return WSAPoll(p, (ULONG)n, ms); }
#else
#include <poll.h>
typedef pollfd PollFd;
static inline int PollSockets(PollFd* p, size_t n, int ms) { return poll(p, (nfds_t)n, ms); }
#endif
// one socket; true when it can be read / written, or has failed
static inline bool WaitSocket(SOCKET s, bool write, int ms) { PollFd p = {}; p.fd = s; p.events = write ? POLLOUT : POLLIN; return PollSockets(&p, 1, ms) > 0; }

typedef unsigned long long u64;
static inline u64 NowMs() { return GetTickCount64(); }
static inline int64_t UnixNow() { FILETIME ft; GetSystemTimeAsFileTime(&ft); ULARGE_INTEGER u; u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime; return (int64_t)(u.QuadPart / 10000000ULL - 11644473600ULL); }

struct Addr {
    uint32_t ip = 0; uint16_t port = 0; // ip in host order (IPv6: a 32-bit hash, used only as an identity key)
    bool is6 = false; uint8_t ip6[16] = {};
    bool operator<(const Addr& o) const {
        if (is6 != o.is6) return is6 < o.is6;
        if (is6) { int c = memcmp(ip6, o.ip6, 16); if (c) return c < 0; return port < o.port; }
        return ip != o.ip ? ip < o.ip : port < o.port;
    }
    bool operator==(const Addr& o) const { return is6 == o.is6 && port == o.port && (is6 ? memcmp(ip6, o.ip6, 16) == 0 : ip == o.ip); }
    std::wstring str() const {
        if (is6) { char b[64] = {}; inet_ntop(AF_INET6, (void*)ip6, b, sizeof b); wchar_t w[80]; swprintf(w, 80, L"[%hs]:%u", b, port); return w; }
        wchar_t b[32]; swprintf(b, 32, L"%u.%u.%u.%u:%u", ip>>24, (ip>>16)&255, (ip>>8)&255, ip&255, port); return b;
    }
    sockaddr_in sa() const { sockaddr_in s = {}; s.sin_family = AF_INET; s.sin_addr.s_addr = htonl(ip); s.sin_port = htons(port); return s; }
    sockaddr_in6 sa6() const { sockaddr_in6 s = {}; s.sin6_family = AF_INET6; memcpy(&s.sin6_addr, ip6, 16); s.sin6_port = htons(port); return s; }
    void hash6() { uint32_t h = 2166136261u; for (int i = 0; i < 16; i++) { h ^= ip6[i]; h *= 16777619u; } ip = h | 1; }
    static Addr From(const sockaddr_in& s) { Addr a; a.ip = ntohl(s.sin_addr.s_addr); a.port = ntohs(s.sin_port); return a; }
    static Addr From6(const sockaddr_in6& s) {
        Addr a; const uint8_t* b = (const uint8_t*)&s.sin6_addr; a.port = ntohs(s.sin6_port);
        static const uint8_t mapped[12] = {0,0,0,0,0,0,0,0,0,0,0xFF,0xFF};
        if (memcmp(b, mapped, 12) == 0) { a.ip = RdU32(b + 12); return a; } // v4-mapped
        a.is6 = true; memcpy(a.ip6, b, 16); a.hash6(); return a;
    }
    static Addr Compact(const char* p) { Addr a; a.ip = RdU32(p); a.port = RdU16(p + 4); return a; }
    static Addr Compact6(const char* p) { Addr a; a.is6 = true; memcpy(a.ip6, p, 16); a.port = RdU16(p + 16); a.hash6(); return a; }
    bytes compact() const { bytes o; if (is6) o.append((const char*)ip6, 16); else PutU32(o, ip); PutU16(o, port); return o; }
    bool valid() const {
        if (port == 0) return false;
        if (is6) { if (ip6[0] == 0xFF || (ip6[0] == 0xFE && (ip6[1] & 0xC0) == 0x80)) return false; for (int i = 0; i < 16; i++) if (ip6[i]) return true; return false; } // no multicast / link-local / ::
        return ip != 0 && (ip >> 24) != 0 && (ip >> 24) < 224;
    }
};

struct Rate {
    int64_t acc = 0; double rate = 0;
    void add(int64_t n) { acc += n; }
    void tick(double secs) { double inst = secs > 0 ? acc / secs : 0; rate = rate * 0.55 + inst * 0.45; if (rate < 1) rate = 0; acc = 0; }
};

struct Torrent;
struct UtpConn;
UtpConn* UtpConnect(const Addr& to);
void UtpRelease(UtpConn* c);
void UtpAccept(UtpConn* c);
UtpConn* UtpOnPacket(const char* d, int n, const Addr& from); // returns a new incoming connection (caller accepts or releases)
void UtpTick();
void UtpFlushAcks(); void UtpSetArrivalAge(uint32_t ageUs); void UtpStats(int& mtu4, int& mtu6, int64_t& acks); // WP6
bool UtpConnected(const UtpConn* c); bool UtpFailed(const UtpConn* c); bool UtpReadable(const UtpConn* c); size_t UtpQueued(const UtpConn* c);
int UtpRecv(UtpConn* c, char* buf, int n); int UtpSend(UtpConn* c, const char* d, int n); int UtpCount(); bool UtpLooksLike(const char* d, int n);

struct Req { int piece; int begin; int len; u64 t; };

// ---- MSE/PE (engine_mse.cpp)
struct RC4 {
    uint8_t S[256]; uint8_t i = 0, j = 0;
    void init(const bytes& key);          // key schedule + discard first 1024 bytes
    void crypt(char* d, size_t n);
};
struct MseState {
    int role = 0;            // 0 = we initiated, 1 = they initiated
    int step = 0;            // state machine position
    bytes priv, S, skey;     // DH private key, shared secret (96 bytes), info-hash
    bytes rbuf;              // raw bytes not yet consumed
    bytes vcEnc;             // initiator: encrypted VC to look for
    bytes ia;                // initiator: initial payload (our BT handshake)
    RC4 in, out; uint32_t provide = 0; int padLen = 0; u64 started = 0;
};

struct Peer {
    SOCKET s = INVALID_SOCKET; Addr addr; Torrent* t = nullptr; UtpConn* utp = nullptr; bool rtc = false; /* WebRTC data channel, bridged through a local socket pair (engine_rtc.cpp) */ // utp != null: transport is µTP (s stays INVALID_SOCKET)
    ~Peer() { if (utp) UtpRelease(utp); }
    bool incoming = false, connecting = false, handshook = false, gotHs = false, sentHs = false;
    bool amChoking = true, amInterested = false, peerChoking = true, peerInterested = false;
    bool dead = false, seed = false, snubbed = false, supportsDht = false, supportsExt = false;
    bytes inbuf, outbuf, peerId, vstr; std::wstring client;
    std::vector<bool> bits; int haveCnt = 0; bytes pendingBitfield; bool haveAll = false;
    int extMeta = 0, extPex = 0, extHole = 0, extTex = 0; int64_t metaSize = 0; int reqq = 250; uint16_t listenPort = 0;
    std::deque<Req> out;     // our outstanding requests to them
    std::deque<Req> theirs;  // their requests to us
    Rate dl, ul; int64_t dlTotal = 0, ulTotal = 0;
    u64 started = 0, lastRecv = 0, lastSend = 0, lastPiece = 0, lastUnchoke = 0, lastPex = 0, lastMetaReq = 0;
    std::set<Addr> pexSent;
    int hashFails = 0; int interesting = 0; // pieces they have that we still want
    // encryption
    std::unique_ptr<MseState> mse;          // non-null while the MSE handshake runs
    std::unique_ptr<RC4> encIn, encOut;     // active RC4 streams after MSE (null = plaintext)
    size_t encPos = 0;                      // bytes at the front of outbuf already on-the-wire format
    bool encrypted = false, mseTried = false, plainDecided = false;
    // fast extension (BEP 6)
    bool fastExt = false; std::vector<int> allowedFastIn; std::set<int> allowedFastOut;
    // adaptive request pipeline
    double minRtt = 0; int blocksIn = 0; u64 unchokedUs = 0, chokedSince = 0;
    int px = 0; bytes pxIn;                 // proxy tunnel state (see engine_priv.cpp)
    bytes hsIh;                             // non-empty: swarm-merge connection, handshake with another swarm's info-hash (same content)
    int failReason = -1;                    // why an outgoing connection failed (see CF_* below); -1 = derive in KillPeer
    u64 connectedAt = 0;                    // when the TCP / µTP link came up (handshake timeouts count from here)
    std::vector<int> suggested;             // BEP 6 suggest_piece
    // Agent A's ban logic: read this. Counts pieces this peer helped deliver that failed their SHA hash during this connection (a peer that was the only contributor to a bad piece gets a strike each time).
    // The torrent-wide, per-address (survives reconnects) value is Torrent::badStrikes / PeerBadStrikes(). Suggested policy: ban at >= 3.
    int badStrikes = 0;
    // super seeding (BEP 16): this peer was told that we have nothing and is offered two pieces at a time
    bool ss = false; std::vector<bool> ssShown; int ssPiece[2] = { -1, -1 }; u64 ssOwn[2] = { 0, 0 };
};
static inline const bytes& PeerIh(const Peer* p);

struct PartPiece {
    std::vector<uint8_t> buf; std::vector<uint8_t> st; std::vector<uint8_t> reqCnt; int recv = 0; int nblocks = 0; u64 last = 0;
    int wsTag = 0;                   // non-zero: whole piece reserved by a web-seed request
    int wsIdx = -1;                  // web seed that fetches / fetched this piece (hash-failure blame)
    int open = 0;                    // blocks with st == 0 (not requested, not received)
    std::vector<uint8_t> flushed;    // block already written to disk as partial data (survives restart)
    std::set<uint32_t> contributors;
};

struct FileEnt { std::wstring path; int64_t len = 0, off = 0; int prio = 1; bool pad = false; };

int AnnounceLoad(); // announces running + queued (engine_net.cpp)
struct Tracker {
    std::string url; std::wstring status = L"Not contacted"; int seeds = -1, leechers = -1, peersGot = 0; int interval = 1800;
    u64 next = 0; bool busy = false, working = false, startedSent = false, completedSent = false; int fails = 0;
    int minInterval = 0; u64 lastOk = 0; bool isDefault = false;
    bool force = false;   // manual reannounce: ignore the global health table once
    bool tail = false;    // unverified long-tail public tracker: lowest announce priority until it answers
    bool ws = false;      // ws:// or wss:// tracker of the WebTorrent swarm: driven by engine_rtc.cpp, never by the announce workers
    bool manual = false;  // added by the user (addTrackers) - kept in the resume data like torrent trackers
};

// mode: 0 = next attempt encrypted (if policy allows), 1 = next attempt plaintext
struct Candidate { u64 lastTry = 0; int fails = 0; int source = 0; bool banned = false; int mode = 0; bool worked = false; bool utp = false; /* next attempt over µTP */ bytes altIh; /* swarm merge: info-hash of the swarm this address came from */
    // peer cache / transport memory (WP5, WP6, WP8)
    uint8_t holeTry = 0; uint8_t pexFlags = 0; bool pexKnown = false;   // BEP 11 flags received with the address: 0x01 prefers encryption, 0x02 seed, 0x04 uTP, 0x10 reachable
    bool tcpOk = false, utpOk = false;             // which transports completed a handshake (TCP is preferred when both work)
    int64_t lastGood = 0; uint32_t rx = 0; uint8_t cfails = 0; // unix time of the last good handshake, bytes received from it, consecutive failures across sessions
};

// file layout snapshot shared with the disk thread (immutable once built)
struct StorageFile { std::wstring path; int64_t len = 0, off = 0; bool pad = false; };
struct Storage { std::vector<StorageFile> files; };

struct WebSeed { std::string url; int fails = 0; u64 retryAt = 0; int active = 0; int64_t bytes = 0; std::wstring status; Rate dl; int bad = 0; int64_t inflight = 0; };

struct Lookup; // DHT

struct Torrent {
    int id = 0; bytes ih; std::wstring name, saveDir, category, comment, createdBy; std::wstring error;
    bool hasMeta = false; bytes infoRaw; bool isPrivate = false;
    int64_t pieceLen = 0, total = 0; int numPieces = 0; bytes hashes;
    std::vector<FileEnt> files; bool multi = false;
    std::vector<bool> have; int haveCnt = 0; std::vector<uint8_t> pprio; std::vector<int> avail;
    std::map<int, PartPiece> parts;
    TState state = TS_PAUSED; bool userPaused = true; bool finishedStop = false; int queuePos = 0;
    std::vector<Tracker> trackers;
    std::map<Addr, Candidate> cands;
    std::vector<Peer*> peers;
    bool sequential = false, forceStart = false, superSeed = false; std::vector<uint16_t> ssGiven; // super seeding: how often each piece was offered
    int dlLimit = 0, ulLimit = 0; double dlTokens = 0, ulTokens = 0;
    Rate dl, ul; int64_t downloaded = 0, uploaded = 0, sessDown = 0, sessUp = 0, wasted = 0;
    int64_t addedTime = 0, completedTime = 0, activeSecs = 0;
    // metadata exchange
    int64_t metaSize = 0; std::vector<bytes> metaPieces; std::vector<u64> metaReqAt;
    // checking
    std::atomic<double> checkProgress{0}; std::atomic<bool> checkCancel{false}; HANDLE checkThread = nullptr;
    // misc timers
    u64 lastChoke = 0, lastOptimistic = 0, lastDht = 0, lastSave = 0; Peer* optimistic = nullptr;
    std::map<int, HANDLE> fh; // open file handles
    std::string magnetDn, selectOnly; std::wstring source; int startAfter = 0; bool depChecked = false;
    bool dirty = true; int removeReq = 0; bool recheckReq = false; bool wasActive = false; int wantedMissing = 0; bool ignoreRatio = false;
    // disk thread bookkeeping
    std::vector<uint8_t> writing; int writingCnt = 0;          // pieces complete in memory, queued for hash+write
    std::map<int, std::set<uint32_t>> writeContrib;           // contributors of pieces being hashed
    int diskPending = 0; bool diskCloseSent = false;
    std::shared_ptr<Storage> storage;
    // piece picker cache (rarest first order)
    std::vector<int> pickOrder; size_t pickStart = 0; bool pickDirty = true; u64 pickBuilt = 0;
    // move storage
    bool moving = false; std::atomic<bool> moveCancel{false}; std::atomic<double> moveProgress{0}; HANDLE moveThread = nullptr; std::wstring moveDest;
    u64 lastLsd = 0; std::map<int, std::vector<uint8_t>> resumeParts; // partial pieces from resume data
    bool privKnown = false, removeKilled = false; std::vector<WebSeed> webSeeds; u64 activeSince = 0, zeroSince = 0, lastStallFix = 0, lastTurnover = 0;
    // ---- BEP 52 (v2 / merkle) state; v2 == pure-v2 torrent (hybrids use the v1 path)
    bytes hyb; /* 32-byte v2 hash of a hybrid torrent: pieces use the v1 path, peers are found and accepted in both swarms */ bool v2 = false; bytes ih2; std::vector<int> psz; std::vector<bytes> ph2; std::vector<int> pw; // per piece: real size, 32-byte expected hash, leaf width
    struct V2File { int fi = 0, first = 0, np = 0; bytes root; bool haveLayer = false; bytes layer; std::vector<uint8_t> got; std::vector<u64> reqAt; };
    std::vector<V2File> v2f; std::map<bytes, bytes> layers; bool needLayers = false; int v2Level = 0;
    // ---- automation state
    bool crossSeed = false; std::wstring finalDir; u64 lastMerge = 0; int stFile = -1; int64_t stPos = 0; u64 stAt = 0; /* streaming: playback position (stream offset) and when it was last asked for */
    bytes mergeKey; int mergedWith = 0; std::wstring lifecycleNote; u64 lastRule = 0; bool vaulted = false, wfDone = false; std::wstring wfStatus;
    // ---- diagnostics / peer discovery (see torrents.diagnose)
    int cf[8] = {}; int connTry = 0, connOk = 0; int srcPeers[6] = {}; // connect failures by CF_* reason, attempts / successes, candidate addresses learned per source (0 manual/resume, 1 tracker, 2 DHT, 3 PEX, 4 LSD, 5 other)
    int starveStep = 0; u64 starveNext = 0; u64 lastLive = 0; // peer-starvation backoff (15 s, 30 s ... 5 min)
    std::map<int, int> writeWs;                                 // piece -> web seed index while the piece is being hashed (blame for bad data)
    std::vector<std::map<Addr, Candidate>::iterator> connOrder; u64 connOrderAt = 0; size_t connOrderN = 0; // cached candidate order (RepScore sort)
    bool pcDirty = false; u64 lastPcSave = 0; // peer cache has unsaved good peers (WP8)
    int64_t dhtSeeds = -1, dhtPeersEst = -1; u64 dhtScrapeAt = 0, dhtScrapeAsked = 0; // BEP 33 estimates
    // ---- reliability (engine_extra.cpp / OnDiskResult)
    std::string errCode;                                         // machine-readable error code matching `error` (see TorrentSnap::errorCode)
    std::map<uint32_t, int> badStrikes;                          // IPv4 key (Addr::ip) -> hash-failure strikes, survives reconnects
    std::map<int, int> pieceFails;                               // piece -> number of failed hash checks
    int hashFailTotal = 0; u64 lastResumeCheck = 0;
    int64_t seedSecs = 0; u64 lastSeedTick = 0;                  // seconds spent seeding
    // stall watchdog
    u64 wdSince = 0, wdNext = 0; int wdStep = 0, wdCount = 0; int64_t wdDoneAt = 0; // zero-speed start, next allowed action, backoff step, total actions, haveCnt-bytes marker
    int64_t lastDownloaded = 0; u64 lastProgressAt = 0;          // watchdog progress detector
    bool movedOnComplete = false;
    // ---- engine_insight.cpp
    bool driveAway = false, spaceHold = false; int64_t spaceNeed = 0; u64 insAt = 0, fullSeenAt = 0; std::string insMap; double insReach = -1; int insNobody = 0;
    std::vector<uint8_t> spd; size_t spdPos = 0; int reality = 0; bool realityOk = false; std::wstring realityText; std::map<int, bytes> heads;
    int64_t wantedSize() const { int64_t s = 0; for (auto& f : files) if (f.prio > 0 && !f.pad) s += f.len; return s; }
};

static inline const bytes& PeerIh(const Peer* p) { return p->hsIh.empty() ? p->t->ih : p->hsIh; }
static inline bool IhIs(const Torrent* t, const bytes& ih) { return t->ih == ih || (t->hyb.size() == 32 && ih.size() == 20 && t->hyb.compare(0, 20, ih) == 0); }
static inline bool ForeignSwarm(const Peer* p) { return !p->hsIh.empty() && !IhIs(p->t, p->hsIh); } // swarm merge: another torrent with the same content

bool RunProcess(const std::wstring& cmdline, int timeoutMs, int& exitCode, std::string* out); // engine_flow.cpp: hidden child process, captured output

// automation layer (engine_auto.cpp) -- all called from the engine thread with g_cs held
void AutoInit(); void AutoShutdown();
void AutoTick(u64 now);                       // once per second
void AutoOnMeta(Torrent* t);                  // metadata known: exclude regex, merge key
void AutoOnComplete(Torrent* t);              // download finished (all wanted pieces verified)
std::wstring AutoPreAdd(Torrent* t, const std::wstring& saveDir, bool& crossSeeded); // cross-seed + vault: returns the save dir to use
void RepConnect(const Addr& a, bool ok); void RepData(const Addr& a, int64_t dl, int64_t ul); void RepHashFail(const Addr& a); double RepScore(const Addr& a);
bool RepEnabled();
// engine_insight.cpp (engine thread / g_cs held unless noted)
void InsightStart(); void InsightTick(u64 now); void InsightSnap(Torrent* t, TorrentSnap& s); void InsightOnMeta(Torrent* t); void InsightPieceData(Torrent* t, int idx, const std::vector<uint8_t>& d); void InsightPieceOk(Torrent* t, int idx); void InsightBadPiece(Torrent* t, int idx);
bool SpaceHold(Torrent* t); bool DriveMissingNow(Torrent* t); std::wstring VolumeRoot(const std::wstring& p); int FileVerdict(Torrent* t, const FileEnt& f, int& missing);
std::wstring DiaryForecast(const int obs[96], const int full[96], int days, int utcMinNow, int offsetMin); void DiaryFromHours(const int o24[24], const int f24[24], int offsetMin, int obs[96], int full[96]); bool OthersHoldAll(const std::vector<int>& avail); int HeadCheck(const std::wstring& ext, const uint8_t* h, size_t n, std::wstring& what);
int CoreSpeedCause(Torrent* t); bool CoreFilesIntact(Torrent* t); struct Storage; std::shared_ptr<Storage> CoreStorage(Torrent* t); int64_t CorePieceSize(Torrent* t, int i); void CoreInjectPiece(Torrent* t, int idx, std::vector<uint8_t>&& data, const bytes& spec);
int ExtPort(); // port other peers can reach us on: the one the router / VPN gateway mapped, else the local one
// bridges to static helpers of engine_core.cpp
void CoreComputePrio(Torrent* t); void CoreAddTracker(Torrent* t, const std::string& u); std::wstring CoreRoot(Torrent* t); std::wstring CoreFilePath(Torrent* t, int i);
void CoreSaveResume(Torrent* t); void CorePushEvent(const std::wstring& a, const std::wstring& b); bool CoreIsComplete(Torrent* t);
void CoreStartCheck(Torrent* t); void CoreAdoptCandidate(Torrent* t, const Addr& a, const bytes& altIh);

// BEP 52 (engine_v2.cpp)
void Sha256Bin(const void* d, size_t n, uint8_t out[32]);
bool V2Setup(Torrent* t, const BVal& info, int64_t P, std::vector<FileEnt>& files, int64_t& total, bool& multi, std::wstring& err);
bytes V2HashSpec(Torrent* t, int piece);               // 32-byte hash + u32 leaf width (empty when the layer is not known yet)
bool V2Check(const uint8_t* d, size_t n, const bytes& spec);
bool V2OnMessage(Peer* p, uint8_t id, const char* pl, uint32_t n); // 21 hash request, 22 hashes, 23 hash reject
void V2Tick(Torrent* t);
bytes V2SaveLayers(Torrent* t); void V2LoadLayers(Torrent* t, const bytes& raw);
bytes V2BuildTorrent(Torrent* t);
bool V2AssignLayer(Torrent* t, int fi, const bytes& layer);
void V2MerkleFile(const std::vector<std::array<uint8_t, 32>>& leaves, int blocksPerPiece, bytes& root, bytes& layer);

// engine globals (engine_core.cpp)
extern CRITICAL_SECTION g_cs;
extern Settings g_set;
extern std::vector<Torrent*> g_torrents;
extern bytes g_peerId;
extern int g_port;
extern SOCKET g_udp, g_udp6;
bool SendDgram(const char* d, int n, const Addr& to); // UDP datagram via the v4 or v6 socket matching `to`
extern std::wstring g_dataDir;
extern std::atomic<bool> g_running;
extern std::wstring g_upnpStatus;
extern std::wstring g_natpmpStatus;

// ---- connection-failure reasons (Torrent::cf[])
enum { CF_TIMEOUT = 0, CF_REFUSED, CF_UNREACH, CF_CLOSED, CF_BADHS, CF_ENC, CF_UTP, CF_OTHER };
// ---- process-wide counters shown by session.stats and the 10 s engine.log summary (engine_extra.cpp)
struct DiagCounters {
    std::atomic<int> trkOk{0}, trkFail{0}, trkPeers{0}, trkUdpOk{0}, trkHttpOk{0};
    std::atomic<int> dhtPeers{0}, pexPeers{0}, lsdPeers{0};
    std::atomic<int> connTry{0}, connOk{0};
    std::atomic<int> netChanges{0};
    std::atomic<int64_t> bytesTcp{0}, bytesUtp{0}, bytesWeb{0};
    std::atomic<int> chokeEvents{0}, hashFails{0}, reqTimeouts{0}, rejects{0};
    std::atomic<int> failTcp[8], failUtp[8];
    std::atomic<int> dhtScrapes{0};
    std::atomic<int> trk6Ok{0}, trk6Fail{0}, trk6Peers{0}; // WP4: IPv6 UDP tracker announces
    DiagCounters() { for (int i = 0; i < 8; i++) { failTcp[i] = 0; failUtp[i] = 0; } }
};
extern DiagCounters g_diag;
// DNS (android_net.cpp on Android; zeros elsewhere)
struct DnsStatsT { int hit = 0, miss = 0, fail = 0, joined = 0, viaProxy = 0, viaDirect = 0, viaDoh = 0, viaStatic = 0, cacheSize = 0, negCached = 0; };
void DnsStats(DnsStatsT& s);
void DnsFlushNegative(); void DnsSetFallback(bool on);                               // network changed: forget failed lookups
bool NetDohResolve(const std::string& name, bool want6, std::vector<std::string>& v4, std::vector<std::string>& v6, uint32_t& ttl, int timeoutMs); // DoH by IP (engine_priv.cpp, mbedTLS builds)
// local-route signature: changes when the phone switches Wi-Fi <-> mobile or gets a new address (engine_extra.cpp)
std::string LocalRouteSig();
// tuning knobs (Settings::x), defaults chosen for a phone
int TuneInt(const char* key, int def, int lo, int hi);

struct Lock { Lock() { EnterCriticalSection(&g_cs); } ~Lock() { LeaveCriticalSection(&g_cs); } };

// announce results posted by tracker worker threads
struct AnnounceResult { int tid; std::string url; bool ok; std::wstring msg; int interval; int seeds, leechers; std::vector<Addr> peers; int minInterval = 0; bool alt = false; /* answer for the v2 half of a hybrid torrent */ };
void PostAnnounceResult(const AnnounceResult& r);
bool ParseHttpAnnounceBody(const bytes& body, AnnounceResult& r); // engine_net.cpp (also used by the unit tests)
void StartAnnounce(Torrent* t, int idx, const char* event); // engine_net.cpp
bool HttpFetchRange(const std::string& url, int64_t from, int64_t len, bytes& out, std::wstring& err); // engine_net.cpp: keep-alive pooled client on Android (engine_priv.cpp NetHttpRange)
bool NetHttpRange(const std::string& url, int64_t from, int64_t len, bytes& out, std::wstring& err, int timeoutMs); // engine_priv.cpp: pooled keep-alive Range GET (redirects cached, 206 verified)
void NetHttpPoolStats(int& opened, int& reused);
bool HttpFetch(const std::string& url, bytes& out, std::wstring& err, size_t maxBody);
void StartUpnp(int port);                                     // engine_net.cpp
void StopUpnp();
void StartNatPmp(int port);                                   // engine_net.cpp
void StopNatPmp();
extern std::wstring g_natpmpStatus;

// DHT (engine_dht.cpp)
void DhtInit(const bytes& savedState);
bytes DhtSave();
void DhtOnPacket(const char* data, int len, const Addr& from); // IPv4 and IPv6 (BEP 32)
void DhtVoteExternalIp(const bytes& ip, uint32_t voter); // 4 or 16 raw bytes (BEP 10 yourip / BEP 42)
bool DhtScrapeStart(Torrent* t); // BEP 33
void DhtTick();
bool DhtGetPeers(Torrent* t);   // false: no lookup could be started (routing table empty) - caller retries soon
int  DhtNodeCount();
void DhtAddNode(const Addr& a);
struct DhtStatsT { int nodes = 0, known = 0, lookups = 0, pending = 0; int64_t sent = 0, recv = 0, peersFound = 0; bool bootstrapped = false; int bootstrapAddrs = 0; int nodes6 = 0, known6 = 0; bool idCompliant = false; std::string extIp4, extIp6; int64_t scrapes = 0; };
void DhtStats(DhtStatsT& s); void DhtNetworkChanged();
void AddPeersToTorrent(Torrent* t, const std::vector<Addr>& peers, int source);
void UdpSend(const bytes& b, const Addr& to);
void PostExtraPeers(int tid, const std::vector<Addr>& peers, int source); // peers found by a side channel (IPv6 tracker announce): queued for the engine thread
bool Crc32cSelfTest(); uint32_t Crc32c(const uint8_t* d, size_t n);

// MSE (engine_mse.cpp)
bytes MakeHandshake(const bytes& ih);              // engine_core.cpp: 68-byte BT handshake
void MseStartOutgoing(Peer* p);                    // after TCP connect: send Ya + pad
bool MseOnData(Peer* p, const char* d, int n);     // feed raw bytes; returns false if the peer must be killed
void MseStartIncoming(Peer* p);                    // inbuf holds the first raw bytes of an encrypted incoming connection
void MseFlushOut(Peer* p);                         // encrypt pending outbuf bytes (call before send)
bool MseSelfTest();

// disk worker (engine_disk.cpp)
struct DiskResult { int tid = 0; int type = 0; int piece = -1; int status = 0; DWORD err = 0; int64_t len = 0; };
enum { DJ_PIECE = 0, DJ_BLOCKS = 1, DJ_CLOSE = 2 };
void DiskStart();
void DiskStop();
void DiskPost(int tid, int type, const std::shared_ptr<Storage>& st, int piece, int64_t off, std::vector<uint8_t>&& data, const bytes& hash);
bool DiskPopResult(DiskResult& r);
int64_t DiskQueuedBytes();
struct DiskStatsT { int64_t written = 0, jobs = 0, queued = 0; double avgMs = 0, maxMs = 0; };
void DiskStats(DiskStatsT& s);
bool DiskIdle();
bool StorageIO(const Storage& st, std::map<int, HANDLE>& fh, int64_t off, char* buf, int64_t len, bool write);
void CloseFiles(std::map<int, HANDLE>& fh);

// tracking (engine_track.cpp)
struct ProvJob { std::wstring name, hashHex, source, root, trackers; int64_t total = 0, completed = 0; std::vector<std::pair<std::wstring, std::pair<std::wstring, int64_t>>> files; /* display path, (full path, size) */ };
void ProvStart(const ProvJob& j); void ProvInit();
void AcctInit(); void AcctAdd(int64_t down, int64_t up); void AcctFlush(bool force); void AcctEnforce();
extern bool g_dataBlock;
bool ParseUpdate(const std::string& json, const char* plat, const std::string& cur, UpdateInfo& u, std::string& err);
std::string Sha256Hex(const void* d, size_t n); bool Sha256SelfTest();
void EnginePushEvent(const std::wstring& a, const std::wstring& b);

// IP filter (engine_extra.cpp)
bool IpBlocked(uint32_t ip);
static inline bool IpBlocked(const Addr& a) { return !a.is6 && IpBlocked(a.ip); } // filter lists are IPv4
// LSD (engine_extra.cpp)
void LsdOpen();
void LsdClose();
SOCKET LsdSocket();
void LsdOnReadable();
void LsdAnnounce(Torrent* t);

void StartTrackerListUpdater();
// tracker health table (engine_extra.cpp): one entry per scheme+host:port, shared by every torrent
void TrackerHealthNote(const std::string& url, bool ok, int ms); bool TrackerHealthSkip(const std::string& url); double TrackerHealthScore(const std::string& url); void TrackerHealthReset();
bool UrlHostIsV6Literal(const std::string& url); bool UrlIsLocal(const std::string& url); bool HaveGlobalV6(); // an IPv6 default route with a global source address exists (cached a few seconds)
std::vector<std::string> ExtraTrackers(); void SetExtraTrackersText(const std::string& text);

// privacy layer (engine_priv.cpp)
struct NetAdapter { std::wstring name, desc, guid; bool up = false, tunnel = false, has4 = false, has6 = false; sockaddr_in a4 = {}; sockaddr_in6 a6 = {}; };
std::vector<NetAdapter> NetListAdapters();
std::string ProtectStr(const std::string&); std::string UnprotectStr(const std::string&);
bool NetApply(const Settings& s); bool NetPoll();
bool NetBlocked(); void NetHold(bool on); bool OfflineMode(); std::wstring NetStatusText(); bool NetProxyActive(); bool NetProxyPeers(); bool NetProxyTrackers(); bool NetUdpAllowed(); bool NetIncomingAllowed(); bool NetBound(); bool NetOwnHttpNeeded();
bool NetBindLocal(SOCKET s, bool v6); void NetListenAddr4(sockaddr_in& sa); bool NetListenAddr6(sockaddr_in6& sa); bool NetBoundHas6();
bool NetProxyEndpoint(sockaddr_storage& sa, int& len, bool& is6);
void NetProxyUdpTick(); bool NetProxyUdpReady(sockaddr_storage& relay, int& len); void NetProxyUdpWrap(const Addr& dst, const char* d, int n, bytes& out); int NetProxyUdpParse(char* buf, int n, Addr& from); // SOCKS5 UDP ASSOCIATE
bool NetDohFallbackOn(); // DoH-by-IP fallback permitted
int NetLookup(const char* host, const char* port, const struct addrinfo* hints, struct addrinfo** res); // getaddrinfo, then DoH on Windows
bool NetHostile(); // a VPN binding or proxy is configured
void ProxyBegin(Peer* p); int ProxyFeed(Peer* p, const char* d, int n); int ProxyFeedRest(Peer* p);
SOCKET NetConnectHost(const std::string& host, int port, int timeoutMs, std::wstring& err, bool viaProxy);
bool NetHttpGet(const std::string& url, bytes& body, std::wstring& err, int timeoutMs, const std::string& method, const std::string& post, const std::string& hdrs, size_t maxBody, int* status);
std::wstring NetLeakTest();
struct NetStream; NetStream* NetStreamOpen(const std::string& host, int port, bool tls, int timeoutMs, std::wstring& err); bool NetStreamWrite(NetStream* s, const char* d, size_t n); int NetStreamRead(NetStream* s, bytes& out, int timeoutMs); void NetStreamClose(NetStream* s);

// helpers
static inline void SetRcvTimeout(SOCKET s, DWORD ms) {
#ifdef _WIN32
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char*)&ms, sizeof ms);
#else
    timeval tv; tv.tv_sec = ms / 1000; tv.tv_usec = (ms % 1000) * 1000; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
#endif
}
// ---- reliability bridges (engine_extra.cpp <-> engine_core.cpp)
// error: machine-readable code + human text; pauses the torrent (TS_ERROR) so nothing retries; the user resumes it after fixing the cause
void SetTorrentError(Torrent* t, const char* code, const std::wstring& msg);
const char* ClassifyIoError(DWORD winErr);                         // "disk_full" / "permission_denied" / "file_missing" / "disk_io"
int PeerBadStrikes(const Torrent* t, const Addr& a);               // strikes recorded for this address (0 if none) - read by the peer-ban logic
void NoteHashFailure(Torrent* t, int piece, const std::set<uint32_t>& contributors); // engine_extra.cpp: strikes + counters
int BwSchedApply(bool download, int curKiB);                       // bandwidth schedule: lowers curKiB (0 = unlimited) while the window is active
bool SeedTimeExceeded(const Torrent* t);
std::string NoPeersReason(Torrent* t, std::wstring* text);         // engine_extra.cpp
void RtcTick(u64 now); void RtcPump(); void RtcStop(); bool RtcAvailable(); const std::vector<std::string>& RtcDefaultTrackers(); // engine_rtc.cpp: WebTorrent (browser) peers
bool RtcAttachPeer(Torrent* t, SOCKET s, const Addr& a);        // engine_core.cpp: hand an open data channel over as a connected peer
bool WsMessageFields(const std::string& json, std::map<std::string, std::string>& out); // engine_rpc.cpp
static inline bool IsWsUrl(const std::string& u) { return !u.compare(0, 6, "wss://") || !u.compare(0, 5, "ws://"); }
void ReliabilityTick(u64 now);                                     // once per second from AutoTick (g_cs held)
void ReliabilityOnComplete(Torrent* t);
void CoreFindMore(Torrent* t, bool resetCands); void CoreKillPeer(Peer* p, bool fail); bool CoreIncomingSeen(); void CoreNetworkChanged(); // engine_core.cpp bridges (engine thread / g_cs held)
bool NetworkUp(); // cached once per second: a default route exists
Torrent* FindTorrent(int id);
bool KnownBadSource(const std::string& url); Torrent* FindTorrentIh(const bytes& ih); void AddPeersAlt(Torrent* t, const std::vector<Addr>& peers, int source);
