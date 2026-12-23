// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// engine.h - public API of the BitTorrent engine (thread-safe, all calls lock internally)
#pragma once
#include "util.h"

enum TState { TS_PAUSED = 0, TS_QUEUED, TS_CHECKING, TS_METADATA, TS_DOWNLOADING, TS_SEEDING, TS_ERROR, TS_DONE /* finished & stopped */ };

struct TorrentSnap {
    int id = 0; std::wstring name, savePath, error, category, comment, hashHex, createdBy;
    TState state = TS_PAUSED;
    int64_t totalSize = 0, wantedSize = 0, wantedDone = 0, downloaded = 0, uploaded = 0, pieceLen = 0;
    double progress = 0, dlRate = 0, ulRate = 0, ratio = 0, availability = 0, checkProgress = 0;
    int peers = 0, seeds = 0, swarmSeeds = -1, swarmPeers = -1, numPieces = 0, havePieces = 0, queuePos = 0;
    int64_t eta = -1, addedTime = 0, completedTime = 0, activeSecs = 0;
    bool sequential = false, hasMeta = false, isPrivate = false, forceStart = false;
    int dlLimit = 0, ulLimit = 0; // KiB/s, 0 = unlimited
    bool moving = false; double moveProgress = 0; // MoveStorage in progress (0..1)
    // stall diagnostics
    int knownPeers = 0, triedPeers = 0;           // candidate addresses known / already tried
    int trackersWorking = 0, trackersTotal = 0;
    bool connectable = false;                     // incoming connections have been seen (port reachable)
    int webSeeds = 0, webSeedsActive = 0;         // BEP 19 HTTP seeds (total / currently downloading)
    int64_t webSeedBytes = 0; double webSeedRate = 0; // bytes/s over all web seeds of the torrent
    int startAfter = 0; bool waitingOnOther = false; std::wstring startAfterName; // dependency chain: start only after torrent id `startAfter` completes
    std::wstring source; // how it was added (magnet / .torrent file / URL)
    bool vaulted = false; std::wstring wfStatus; int mergedWith = 0; // quarantine, workflow progress text, number of merged swarms
    // ---- reliability / observability (new fields only)
    int64_t completedBytes = 0;                   // verified bytes of the whole torrent (from the piece bitfield; right immediately after load, independent of the transfer counter `downloaded`)
    std::string errorCode;                        // machine-readable error: "" none, disk_full, permission_denied, file_missing, disk_io, move_failed, metadata_invalid, read_failed
    std::string noPeersReason; std::wstring noPeersText; // why there are no peers (see eng diagnostics): "", no_network, trackers_unreachable, trackers_ok_no_peers, dht_empty, all_peers_failed_connect, metadata_pending, dead_torrent_suspected, paused
    int hashFailures = 0, badPeers = 0;           // pieces that failed their hash / distinct peers that sent them
    int64_t seedSecs = 0;                         // seconds spent seeding (seed time limit)
    std::string map; double reach = -1; int missNobody = 0; std::wstring finishText; // finish line: 64 cells (a..j tenths present, A..J same but some of it with no connected peer, x skipped), reachable share, pieces nobody connected has
    std::wstring waitWhy;                         // why it is on hold: drive missing, disk space
    int reality = 0; std::wstring realityText;    // fake guard: 0 unknown, 1 looks right, 2 looks wrong, 3 a program / archive with a media name
    std::wstring diary, speedText; std::string speedCause; // swarm diary sentence, speed doctor sentence and main cause
    int stallRecoveries = 0; bool stalled = false; // stall watchdog: how many times it acted / zero speed right now for 60 s+
};
struct FileSnap { std::wstring path; int64_t size = 0, done = 0; int prio = 1; int verdict = 0, missing = 0; /* 0 unknown, 1 done, 2 can finish from connected peers, 3 blocked: `missing` pieces with none of them */ };
struct SpeedDoctor { int samples = 0; std::string cause; bool mine = false; std::wstring text, action; std::vector<std::pair<std::string, int>> shares; };
struct PeerSnap { std::wstring addr, client, flags, transport; double dl = 0, ul = 0, progress = 0; int64_t downloaded = 0, uploaded = 0; bool incoming = false; bool encrypted = false; };
struct TrackerSnap { std::wstring url, status; int seeds = -1, leechers = -1, peersGot = 0; int64_t nextIn = 0; bool working = false; bool isDefault = false; /* built-in public tracker */ bool manual = false; /* added by the user (torrents.addTrackers) */ };

// diagnostics for the UI ("why 0 peers?") - torrents.diagnose / session.stats
struct DiagSnap {
    int live = 0, seeds = 0, connecting = 0, incoming = 0, handshaking = 0;
    int trackersTotal = 0, trackersWorking = 0, trackersBusy = 0, trackersFailing = 0, trackersPending = 0; std::vector<std::pair<std::wstring, int>> trackerErrors; // status text -> how many trackers
    int candKnown = 0, candTried = 0, candBanned = 0, candFresh = 0, candWorked = 0; int candBySource[6] = {};
    int connTry = 0, connOk = 0; int fail[8] = {};
    int lastLiveAgoSec = -1; int starveStep = 0;
    bool dhtOn = false, pexOn = false, lsdOn = false, isPrivate = false, hasMeta = false, incomingSeen = false; int dhtNodes = 0;
    int port = 0; std::wstring upnp, natpmp, state;
    // WP0 throughput doctor (per torrent)
    int unchokedUs = 0, chokingUs = 0, interestedSent = 0, outReqs = 0, mseStage = 0, peersTcp = 0, peersUtp = 0, hist[4] = {}; double rateTcp = 0, rateUtp = 0, rateWeb = 0;
    int64_t wasted = 0; int webSeeds = 0, webSeedsActive = 0; int64_t webSeedBytes = 0;
};
struct WebSeedSnap { std::wstring url, status; int64_t bytes = 0; double rate = 0; int active = 0, fails = 0; };
struct TrackerListSource { std::string name; bool ok = false; int count = 0; int ms = 0; int64_t at = 0; };
struct TrackerListInfo { int count = 0, udp = 0, http = 0, https = 0, healthy = 0, skipped = 0, known = 0; int64_t updatedAt = 0; std::vector<TrackerListSource> sources; };
struct TrackerHealthRow { std::string url; int fails = 0; double ms = 0; bool skipped = false; int64_t lastOk = 0; };
struct SessionStatsSnap {
    double dlRate = 0, ulRate = 0; int64_t sessDown = 0, sessUp = 0; int peers = 0, seeds = 0, connecting = 0, torrents = 0, active = 0;
    int dhtNodes = 0, dhtKnown = 0, dhtLookups = 0; int64_t dhtSent = 0, dhtRecv = 0; bool dhtBootstrapped = false;
    int trkOk = 0, trkFail = 0, trkPeers = 0, trkWorking = 0, trkTotal = 0, pexPeers = 0, dhtPeers = 0, lsdPeers = 0;
    int dnsHit = 0, dnsMiss = 0, dnsFail = 0, dnsJoined = 0, dnsProxy = 0, dnsDirect = 0, dnsDoh = 0, dnsStatic = 0, dnsCache = 0, dnsNeg = 0;
    int connTry = 0, connOk = 0; int fail[8] = {}; int halfOpen = 0; int port = 0; bool incomingSeen = false; int netChanges = 0; int64_t uptimeSec = 0;
    std::wstring upnp, natpmp, route;
    // WP0 throughput doctor (session)
    int unchokedUs = 0, chokingUs = 0, interestedSent = 0, outReqs = 0, handshaking = 0, mseStage = 0, peersTcp = 0, peersUtp = 0, hist[4] = {}; // hist: peers by download rate 0-10, 10-50, 50-200, 200+ KB/s
    double rateTcp = 0, rateUtp = 0; int64_t bytesTcp = 0, bytesUtp = 0; int chokeEvents = 0, chokePerMin = 0;
    double loopAvgMs = 0, loopMaxMs = 0; int64_t diskQueued = 0, partBytes = 0, diskWritten = 0, diskJobs = 0; double diskJobAvgMs = 0, diskJobMaxMs = 0;
    int64_t wasted = 0; int hashFails = 0, reqTimeouts = 0, rejects = 0; int failTcp[8] = {}, failUtp[8] = {};
    double rateWeb = 0; int64_t webBytes = 0; int webActive = 0;
    int dht6Nodes = 0, dht6Known = 0; bool dhtIdCompliant = false; std::wstring dhtExtIp4, dhtExtIp6; int64_t dhtScrapes = 0;
    int utpMtu4 = 0, utpMtu6 = 0; int64_t utpAckImmediate = 0; int utpRcvBuf = 0; bool utpTimestamps = false;
};

struct Settings {
    std::wstring downloadDir, watchDir;
    int port = 0;                 // 0 = choose random on first run
    int dlLimit = 0, ulLimit = 0; // KiB/s global, 0 = unlimited
    int altDlLimit = 1024, altUlLimit = 256; bool altSpeed = false;
    int maxPeersPerTorrent = 200, maxPeersGlobal = 800, uploadSlots = 8, maxActiveDownloads = 5;
    double seedRatio = 0;         // 0 = seed forever
    bool dht = true, pex = true, upnp = true, lsd = true, startPaused = false;
    bool trayOnClose = true, notify = true, preventSleep = true, motw = true;
    int doneAction = 0;           // 0 nothing, 1 sleep, 2 shut down, 3 quit app (when all downloads finish)
    bool schedEnabled = false; int schedFrom = 1, schedTo = 7, schedDays = 127; // alt speeds between hours on days (bit0=Sun)
    bool askOnAdd = true;
    int encryption = 1;           // protocol encryption (MSE/PE): 0 plaintext only, 1 prefer encrypted (allow plaintext), 2 require encrypted
    bool addPublicTrackers = true; // add the built-in public tracker list to non-private torrents
    bool ipFilter = false; std::wstring ipFilterPath; // eMule .dat / PeerGuardian .p2p range list
    bool metadataCache = false;   // magnets: also try a public .torrent cache (itorrents.org) when peers are slow; off = privacy
    bool natpmp = true;           // NAT-PMP port mapping (in addition to UPnP)
    int dataLimitMB = 0; int dataLimitPeriod = 0; bool dataLimitCountUp = true; // data accountant: 0 off, 1 daily, 2 weekly (Mon-Sun), 3 monthly; limit in MiB (down + optionally up)
    bool utp = true;              // µTP (BEP 29) transport: lets uTorrent/BitTorrent/libtorrent peers that prefer UDP connect to us and lets us reach them
    // ---- privacy / network binding
    int proxyType = 0;            // 0 none, 1 SOCKS5, 2 HTTP (CONNECT)
    std::wstring proxyHost; int proxyPort = 1080; std::wstring proxyUser, proxyPass;
    bool proxyPeers = true, proxyTrackers = true;
    bool proxyStrict = true;      // while a proxy is set: no UDP at all (DHT, uTP, LSD, UDP trackers) and no incoming connections, so nothing can reveal the real IP
    std::wstring bindAdapter;     // network adapter (friendly name, description or GUID) every socket is bound to; empty = any
    bool killSwitch = true;       // bound adapter missing/down -> every transfer stops and no socket is opened
    // ---- remote control (JSON RPC + browser extension) and streaming
    bool rpcEnabled = false; int rpcPort = 8765; std::wstring rpcUser = L"admin"; std::string rpcSalt, rpcHash; bool rpcLan = false; std::string apiKey;
    bool streamLan = false;
    // ---- reliability / automation (all safe defaults)
    bool stallWatchdog = true;                                    // zero speed for ~60 s while downloading -> re-announce, DHT lookup, drop stalled links (with backoff)
    int resumeSaveSecs = 30;                                      // resume data is saved at least this often while a torrent downloads (10..600)
    bool moveOnComplete = false; std::wstring moveOnCompleteDir;  // finished torrents are moved here (empty dir = off)
    int seedTimeLimitMin = 0;                                     // stop seeding after this many minutes of seeding (0 = off); the ratio limit seedRatio still applies as well
    bool bwSchedEnabled = false; int bwSchedFrom = 0, bwSchedTo = 0, bwSchedDays = 127, bwSchedDl = 0, bwSchedUl = 0; // time-of-day limits: from/to are minutes after midnight (from == to = all day), days bit0 = Sunday, limits in KiB/s (0 = no extra limit); they can only lower the effective limit
    // ---- everything else lives in a string map so the GUI and automation modules can add options without touching this struct
    std::map<std::string, std::string> x;
    int XInt(const char* k, int def = 0) const { auto it = x.find(k); return it == x.end() ? def : atoi(it->second.c_str()); }
    bool XBool(const char* k, bool def = false) const { return XInt(k, def ? 1 : 0) != 0; }
    std::wstring XStr(const char* k, const wchar_t* def = L"") const { auto it = x.find(k); return it == x.end() ? std::wstring(def) : FromUtf8(it->second); }
    void XSet(const char* k, int v) { x[k] = std::to_string(v); }
    void XSetS(const char* k, const std::wstring& v) { x[k] = ToUtf8(v); }
};

struct UsageDay { int date = 0; int64_t down = 0, up = 0; };           // date = yyyymmdd (local)
struct UsageSummary { int64_t todayDown = 0, todayUp = 0, weekDown = 0, weekUp = 0, monthDown = 0, monthUp = 0, allDown = 0, allUp = 0; };
struct ProvFile { std::wstring path; int64_t size = 0; std::string sha256; };
struct ProvRecord { std::wstring name, hashHex, source, status, savePath, trackers; int64_t size = 0, completed = 0; std::vector<ProvFile> files; };

// lifecycle rule (qui-style): conditions are ANDed; each rule acts once per torrent; only finished torrents are ever touched
struct Rule {
    int id = 0; std::wstring name; bool enabled = true;
    int state = -1;                 // -1 any finished, 5 seeding, 7 finished & stopped
    double minRatio = 0; int minSeedHours = 0, minAgeDays = 0, minSizeMB = 0, maxSizeMB = 0;
    std::wstring category, tracker, nameContains;
    int action = 0;                 // 0 log only, 1 pause, 2 remove, 3 remove + data (Recycle Bin), 4 set category (arg), 5 upload limit (argInt KiB/s), 6 move storage (arg)
    std::wstring arg; int argInt = 0;
};
struct ImportItem { std::wstring client, torrentPath, savePath, name, category; int64_t size = 0; bool selected = true; };
struct VaultItem { int id = 0; std::wstring name, status, finalDir; };
struct SearchHit { std::wstring provider, title, url, magnet, size, detail; int seeders = -1; };
struct SearchProvider { std::wstring name, url; int kind = 0; /* 0 JSON, 1 RSS */ std::wstring itemsPath, titleKey, linkKey, sizeKey, seedKey; bool builtin = false, enabled = true; };
struct PowerStatus { bool onBattery = false; int percent = -1; bool pausedByPower = false; };
struct EngineStats { double dlRate = 0, ulRate = 0; int dhtNodes = 0, peers = 0, active = 0; int port = 0; std::wstring portStatus, upnpStatus; int64_t sessDown = 0, sessUp = 0; };

// compact diagnostics snapshot (diagnostics.snapshot RPC)
struct DiagPeerRow { std::wstring addr, client; double dl = 0, ul = 0; bool unchoked = false, utp = false; int outReqs = 0, badStrikes = 0; };
struct DiagTrackerRow { std::wstring url, status; int fails = 0; bool working = false; int seeds = -1, leechers = -1, peersGot = 0; };
struct DiagnosticsSnap {
    int torrentId = 0; bool found = false; std::wstring state, errorText; std::string errorCode, noPeersReason; std::wstring noPeersText;
    int peersFound = 0 /*known addresses*/, peersConnected = 0, peersUnchoked = 0, seedsConnected = 0, requestsInFlight = 0, connecting = 0;
    std::vector<DiagPeerRow> topPeers; // 10 fastest by download rate
    int connFail[8] = {}; int connTry = 0, connOk = 0;
    std::vector<DiagTrackerRow> trackers;
    int dhtNodes = 0; bool dhtOn = false, dhtBootstrapped = false;
    int listenPort = 0; bool portReachable = false; bool portReachableKnown = false; // incoming connection seen since start / last network change
    bool networkUp = true; int stallRecoveries = 0; int64_t stalledForSec = 0;
    int hashFailures = 0; int badPeerCount = 0;
    int64_t completedBytes = 0, totalBytes = 0;
};
struct UpdateInfo { bool available = false; std::string version, url, sha256, notes; };
namespace eng {
    bool UpdateLookup(const std::string& manifest, const char* plat, UpdateInfo& u, std::wstring& err);   // blocking: worker thread only
    bool UpdateDownload(const UpdateInfo& u, std::string& file, std::wstring& err);                     // blocking; false unless the SHA-256 matches
    // engine reliability (engine_extra.cpp)
    void NetworkChanged();                    // connectivity changed (call from the Android service): rebinds listeners if needed, re-announces, restarts DHT bootstrap, clears connect backoff
    bool GetDiagnostics(int id, DiagnosticsSnap& out); // id 0 = session-wide (torrent fields empty)
    // automation (engine_auto.cpp / engine_flow.cpp / engine_tools.cpp)
    std::vector<Rule> GetRules(); void SetRules(const std::vector<Rule>& v); std::vector<std::wstring> GetRuleLog();
    int SetExcludeRegex(int id, const std::wstring& pattern);   // marks matching files "do not download"; returns count, -1 invalid regex
    int CrossSeedScan(int id);                                  // existing data of identical files on disk -> verify and seed from it
    bool WorkflowRun(int id); std::wstring WorkflowStatus(int id);
    std::vector<VaultItem> GetVault(); bool VaultRelease(int id); bool VaultRescan(int id);
    PowerStatus GetPower();
    std::vector<ImportItem> ImportScan(const std::wstring& extraFolder = L""); int ImportAdd(const std::vector<ImportItem>& items, bool paused, std::wstring& err);
    std::wstring InspectTorrent(const std::wstring& path);                                                     // torrenttools-style report
    bool EditTorrent(const std::wstring& in, const std::wstring& out, const std::vector<std::string>* trackers, const std::string* comment, const std::string* source, const bool* priv, const std::wstring* setName, std::wstring& err);
    std::wstring VerifyTorrentData(const std::wstring& torrentPath, const std::wstring& dataDir, volatile double* progress, volatile bool* cancel); // verify without adding
    bool CreateTorrentEx(const std::wstring& source, const std::vector<std::string>& trackers, const std::string& comment, bool isPrivate, int64_t pieceLen, int mode /*0 v1, 1 hybrid, 2 v2*/, const std::wstring& outFile, volatile double* progress, volatile bool* cancel, std::wstring& err);
    // remote control + streaming + search
    bool RpcStart(); void RpcStop(); std::wstring RpcStatus(); void RpcSetPassword(const std::wstring& user, const std::wstring& password); std::string RpcApiKey(bool regenerate);
    bool ExportBrowserExtension(const std::wstring& folder, std::wstring& err);
    std::string StreamUrl(int id, int fileIndex); bool StreamOpenPlayer(int id, int fileIndex, std::wstring& err);
    std::vector<SearchProvider> GetSearchProviders(); void SetSearchProviders(const std::vector<SearchProvider>& v);
    std::vector<SearchHit> Search(const std::wstring& query, std::wstring& err);      // blocking
    // IRC announce (autobrr-style) and external engines
    bool IrcStart(); void IrcStop(); std::wstring IrcStatus(); std::vector<std::wstring> IrcLog();
    bool ExternalEngineAvailable(int which /*0 aria2, 1 webtorrent*/); int ExternalEngineAdd(int which, int id, std::wstring& err);
    void ServicesApply();   // start/stop/restart the RPC server and IRC monitor to match Settings (call from the UI thread after SetSettings)
    bool Start(const std::wstring& dataDir);
    void Stop();
    Settings GetSettings();
    void SetSettings(const Settings& s);

    // returns torrent id (>0) or 0 on error (err filled). Duplicate -> returns existing id and err = "already added".
    int AddTorrentFile(const std::wstring& path, const std::wstring& saveDir, bool paused, std::wstring& err, const std::vector<int>* prios = nullptr, const std::wstring& category = L"");
    int AddTorrentData(const bytes& data, const std::wstring& saveDir, bool paused, std::wstring& err, const std::vector<int>* prios = nullptr, const std::wstring& category = L"");
    int AddMagnet(const std::string& uri, const std::wstring& saveDir, bool paused, std::wstring& err, const std::wstring& category = L"");

    // parse a .torrent for preview (name, files) without adding
    bool PeekTorrent(const bytes& data, std::wstring& name, std::vector<FileSnap>& files, std::wstring& err, std::wstring* hashHex = nullptr);

    int AddUrl(const std::string& uri, const std::wstring& saveDir, bool paused, std::wstring& err); // magnet: or http(s) link to a .torrent; blocking (fetches the file)
    bool StreamFileInfo(int id, int fileIdx, std::wstring& name, int64_t& size, bool& complete);
    int64_t StreamRead(int id, int fileIdx, int64_t off, char* buf, int64_t len, bool& eof);
    bool AddPeer(int id, const std::string& hostPort); // manual peer "1.2.3.4:6881" / "[::1]:6881" / "host:port" (resolved on a worker thread)
    bool GetDiag(int id, DiagSnap& out);
    void GetSessionStats(SessionStatsSnap& out);
    void Pause(int id);
    void PauseAll();
    void ResumeAll();
    void SetForceStart(int id, bool on);
    void Resume(int id);
    void Remove(int id, bool deleteFiles);
    void Recheck(int id);
    void Reannounce(int id);
    void SetSequential(int id, bool on);
    void SetFilePriority(int id, int fileIdx, int prio);
    void SetTorrentLimits(int id, int dlKiB, int ulKiB);
    void SetCategory(int id, const std::wstring& cat);
    void MoveQueue(int id, int delta);
    void AddTrackers(int id, const std::vector<std::string>& urls);
    int AddTrackersEx(int id, const std::vector<std::string>& urls, std::vector<std::string>& rejected, bool& isPrivate); // returns how many were new; private torrents: nothing is added (BEP 27)
    int RemoveTracker(int id, const std::string& url);  // 1 removed, 0 not found, -1 built-in public tracker (cannot be removed)
    void GetWebSeeds(int id, std::vector<WebSeedSnap>& out);
    void GetTrackerListInfo(TrackerListInfo& out); void RefreshTrackerList();
    void GetTrackerHealth(std::vector<TrackerHealthRow>& out, int maxRows);
    bool DhtScrape(int id, int64_t& seeds, int64_t& peers, int64_t& ageSec, bool& pending); // BEP 33 estimate (starts a lookup when none is fresh); false: unknown id
    bool GetSpeedDoctor(int id, SpeedDoctor& d);
    bool LastCopyWarning(int id, std::wstring& text);   // true: pausing or removing may take the last visible full copy out of the swarm
    std::string ParcelNeed(int id, std::wstring& err);  // text to send to someone who has the data
    int ParcelExport(const std::string& need, const std::wstring& path, int64_t maxBytes, std::wstring& err); // pieces written, -1 on error (reads the disk: call from a worker)
    int ParcelImport(const std::wstring& path, int& id, std::wstring& err); // verified pieces added, -1 on error (worker)
    std::string GetMagnet(int id);
    bool ExportTorrent(int id, const std::wstring& path);

    void GetList(std::vector<TorrentSnap>& out);
    bool GetTorrent(int id, TorrentSnap& out);
    void GetFiles(int id, std::vector<FileSnap>& out);
    void GetPeers(int id, std::vector<PeerSnap>& out);
    void GetTrackers(int id, std::vector<TrackerSnap>& out);
    void GetPieces(int id, std::vector<uint8_t>& out); // 0 missing, 1 partial, 2 have, 3 skipped
    void GetHistory(std::vector<float>& dl, std::vector<float>& ul); // last 300 seconds, bytes/s
    EngineStats GetStats();
    bool AltSpeedActive();
    bool PopEvent(std::wstring& title, std::wstring& text); // completion notifications
    bool AllDownloadsFinished(); // for auto-shutdown

    // IP filter: load an eMule .dat or PeerGuardian .p2p file (call from any thread; parsing happens outside the engine lock).
    // Returns the number of ranges loaded (0 + err on failure). Settings.ipFilter/ipFilterPath load automatically.
    int LoadIpFilter(const std::wstring& path, std::wstring* err = nullptr);
    int IpFilterCount();
    // Move a torrent's data to another folder (pauses activity, moves on a worker thread, resumes).
    // Progress in TorrentSnap.moving / moveProgress; result as an event + TorrentSnap.error on failure.
    bool MoveStorage(int id, const std::wstring& newDir);
    // re-announce all trackers (respecting their min interval), fresh DHT/LSD lookup, retry failed peers, metadata cache (if enabled)
    void FindMorePeers(int id);
    // dependency chain: torrent `id` waits (queued) until torrent `afterId` has completed. afterId = 0 clears it. Cycles are rejected.
    bool SetStartAfter(int id, int afterId);
    // data accountant: per-day usage (newest first, up to 120 days) + today / this week / this month totals
    void GetUsage(std::vector<UsageDay>& days, UsageSummary& sum);
    bool DataLimitReached();
    // provenance: local record of source, info-hash, per-file SHA-256, completion time and verification status (newest first)
    void GetProvenance(std::vector<ProvRecord>& out);
    bool ExportProvenance(const std::wstring& csvPath);
    bool HashFile(const std::wstring& path, std::string& sha256Hex, volatile bool* cancel = nullptr); // streaming SHA-256 of any file (blocking: call from a worker thread)

    // privacy: adapters, status, leak test
    struct AdapterInfo { std::wstring name, desc, address; bool up = false, tunnel = false; };
    void GetAdapters(std::vector<AdapterInfo>& out);
    std::wstring NetworkStatus();   // "Bound to X" / kill-switch text
    bool NetworkBlocked();
    std::wstring LeakTest();        // blocking, runs a few HTTP requests: call from a worker thread

    // torrent creation (blocking; call from a worker thread). progress 0..1 written to *progress
    bool CreateTorrent(const std::wstring& source, const std::vector<std::string>& trackers, const std::string& comment,
                       bool isPrivate, int64_t pieceLen, const std::wstring& outFile, volatile double* progress,
                       volatile bool* cancel, std::wstring& err);
}
