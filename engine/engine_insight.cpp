// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// engine_insight.cpp - what the engine can tell a person about a download, and the guards that act on it:
//   finish line   which missing pieces are available from the peers connected right now (map, per file, percent reachable)
//   speed doctor  measured share of time per cause of slowness, over the last five minutes
//   swarm diary   the hours at which a full copy was online, and the next likely window
//   last copy     warning before the only visible full copy leaves the swarm
//   fake guard    first bytes of a media file compared with its extension
//   drive guard   a missing drive / share pauses the torrent and never touches its verified-piece map
//   space guard   downloads wait while the disk has too little room
//   parcels       hash-checked exchange of missing pieces as a file, with no connection between the two people
#include "internal.h"
#include <cmath>
#include <ctime>
static const u64 FULL_FRESH = 30 * 60000ULL;

// ============================================================== volumes: presence and free space, probed off the engine thread (a dead share can block for seconds)
struct VolInfo { bool present = true; int64_t freeB = -1; };
static std::map<std::wstring, VolInfo> g_vol; // guarded by g_cs
std::wstring VolumeRoot(const std::wstring& p) {
#ifdef _WIN32
    if (p.size() >= 3 && p[1] == L':') return p.substr(0, 2) + L"\\";
    if (p.size() > 2 && p[0] == L'\\' && p[1] == L'\\') { size_t a = p.find(L'\\', 2); if (a == std::wstring::npos) return L""; size_t b = p.find(L'\\', a + 1); return p.substr(0, b == std::wstring::npos ? p.size() : b) + L"\\"; }
    return L"";
#else
    std::wstring s = p; for (auto& c : s) if (c == L'\\') c = L'/';
    std::vector<std::wstring> v; size_t i = 0; while (i < s.size()) { size_t e = s.find(L'/', i); if (e == std::wstring::npos) e = s.size(); if (e > i) v.push_back(s.substr(i, e - i)); i = e + 1; }
    size_t n = v.size() >= 2 && (v[0] == L"storage" || v[0] == L"mnt") ? 2 : v.size() >= 3 && v[0] == L"media" ? 3 : 0; // removable storage is mounted here
    std::wstring r; for (size_t k = 0; k < n; k++) r += L"/" + v[k]; return r;
#endif
}
static bool VolPresent(const std::wstring& root) { return root.empty() || GetFileAttributesW(root.c_str()) != INVALID_FILE_ATTRIBUTES; }
static int64_t VolFree(std::wstring dir) { // walks up to the first folder that exists
    for (int k = 0; k < 40 && !dir.empty(); k++) {
        if (GetFileAttributesW(dir.c_str()) != INVALID_FILE_ATTRIBUTES) { ULARGE_INTEGER f; return GetDiskFreeSpaceExW(dir.c_str(), &f, nullptr, nullptr) ? (int64_t)f.QuadPart : -1; }
        size_t s = dir.find_last_of(L"\\/"); if (s == std::wstring::npos || s == 0) return -1; dir = dir.substr(0, s); if (dir.size() == 2 && dir[1] == L':') dir += L"\\";
    }
    return -1;
}
bool DriveMissingNow(Torrent* t) { return !VolPresent(VolumeRoot(t->saveDir)); } // load time only: asks the system directly
static DWORD WINAPI VolThread(LPVOID) {
    while (g_running) {
        std::map<std::wstring, std::wstring> dirs; { Lock l; for (auto t : g_torrents) if (!t->removeReq) dirs[t->saveDir] = VolumeRoot(t->saveDir); }
        std::map<std::wstring, VolInfo> r; std::map<std::wstring, bool> roots;
        for (auto& d : dirs) { auto it = roots.find(d.second); if (it == roots.end()) it = roots.emplace(d.second, VolPresent(d.second)).first; VolInfo v; v.present = it->second; if (v.present) v.freeB = VolFree(d.first); r[d.first] = v; }
        { Lock l; g_vol.swap(r); }
        for (int k = 0; k < 15 && g_running; k++) Sleep(200);
    }
    return 0;
}
void InsightStart() { HANDLE h = CreateThread(nullptr, 0, VolThread, nullptr, 0, nullptr); if (h) CloseHandle(h); }
static std::wstring DriveName(Torrent* t) { std::wstring r = VolumeRoot(t->saveDir); while (r.size() > 2 && (r.back() == L'\\' || r.back() == L'/')) r.pop_back(); return r; }

// true: this download has to wait for disk space
bool SpaceHold(Torrent* t) {
#ifdef BITTI_ANDROID
    const int def = 0; // the Android service has its own low-storage hold
#else
    const int def = 512;
#endif
    int64_t minB = (int64_t)g_set.XInt("min_free_mb", def) << 20; t->spaceNeed = 0;
    if (minB <= 0 || !t->hasMeta || t->forceStart) { t->spaceHold = false; return false; }
    auto it = g_vol.find(t->saveDir); if (it == g_vol.end() || it->second.freeB < 0) return t->spaceHold;
    int64_t fr = it->second.freeB, need = minB + (t->spaceHold ? 200LL << 20 : 0); // hysteresis, so it does not flap
    if (!t->wasActive && t->haveCnt == 0 && t->parts.empty()) need += t->wantedSize(); // not started: it must fit completely
    t->spaceHold = fr < need; if (t->spaceHold) t->spaceNeed = need - fr; return t->spaceHold;
}

// ============================================================== finish line
void MapOf(Torrent* t, bool full) { // refreshed at most once a second
    u64 now = NowMs(); if (t->insAt && now - t->insAt < 1000 && !full) return; t->insAt = now;
    int live = 0; for (auto p : t->peers) if (p->handshook && !p->dead) live++;
    bool web = false; for (auto& w : t->webSeeds) if (w.fails < 3 && w.bad < 3) web = true;
    bool complete = CoreIsComplete(t), known = live > 0 || web || complete;
    int64_t want = 0, reach = 0; int nobody = 0; const int B = 64; int n = t->numPieces;
    int tot[B] = {}, hv[B] = {}, un[B] = {};
    for (int i = 0; i < n; i++) {
        if (!t->pprio[i]) continue;
        int b = (int)((int64_t)i * B / n); bool h = t->have[i] || (i < (int)t->writing.size() && t->writing[i]); int64_t sz = std::min<int64_t>(t->pieceLen, t->total - (int64_t)i * t->pieceLen);
        want += sz; tot[b]++; if (h) hv[b]++; bool r = h || web || t->avail[i] > 0; if (r) reach += sz; else { un[b]++; nobody++; }
    }
    std::string m(B, 'x'); int last = -1; // a..j: tenths present, everything else in the bucket can be fetched; A..J: some of it is with nobody connected; x: skipped; small torrents: a bucket repeats its neighbour
    for (int b = 0; b < B; b++) { int k = b; if (!tot[b]) { if (n < B && last >= 0) k = last; else continue; } else last = b; int lv = hv[k] >= tot[k] ? 9 : std::min(8, hv[k] * 9 / tot[k]); m[b] = (char)((known && un[k] ? 'A' : 'a') + lv); }
    t->insMap = m; t->insReach = !known ? -1 : want ? (double)reach / want : 1; t->insNobody = known ? nobody : 0;
}
int FileVerdict(Torrent* t, const FileEnt& f, int& missing) { // 0 unknown, 1 done, 2 can finish from the peers connected now, 3 blocked
    missing = 0; if (f.len == 0) return 1; int a = (int)(f.off / t->pieceLen), b = (int)((f.off + f.len - 1) / t->pieceLen); bool done = true, web = false; int live = 0;
    for (auto& w : t->webSeeds) if (w.fails < 3 && w.bad < 3) web = true;
    for (auto p : t->peers) if (p->handshook && !p->dead) live++;
    for (int i = a; i <= b && i < t->numPieces; i++) if (!t->have[i]) { done = false; if (!web && t->avail[i] <= 0) missing++; }
    if (done) return 1; if (!live && !web) { missing = 0; return 0; } return missing ? 3 : 2;
}

// ============================================================== speed doctor
static const char* const kCause[] = { "", "limit", "disk", "no_peers", "nothing_needed", "choked", "remote", "starting" };
static const wchar_t* const kCauseText[] = { L"", L"your own speed limit", L"this device's disk is busy", L"no peer is connected", L"connected peers have no piece you still need", L"connected peers have not given you a slot yet", L"the peers' own upload speed", L"connections are still starting up" };
void SpeedSample(Torrent* t) {
    if (t->state != TS_DOWNLOADING) { t->spd.clear(); t->spdPos = 0; return; }
    uint8_t c = (uint8_t)CoreSpeedCause(t);
    if (t->spd.size() < 300) t->spd.push_back(c); else { t->spd[t->spdPos % 300] = c; t->spdPos++; }
}
// only a hint, and only after long enough: a quiet swarm also has nobody knocking
static bool PortLooksClosed(Torrent* t) {
    u64 wait = (u64)TuneInt("portHintSecs", 600, 5, 86400) * 1000; int live = 0; for (auto p : t->peers) if (p->handshook && !p->dead) live++;
    return !CoreIncomingSeen() && NetIncomingAllowed() && !NetBlocked() && NetworkUp() && live < 10 && t->activeSince && NowMs() - t->activeSince > wait;
}
void SpeedDoctorOf(Torrent* t, SpeedDoctor& d) {
    int n[8] = {}; for (auto c : t->spd) if (c < 8) n[c]++;
    d.samples = (int)t->spd.size(); if (d.samples < 30) { d.text = t->state == TS_DOWNLOADING ? L"Measuring. An answer needs 30 seconds of data." : L""; return; }
    std::vector<std::pair<int, int>> v; for (int i = 1; i < 8; i++) if (n[i]) v.push_back({ n[i], i }); std::sort(v.rbegin(), v.rend());
    for (auto& x : v) d.shares.push_back({ kCause[x.second], (int)std::lround(100.0 * x.first / d.samples) });
    d.cause = kCause[v[0].second]; d.mine = v[0].second <= 2; int pct = d.shares[0].second;
    wchar_t b[64]; swprintf(b, 64, d.samples >= 290 ? L"%d%% of the last 5 minutes: " : L"%d%% of the time so far: ", pct); d.text = b; d.text += kCauseText[v[0].second]; d.text += L".";
    if (v.size() > 1 && d.shares[1].second >= 10) { swprintf(b, 64, L" %d%%: ", d.shares[1].second); d.text += b; d.text += kCauseText[v[1].second]; d.text += L"."; }
    d.action = v[0].second == 1 ? L"raise_limit" : v[0].second == 2 ? L"check_disk" : v[0].second >= 3 && v[0].second <= 5 ? L"find_peers" : L"";
    bool port = v[0].second >= 3 && v[0].second <= 6 && PortLooksClosed(t);
    if (port) { d.text += L" Nobody has been able to connect to you so far, so your port may be closed."; if (d.action.empty() || d.action == L"find_peers") d.action = L"check_port"; }
    else if (!n[1] && !n[2]) d.text += L" Nothing on this device is holding it back.";
}
bool eng::GetSpeedDoctor(int id, SpeedDoctor& d) { Lock l; for (auto t : g_torrents) if (t->id == id && !t->removeReq) { SpeedDoctorOf(t, d); return true; } return false; }

// ============================================================== swarm diary
// 96 quarter-hour slots in UTC, so a move to another time zone (or India's +5:30) never shifts what was learned; only the sentence is in local time
static const int SLOTS = 96;
struct Diary { int obs[SLOTS] = {}, full[SLOTS] = {}; std::vector<int> days; int curSlot = -1; bool curFull = false; bool loaded = false; };
static std::map<bytes, Diary> g_diary;
static int UtcMinute() { return (int)(time(nullptr) % 86400 / 60); }
static int UtcOffsetMin() { SYSTEMTIME s; GetLocalTime(&s); int d = s.wHour * 60 + s.wMinute - UtcMinute(); d = (d + 2880 + 7) / 15 * 15 % 1440; return d > 840 ? d - 1440 : d; } // rounded to a quarter hour; +14:00 is the largest zone
static std::wstring DiaryPath(Torrent* t) { return g_dataDir + L"\\torrents\\" + FromUtf8(ToHex(t->ih)) + L".diary"; }
// diaries written before 2.1.2 hold 24 local hours; one watched hour becomes its four quarters
void DiaryFromHours(const int o24[24], const int f24[24], int off, int obs[SLOTS], int full[SLOTS]) {
    for (int i = 0; i < SLOTS; i++) obs[i] = full[i] = 0;
    for (int h = 0; h < 24; h++) for (int q = 0; q < 4; q++) { int s = ((h * 60 + q * 15 - off) % 1440 + 1440) % 1440 / 15; obs[s] += o24[h]; full[s] += f24[h]; }
}
static bool ReadCounts(const BVal* l, int* out, int n) { if (!l || l->t != BVal::LIST || (int)l->l.size() != n) return false; for (int i = 0; i < n; i++) out[i] = (int)std::max<int64_t>(0, std::min<int64_t>(100000, l->l[i].i)); return true; }
static Diary& DiaryOf(Torrent* t) {
    Diary& d = g_diary[t->ih]; if (d.loaded) return d; d.loaded = true; bytes raw; BVal v;
    if (ReadWholeFile(DiaryPath(t), raw) && BDecode(raw, v) && v.t == BVal::DICT) {
        int o[24], f[24]; const BVal* dy = v.get("d");
        if (!(ReadCounts(v.get("oq"), d.obs, SLOTS) && ReadCounts(v.get("fq"), d.full, SLOTS)) && ReadCounts(v.get("o"), o, 24) && ReadCounts(v.get("f"), f, 24)) DiaryFromHours(o, f, UtcOffsetMin(), d.obs, d.full);
        for (int i = 0; i < SLOTS; i++) d.full[i] = std::min(d.full[i], d.obs[i]);
        if (dy && dy->t == BVal::LIST) for (auto& x : dy->l) if (d.days.size() < 60) d.days.push_back((int)x.i);
    }
    return d;
}
static void DiarySave(Torrent* t, Diary& d) {
    BVal v = BVal::Dict(), o = BVal::List(), f = BVal::List(), dy = BVal::List(); for (int i = 0; i < SLOTS; i++) { o.l.push_back(BVal::Int(d.obs[i])); f.l.push_back(BVal::Int(d.full[i])); } for (int x : d.days) dy.l.push_back(BVal::Int(x));
    v["oq"] = o; v["fq"] = f; v["d"] = dy; WriteWholeFileAtomic(DiaryPath(t), BEncode(v));
}
// pure function (unit tested): what the counts say, in one sentence. "" = not enough data to claim anything
std::wstring DiaryForecast(const int obs[SLOTS], const int full[SLOTS], int days, int utcMinNow, int off) {
    int O = 0, F = 0; for (int i = 0; i < SLOTS; i++) { O += obs[i]; F += full[i]; }
    if (days < 3 || O < 96) return L"";
    auto hrs = [](int quarters) { return (quarters + 2) / 4; }; wchar_t b[220]; double all = (double)F / O;
    if (F == 0) { swprintf(b, 220, L"No full copy seen in %d hours watched on %d days.", hrs(O), days); return b; }
    if (all >= 0.9) { swprintf(b, 220, L"A full copy was online in %d of %d hours watched: almost always.", hrs(F), hrs(O)); return b; }
    int best = -1; double br = -1; int bo = 0, bf = 0;
    for (int s = 0; s < SLOTS; s++) { // a 4-hour window; quarters never watched say nothing, and at least half of the window must have been watched
        int o = 0, f = 0, seen = 0; for (int k = 0; k < 16; k++) { int i = (s + k) % SLOTS; o += obs[i]; f += full[i]; seen += obs[i] > 0; }
        if (o < 24 || seen < 8) continue; double r = (f / 4.0 + 0.5) / (o / 4.0 + 1.0); if (r > br + 1e-9) { br = r; best = s; bo = o; bf = f; }
    }
    if (best < 0 || br - all < 0.2) { swprintf(b, 220, L"A full copy was online in %d of %d hours watched, with no clear pattern.", hrs(F), hrs(O)); return b; }
    int wait = (best * 15 - utcMinNow + 1440) % 1440, from = ((best * 15 + off) % 1440 + 1440) % 1440, to = (from + 240) % 1440; bool in = (utcMinNow - best * 15 + 1440) % 1440 < 240;
    swprintf(b, 220, L"A full copy was online in %d of %d hours watched between %02d:%02d and %02d:%02d. ", hrs(bf), hrs(bo), from / 60, from % 60, to / 60, to % 60); std::wstring r = b;
    if (in) return r + L"That window is open now.";
    int h = (wait + 30) / 60; if (wait < 60) swprintf(b, 220, L"Next window in about %d minutes.", std::max(1, wait)); else swprintf(b, 220, L"Next window in about %d hour%ls.", h, h == 1 ? L"" : L"s");
    return r + b;
}
static void DiaryTick(Torrent* t, int utcMin) {
    if (t->isPrivate || !(t->state == TS_DOWNLOADING || t->state == TS_SEEDING)) return; // only time in which this app was really looking
    Diary& d = DiaryOf(t); bool full = t->fullSeenAt && NowMs() - t->fullSeenAt < 600000; int s = utcMin / 15;
    if (!full && t->state == TS_DOWNLOADING && t->insReach >= 1.0) full = true;
    if (d.curSlot != s) {
        d.curSlot = s; d.curFull = full; d.obs[s]++; if (full) d.full[s]++;
        int dn = (int)(time(nullptr) / 86400); if (std::find(d.days.begin(), d.days.end(), dn) == d.days.end()) { d.days.push_back(dn); if (d.days.size() > 60) d.days.erase(d.days.begin()); }
        DiarySave(t, d);
    } else if (full && !d.curFull) { d.curFull = true; d.full[s]++; DiarySave(t, d); }
}
std::wstring DiaryText(Torrent* t) { if (t->isPrivate) return L""; Diary& d = DiaryOf(t); return DiaryForecast(d.obs, d.full, (int)d.days.size(), UtcMinute(), UtcOffsetMin()); }

// ============================================================== last copy
// pure function (unit tested): the other people together hold every piece, so the torrent survives without us
bool OthersHoldAll(const std::vector<int>& avail) { if (avail.empty()) return false; for (int a : avail) if (a <= 0) return false; return true; }
bool eng::LastCopyWarning(int id, std::wstring& text) {
    Lock l; for (auto t : g_torrents) if (t->id == id && !t->removeReq) {
        text.clear(); if (!t->hasMeta || t->haveCnt == 0 || !(t->state == TS_SEEDING || t->state == TS_DOWNLOADING)) return false;
        int seeds = 0, leech = 0, trS = -1, trL = 0; for (auto p : t->peers) if (p->handshook && !p->dead) { if (p->seed) seeds++; else leech++; }
        for (auto& tr : t->trackers) { trS = std::max(trS, tr.seeds); trL = std::max(trL, tr.leechers); }
        bool complete = CoreIsComplete(t); int waiting = std::max(leech, trL);
        if (seeds || (t->fullSeenAt && NowMs() - t->fullSeenAt < FULL_FRESH) || trS > (complete ? 1 : 0) || waiting <= 0 || OthersHoldAll(t->avail)) return false;
        wchar_t b[240];
        if (complete) swprintf(b, 240, L"No other full copy has been seen. %d %ls still downloading this. If you leave now, they may never finish.", waiting, waiting == 1 ? L"person is" : L"people are");
        else { int u = 0; for (int i = 0; i < t->numPieces; i++) if (t->have[i] && t->avail[i] <= 0) u++; if (!u || !leech) return false; swprintf(b, 240, L"You hold %d %ls that nobody connected to you has.", u, u == 1 ? L"piece" : L"pieces"); }
        text = b; return true;
    }
    return false;
}

// ============================================================== fake guard
static std::wstring Trimmed(std::wstring p) { while (!p.empty() && (p.back() == L'.' || p.back() == L' ')) p.pop_back(); return p; } // Windows drops these, so "film.exe. " is film.exe
static std::wstring ExtOf(const std::wstring& p0) { std::wstring p = Trimmed(p0); size_t s = p.find_last_of(L"\\/"), d = p.rfind(L'.'); if (d == std::wstring::npos || (s != std::wstring::npos && d < s)) return L""; std::wstring e = p.substr(d + 1); for (auto& c : e) c = towlower(c); return e; }
static bool IsIn(const std::wstring& e, const wchar_t* list) { return !e.empty() && (std::wstring(L"|") + list + L"|").find(L"|" + e + L"|") != std::wstring::npos; }
static const wchar_t* const MEDIA = L"mkv|mp4|m4v|mov|avi|webm|wmv|flv|ts|m2ts|mpg|mpeg|mp3|flac|m4a|ogg|opus|wav|aac|pdf|epub|jpg|jpeg|png|gif|webp";
static const wchar_t* const RISKY = L"exe|scr|lnk|pif|com|bat|cmd|vbs|vbe|js|jse|wsf|hta|msi|ps1|cpl|jar|apk";
// pure function (unit tested): 0 cannot tell, 1 looks right, 2 looks wrong, 3 a program or archive dressed up as media
int HeadCheck(const std::wstring& ext, const uint8_t* h, size_t n, std::wstring& what) {
    if (n < 16 || !IsIn(ext, MEDIA)) return 0;
    auto at = [&](size_t o, const char* s, size_t k) { return n >= o + k && memcmp(h + o, s, k) == 0; };
    if (at(0, "MZ", 2) || at(0, "\x7f" "ELF", 4)) { what = L"a program"; return 3; }
    if (at(0, "\xCF\xFA\xED\xFE", 4) || at(0, "\xCE\xFA\xED\xFE", 4) || at(0, "\xFE\xED\xFA\xCF", 4) || at(0, "\xFE\xED\xFA\xCE", 4) || at(0, "\xCA\xFE\xBA\xBE", 4)) { what = L"a program"; return 3; } // Mac program or Java class
    if (at(0, "\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1", 8)) { what = L"an installer or Office document"; return 3; } // MSI, old Office
    if (at(0, "#!", 2) || at(0, "@echo off", 9)) { what = L"a script"; return 3; }
    if (at(0, "\x4c\0\0\0\x01\x14\x02\0", 8)) { what = L"a Windows shortcut"; return 3; }
    if (at(0, "Rar!", 4) || at(0, "7z\xBC\xAF\x27\x1C", 6)) { what = L"a packed archive"; return 3; }
    if (at(0, "PK\x03\x04", 4) && ext != L"epub") { what = L"a packed archive"; return 3; }
    bool all0 = true; for (size_t i = 0; i < n; i++) if (h[i]) { all0 = false; break; } if (all0) { what = L"empty data"; return 2; }
    bool id3 = at(0, "ID3", 3), mpa = h[0] == 0xFF && (h[1] & 0xE0) == 0xE0, ftyp = at(4, "ftyp", 4) || at(4, "moov", 4) || at(4, "mdat", 4) || at(4, "wide", 4) || at(4, "free", 4) || at(4, "skip", 4), ebml = at(0, "\x1A\x45\xDF\xA3", 4), riff = at(0, "RIFF", 4), ogg = at(0, "OggS", 4), asf = at(0, "\x30\x26\xB2\x75", 4), flv = at(0, "FLV", 3), ts = h[0] == 0x47 || h[4] == 0x47, mpg = at(0, "\0\0\x01", 3), pdf = at(0, "%PDF", 4);
    bool vid = ftyp || ebml || riff || ogg || asf || flv || ts || mpg;
    bool ok = IsIn(ext, L"mkv|mp4|m4v|mov|avi|webm|wmv|flv|ts|m2ts|mpg|mpeg") ? vid : IsIn(ext, L"mp3|flac|m4a|ogg|opus|wav|aac") ? id3 || mpa || ftyp || riff || ogg || at(0, "fLaC", 4) || ebml || at(0, "ADIF", 4) : ext == L"pdf" ? pdf : ext == L"epub" ? at(0, "PK", 2) : at(0, "\x89PNG", 4) || at(0, "GIF8", 4) || at(0, "\xFF\xD8", 2) || (riff && at(8, "WEBP", 4)); // one picture type saved under another's name is harmless
    if (!ok) { what = L"not a normal ." + ext + L" file"; return 2; } return 1;
}
static std::wstring Leaf(const std::wstring& p) { size_t s = p.find_last_of(L"\\/"); return s == std::wstring::npos ? p : p.substr(s + 1); }
static void Reality(Torrent* t, int lv, const std::wstring& text) {
    if (lv <= t->reality) return; t->reality = lv; t->realityText = text;
    if (lv >= 3 && !t->realityOk && g_set.XBool("fake_guard", true)) { t->userPaused = true; t->dirty = true; CorePushEvent(L"Stopped a suspicious download", t->name + L" \x2014 " + text); }
}
void InsightOnMeta(Torrent* t) { // names only: nothing has been downloaded yet
    int big = -1; for (int i = 0; i < (int)t->files.size(); i++) if (!t->files[i].pad && (big < 0 || t->files[i].len > t->files[big].len)) big = i;
    for (int i = 0; i < (int)t->files.size(); i++) {
        const FileEnt& f = t->files[i]; if (f.pad || f.prio <= 0) continue; std::wstring e = ExtOf(f.path); if (!IsIn(e, RISKY)) continue;
        std::wstring q = Trimmed(f.path), in = ExtOf(q.substr(0, q.size() - e.size() - 1)); (void)big;
        if (IsIn(in, MEDIA)) { Reality(t, 3, Leaf(f.path) + L" is a program with a media name."); return; } // film.mkv.exe
    }
}
void InsightPieceData(Torrent* t, int idx, const std::vector<uint8_t>& d) { // before the hash check: only remember the bytes
    int64_t a = (int64_t)idx * t->pieceLen; for (int i = 0; i < (int)t->files.size(); i++) { const FileEnt& f = t->files[i]; if (f.pad || f.off < a || f.off >= a + (int64_t)d.size()) continue; int64_t n = std::min<int64_t>(std::min<int64_t>(64, f.len), a + (int64_t)d.size() - f.off); if (n < 16 || !IsIn(ExtOf(f.path), MEDIA)) continue; t->heads[i] = bytes((const char*)&d[(size_t)(f.off - a)], (size_t)n); }
}
void InsightPieceOk(Torrent* t, int idx) {
    if (t->heads.empty()) return;
    for (auto it = t->heads.begin(); it != t->heads.end();) {
        const FileEnt& f = t->files[it->first]; if ((int)(f.off / t->pieceLen) != idx) { ++it; continue; }
        std::wstring what; int v = HeadCheck(ExtOf(f.path), (const uint8_t*)it->second.data(), it->second.size(), what);
        if (v == 2 && f.len < 65536) v = 0; // a small odd file is not worth a warning; a program in disguise is, at any size
        if (v >= 2) Reality(t, v, Leaf(f.path) + (v == 3 ? L" is really " : L" looks wrong: ") + what + L"."); else if (v == 1 && t->reality == 0) { t->reality = 1; t->realityText = L"First bytes match the file type."; }
        it = t->heads.erase(it);
    }
}
void InsightBadPiece(Torrent* t, int idx) { for (auto it = t->heads.begin(); it != t->heads.end();) if ((int)(t->files[it->first].off / t->pieceLen) == idx) it = t->heads.erase(it); else ++it; }

// ============================================================== once per second, engine thread, g_cs held
void InsightTick(u64) {
    int utcMin = UtcMinute();
    for (auto t : g_torrents) {
        if (t->removeReq) continue;
        auto v = g_vol.find(t->saveDir);
        if (v != g_vol.end() && t->hasMeta) {
            if (!v->second.present && !t->driveAway && (t->haveCnt > 0 || !t->resumeParts.empty() || !t->parts.empty())) { t->driveAway = true; CorePushEvent(L"Drive missing", t->name + L" \x2014 waiting for " + DriveName(t)); }
            if (v->second.present && t->driveAway) { t->driveAway = false; if (!CoreFilesIntact(t)) t->recheckReq = true; CorePushEvent(L"Drive is back", t->name); }
            if (t->driveAway && t->state == TS_ERROR) { t->error.clear(); t->errCode.clear(); t->state = TS_PAUSED; }
        }
        for (auto p : t->peers) if (p->handshook && !p->dead && p->seed) { t->fullSeenAt = NowMs(); break; }
        if (t->hasMeta && t->state == TS_DOWNLOADING) MapOf(t, false);
        SpeedSample(t); DiaryTick(t, utcMin);
    }
}
void InsightSnap(Torrent* t, TorrentSnap& s) {
    if (t->driveAway) s.waitWhy = L"Waiting for " + DriveName(t) + L" to be connected";
    else if (t->spaceHold && t->state == TS_QUEUED) s.waitWhy = L"Waiting for " + FormatSize(t->spaceNeed) + L" more free space";
    s.reality = t->reality; s.realityText = t->realityText; if (!t->hasMeta) return;
    MapOf(t, false); s.map = t->insMap; s.reach = t->insReach; s.missNobody = t->insNobody;
    if (t->state == TS_DOWNLOADING && t->insReach >= 0 && !CoreIsComplete(t)) {
        if (t->insNobody == 0) s.finishText = L"Can finish: every missing piece is with a peer you are connected to.";
        else { wchar_t b[200]; double r = std::floor(t->insReach * 1000) / 10; swprintf(b, 200, L"Connected peers can take this to %.1f%%. %d %ls with none of them.", r, t->insNobody, t->insNobody == 1 ? L"piece is" : L"pieces are"); s.finishText = b; }
    }
    s.diary = DiaryText(t);
    if (t->state == TS_DOWNLOADING) { SpeedDoctor d; SpeedDoctorOf(t, d); s.speedText = d.text; s.speedCause = d.cause; }
}

// ============================================================== parcels
// need list:  bitti-need:1:<info-hash hex>:<base64 of run lengths, starting with "present">
// parcel:     "BITTIPARCEL1\n" ih[20] u32 numPieces u32 count { u32 index, u32 length, data }   (every piece is hashed on import)
static Torrent* ById(int id) { for (auto t : g_torrents) if (t->id == id && !t->removeReq) return t; return nullptr; }
static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
static std::string B64E(const bytes& d) { std::string o; uint32_t v = 0; int b = 0; for (unsigned char c : d) { v = v << 8 | c; b += 8; while (b >= 6) { b -= 6; o += B64[v >> b & 63]; } } if (b) o += B64[v << (6 - b) & 63]; return o; }
static bool B64D(const std::string& s, bytes& o) { uint32_t v = 0; int b = 0; for (char c : s) { const char* p = strchr(B64, c); if (!p || !c) return false; v = v << 6 | (uint32_t)(p - B64); b += 6; if (b >= 8) { b -= 8; o += (char)(v >> b & 255); } } return true; }
std::string eng::ParcelNeed(int id, std::wstring& err) {
    Lock l; Torrent* t = ById(id); if (!t || !t->hasMeta) { err = L"The file list is not known yet"; return ""; }
    if (t->isPrivate) { err = L"This is a private torrent: its rules do not allow sharing outside its tracker"; return ""; }
    if (CoreIsComplete(t)) { err = L"Nothing is missing"; return ""; }
    bytes r; bool cur = true; uint32_t run = 0; auto put = [&]() { uint32_t v = run; do { uint8_t c = v & 127; v >>= 7; r += (char)(c | (v ? 128 : 0)); } while (v); };
    for (int i = 0; i < t->numPieces; i++) { bool h = t->have[i] || !t->pprio[i]; if (h != cur) { put(); cur = h; run = 0; } run++; } put();
    return "bitti-need:1:" + ToHex(t->ih) + ":" + B64E(r);
}
static bool ParseNeed(const std::string& s, bytes& ih, bytes& runs) {
    size_t a = s.find("bitti-need:1:"); if (a == std::string::npos || s.size() < a + 54 || s[a + 53] != ':' || !FromHex(s.substr(a + 13, 40), ih) || ih.size() != 20) return false;
    size_t b = a + 54, e = b; while (e < s.size() && s[e] && strchr(B64, s[e])) e++; return B64D(s.substr(b, e - b), runs) && !runs.empty();
}
int eng::ParcelExport(const std::string& need, const std::wstring& path, int64_t maxBytes, std::wstring& err) {
    bytes ih, runs; if (!ParseNeed(need, ih, runs)) { err = L"That is not a BITTI need list"; return -1; }
    std::shared_ptr<Storage> st; int np = 0; int64_t pl = 0, total = 0; std::vector<int> give; std::vector<bytes> spec; bool v2 = false; std::vector<int64_t> sz;
    { Lock l; Torrent* t = nullptr; for (auto x : g_torrents) if (x->ih == ih && !x->removeReq) t = x; if (!t || !t->hasMeta) { err = L"This torrent is not in your list"; return -1; }
      if (t->isPrivate) { err = L"This is a private torrent: its rules do not allow sharing outside its tracker"; return -1; }
      np = t->numPieces; pl = t->pieceLen; st = CoreStorage(t); v2 = t->v2; size_t p = 0; bool cur = true; int i = 0;
      while (p < runs.size() && i < np) { uint64_t v = 0; int sh = 0; while (p < runs.size() && sh < 35) { uint8_t c = (uint8_t)runs[p++]; v |= (uint64_t)(c & 127) << sh; sh += 7; if (!(c & 128)) break; } for (uint64_t k = 0; k < v && i < np; k++, i++) if (!cur && t->have[i]) { int64_t s = CorePieceSize(t, i); if (total + s > maxBytes) { i = np; break; } total += s; give.push_back(i); sz.push_back(s); spec.push_back(v2 ? V2HashSpec(t, i) : t->hashes.substr((size_t)i * 20, 20)); } cur = !cur; } }
    if (give.empty()) { err = L"You do not have any of the missing pieces"; return 0; }
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); if (f == INVALID_HANDLE_VALUE) { err = L"Cannot write the parcel file"; return -1; }
    auto W = [&](const void* d, size_t n) { DWORD w = 0; return WriteFile(f, d, (DWORD)n, &w, nullptr) && w == n; };
    bytes h = "BITTIPARCEL1\n"; h += ih; PutU32(h, (uint32_t)np); PutU32(h, (uint32_t)give.size()); bool ok = W(h.data(), h.size()); std::map<int, HANDLE> fh; std::vector<char> buf; int n = 0;
    for (size_t k = 0; k < give.size() && ok; k++) {
        buf.resize((size_t)sz[k]); bool good = StorageIO(*st, fh, (int64_t)give[k] * pl, buf.data(), sz[k], false) && (v2 ? V2Check((const uint8_t*)buf.data(), buf.size(), spec[k]) : Sha1Of(buf.data(), buf.size()) == spec[k]);
        bytes ph; PutU32(ph, good ? (uint32_t)give[k] : 0xFFFFFFFFu); PutU32(ph, good ? (uint32_t)sz[k] : 0); ok = W(ph.data(), ph.size()) && (!good || W(buf.data(), buf.size())); if (good) n++; // damaged on this disk: an empty slot, never bad data
    }
    CloseFiles(fh); CloseHandle(f); if (!ok) { DeleteFileW(path.c_str()); err = L"Writing the parcel failed (is the disk full?)"; return -1; }
    return n;
}
int eng::ParcelImport(const std::wstring& path, int& id, std::wstring& err) {
    id = 0; HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr); if (f == INVALID_HANDLE_VALUE) { err = L"Cannot open the parcel"; return -1; }
    auto Rd = [&](void* d, size_t n) { DWORD r = 0; return ReadFile(f, d, (DWORD)n, &r, nullptr) && r == n; };
    char h[41]; bytes ih; uint32_t np = 0, cnt = 0; if (!Rd(h, 41) || memcmp(h, "BITTIPARCEL1\n", 13)) { CloseHandle(f); err = L"That is not a BITTI parcel"; return -1; } ih.assign(h + 13, 20); np = RdU32(h + 33); cnt = RdU32(h + 37);
    int ok = 0; bool bad = false; std::vector<uint8_t> buf;
    { Lock l; Torrent* t = nullptr; for (auto x : g_torrents) if (x->ih == ih && !x->removeReq) t = x; if (!t || !t->hasMeta || (uint32_t)t->numPieces != np || cnt > np) err = L"Add the matching torrent first, then import the parcel"; else if (t->isPrivate) err = L"This is a private torrent"; else if (t->driveAway) err = L"The download drive is not connected"; else id = t->id; }
    if (!id) { CloseHandle(f); return -1; }
    for (uint32_t k = 0; k < cnt && !bad; k++) {
        char ph[8]; if (!Rd(ph, 8)) { bad = true; break; } uint32_t i = RdU32(ph), n = RdU32(ph + 4); if (i == 0xFFFFFFFFu && n == 0) continue;
        bytes spec; bool v2 = false, want = false; { Lock l; Torrent* t = ById(id); if (!t || i >= np || (int64_t)n != CorePieceSize(t, (int)i)) { bad = true; break; } v2 = t->v2; spec = v2 ? V2HashSpec(t, (int)i) : t->hashes.substr((size_t)i * 20, 20); want = !t->have[i] && !t->writing[i]; }
        buf.resize(n); if (!Rd(buf.data(), n)) { bad = true; break; } if (!want || spec.empty()) continue;
        if (!(v2 ? V2Check(buf.data(), n, spec) : Sha1Of(buf.data(), n) == spec)) { err = L"Some pieces in the parcel were damaged and were left out"; continue; }
        for (int w = 0; w < 600 && DiskQueuedBytes() > (64LL << 20); w++) Sleep(50);
        Lock l; Torrent* t = ById(id); if (!t) { bad = true; break; } if (t->have[i] || t->writing[i] || t->state == TS_CHECKING || t->moving) continue;
        CoreInjectPiece(t, (int)i, std::move(buf), spec); buf = std::vector<uint8_t>(); ok++;
    }
    CloseHandle(f); if (bad) { err = L"The parcel is cut short or damaged"; if (!ok) return -1; } return ok;
}
