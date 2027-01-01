// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// engine_extra.cpp - IP filter (eMule .dat / PeerGuardian .p2p), Local Service Discovery (BEP 14), default public trackers
#include "internal.h"

// ============================================================== IP filter
static std::vector<std::pair<uint32_t, uint32_t>> g_ipRanges; // sorted, merged, guarded by g_cs
int g_ipFilterGen = 0;                                      // bumped on every (re)load so live peers get re-checked

bool IpBlocked(uint32_t ip) {
    const auto& v = g_ipRanges; if (v.empty()) return false;
    size_t lo = 0, hi = v.size();
    while (lo < hi) { size_t mid = (lo + hi) / 2; if (v[mid].second < ip) lo = mid + 1; else hi = mid; }
    return lo < v.size() && v[lo].first <= ip && ip <= v[lo].second;
}

// parse "a.b.c.d" (leading zeros are decimal, as in eMule files); advances p
static bool ParseIp(const char*& p, const char* e, uint32_t& out) {
    uint32_t v = 0;
    for (int k = 0; k < 4; k++) {
        while (p < e && *p == ' ') p++;
        if (p >= e || *p < '0' || *p > '9') return false;
        uint32_t o = 0; int digits = 0; while (p < e && *p >= '0' && *p <= '9' && digits < 4) { o = o * 10 + (*p - '0'); p++; digits++; }
        if (o > 255) return false; v = (v << 8) | o;
        if (k < 3) { while (p < e && *p == ' ') p++; if (p >= e || *p != '.') return false; p++; }
    }
    out = v; return true;
}
static bool ParseRange(const char* p, const char* e, uint32_t& a, uint32_t& b, const char** after) {
    if (!ParseIp(p, e, a)) return false;
    while (p < e && *p == ' ') p++;
    if (p >= e || *p != '-') return false; p++;
    if (!ParseIp(p, e, b)) return false;
    if (after) *after = p;
    return a <= b;
}

static int ParseFilter(const bytes& data, std::vector<std::pair<uint32_t, uint32_t>>& out) {
    out.clear(); size_t pos = 0;
    while (pos < data.size()) {
        size_t nl = data.find('\n', pos); if (nl == bytes::npos) nl = data.size();
        const char* s = data.data() + pos; const char* e = data.data() + nl; pos = nl + 1;
        while (s < e && (*s == ' ' || *s == '\t')) s++;
        while (e > s && (e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t')) e--;
        if (s >= e || *s == '#' || (*s == '/' && s + 1 < e && s[1] == '/')) continue;
        uint32_t a, b; const char* after = nullptr;
        if (ParseRange(s, e, a, b, &after)) {
            // eMule .dat: "start - end , level , description" -> level <= 127 blocks
            const char* c = after; while (c < e && *c == ' ') c++;
            if (c < e && *c == ',') {
                c++; while (c < e && *c == ' ') c++;
                int lvl = 0, nd = 0; while (c < e && *c >= '0' && *c <= '9' && nd < 6) { lvl = lvl * 10 + (*c - '0'); c++; nd++; }
                if (nd && lvl > 127) continue;
            }
            out.push_back({a, b}); continue;
        }
        // PeerGuardian .p2p: "description:start-end" (description may contain ':')
        for (const char* c = e - 1; c > s; c--) {
            if (*c != ':') continue;
            if (ParseRange(c + 1, e, a, b, nullptr)) { out.push_back({a, b}); }
            break;
        }
    }
    std::sort(out.begin(), out.end());
    std::vector<std::pair<uint32_t, uint32_t>> m;
    for (auto& r : out) {
        if (!m.empty() && (uint64_t)r.first <= (uint64_t)m.back().second + 1) m.back().second = std::max(m.back().second, r.second);
        else m.push_back(r);
    }
    out.swap(m);
    return (int)out.size();
}

int eng::LoadIpFilter(const std::wstring& path, std::wstring* err) {
    bytes data; std::vector<std::pair<uint32_t, uint32_t>> v;
    if (path.empty()) { Lock l; g_ipRanges.clear(); g_ipFilterGen++; return 0; }
    if (!ReadWholeFile(path, data)) { if (err) *err = L"Cannot read the IP filter file"; return 0; }
    int n = ParseFilter(data, v);
    if (!n && err) *err = L"No IP ranges found (expected eMule .dat or PeerGuardian .p2p format)";
    Lock l; g_ipRanges.swap(v); g_ipFilterGen++;
    return n;
}
int eng::IpFilterCount() { Lock l; return (int)g_ipRanges.size(); }

// ============================================================== Local Service Discovery (BEP 14)
static SOCKET g_lsd = INVALID_SOCKET;
static std::string g_lsdCookie;
static const char* LSD_GROUP = "239.192.152.143"; static const int LSD_PORT = 6771;

SOCKET LsdSocket() { return g_lsd; }
void LsdOpen() {
    if (g_lsd != INVALID_SOCKET) return;
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); if (s == INVALID_SOCKET) return;
    BOOL yes = TRUE; setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (char*)&yes, sizeof yes);
    sockaddr_in sa = {}; sa.sin_family = AF_INET; sa.sin_port = htons(LSD_PORT); sa.sin_addr.s_addr = INADDR_ANY;
    if (bind(s, (sockaddr*)&sa, sizeof sa) != 0) { closesocket(s); return; }
    ip_mreq mr = {}; inet_pton(AF_INET, LSD_GROUP, &mr.imr_multiaddr); mr.imr_interface.s_addr = INADDR_ANY;
    if (setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, (char*)&mr, sizeof mr) != 0) { closesocket(s); return; }
    int ttl = 1; setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, (char*)&ttl, sizeof ttl);
    u_long nb = 1; ioctlsocket(s, FIONBIO, &nb);
    g_lsd = s;
    if (g_lsdCookie.empty()) g_lsdCookie = ToHex(RandBytes(6));
}
void LsdClose() { if (g_lsd != INVALID_SOCKET) { closesocket(g_lsd); g_lsd = INVALID_SOCKET; } }

void LsdAnnounce(Torrent* t) {
    if (g_lsd == INVALID_SOCKET || !g_port || t->isPrivate) return;
    char msg[512];
    for (int k = 0; k < (t->hyb.size() == 32 ? 2 : 1); k++) {
    snprintf(msg, sizeof msg, "BT-SEARCH * HTTP/1.1\r\nHost: %s:%d\r\nPort: %d\r\nInfohash: %s\r\ncookie: %s\r\n\r\n\r\n",
             LSD_GROUP, LSD_PORT, g_port, ToHex(k ? t->hyb.substr(0, 20) : t->ih).c_str(), g_lsdCookie.c_str());
    sockaddr_in to = {}; to.sin_family = AF_INET; to.sin_port = htons(LSD_PORT); inet_pton(AF_INET, LSD_GROUP, &to.sin_addr);
    sendto(g_lsd, msg, (int)strlen(msg), 0, (sockaddr*)&to, sizeof to);
    }
}

void LsdOnReadable() {
    for (int k = 0; k < 32 && g_lsd != INVALID_SOCKET; k++) {
        char buf[1500]; sockaddr_in from; socklen_t fl = sizeof from;
        int n = recvfrom(g_lsd, buf, sizeof buf - 1, 0, (sockaddr*)&from, &fl);
        if (n <= 0) break; buf[n] = 0;
        std::string m(buf, n);
        if (m.compare(0, 9, "BT-SEARCH") != 0) continue;
        int port = 0; std::string cookie; std::vector<bytes> hashes;
        size_t pos = 0;
        while (pos < m.size()) {
            size_t e = m.find("\r\n", pos); if (e == std::string::npos) e = m.size();
            std::string line = m.substr(pos, e - pos); pos = e + 2;
            size_t c = line.find(':'); if (c == std::string::npos) continue;
            std::string k = line.substr(0, c), v = line.substr(c + 1);
            while (!v.empty() && v[0] == ' ') v.erase(0, 1); while (!v.empty() && v.back() == ' ') v.pop_back();
            for (auto& ch : k) ch = (char)tolower((unsigned char)ch);
            if (k == "port") port = atoi(v.c_str());
            else if (k == "cookie") cookie = v;
            else if (k == "infohash") { bytes ih; if (v.size() == 40 && FromHex(v, ih)) hashes.push_back(ih); }
        }
        if (cookie == g_lsdCookie || port <= 0 || port > 65535) continue; // our own announcement
        Addr a = Addr::From(from); a.port = (uint16_t)port;
        if (IpBlocked(a)) continue;
        for (auto& ih : hashes) {
            Torrent* t = FindTorrentIh(ih);
            if (!t || t->isPrivate || !(t->state == TS_DOWNLOADING || t->state == TS_SEEDING || t->state == TS_METADATA)) continue;
            std::vector<Addr> v(1, a); if (ih != t->ih) AddPeersAlt(t, v, 4); else AddPeersToTorrent(t, v, 4);
            // a fresh local peer is worth trying immediately
            auto it = t->cands.find(a); if (it != t->cands.end() && it->second.fails == 0) it->second.lastTry = 0;
        }
    }
}

// ============================================================== public trackers (built-in + auto-updated list)
// Built-in lists (ngosang/trackerslist, Nov 2026): the "best" set first, then the other stable UDP trackers, then trackers addressed by raw IP (these need no DNS at all,
// so peer discovery still works when name resolution is broken). Refreshed at run time from the same project (cached in <data>/trackers.txt).
static const char* const kBuiltinBest[] = {
    "udp://tracker.opentrackr.org:1337/announce", "udp://open.stealth.si:80/announce", "udp://tracker.torrent.eu.org:451/announce", "udp://open.demonii.com:1337/announce",
    "http://tracker.qu.ax:6969/announce", "udp://tracker.skynetcloud.site:6969/announce", "udp://tracker.ducks.party:1984/announce", "udp://tracker.tryhackx.org:6969/announce",
    "udp://tracker.corpscorp.online:80/announce", "udp://tracker.bittor.pw:1337/announce", "udp://tracker-udp.gbitt.info:80/announce", "udp://tracker.nyaa.vc:6969/announce",
    "udp://tracker.gmi.gd:6969/announce", "udp://explodie.org:6969/announce", "udp://tracker2.dler.org:80/announce", "udp://tracker.dler.org:6969/announce",
    "http://tracker.dler.com:6969/announce", "http://tracker.renfei.net:8080/announce", "udp://tracker.farted.net:6969/announce", "udp://tracker.peerfect.org:6969/announce",
    "udp://exodus.desync.com:6969/announce", "udp://tracker.openbittorrent.com:6969/announce", "https://tracker.tamersunion.org:443/announce", nullptr };
static const char* const kBuiltinIps[] = {
    "udp://93.158.213.92:1337/announce", "udp://151.242.104.187:80/announce", "udp://89.234.156.205:451/announce", "udp://185.121.168.96:1337/announce",
    "udp://43.250.54.126:6969/announce", "udp://138.186.10.167:1337/announce", "udp://135.125.198.235:1984/announce", "udp://23.157.120.14:6969/announce",
    "udp://135.125.236.64:6969/announce", "udp://45.137.199.107:6969/announce", "udp://83.102.180.21:80/announce", "udp://209.141.59.25:6969/announce",
    "udp://109.201.134.183:80/announce", "udp://211.75.210.221:80/announce", "udp://211.75.205.188:6969/announce", "udp://95.217.80.20:6969/announce",
    "udp://65.109.28.33:6969/announce", "udp://192.99.100.68:6969/announce", "udp://51.222.82.36:6969/announce", "udp://34.66.57.33:80/announce", nullptr };
static const char* const kBuiltinRest[] = {
    "udp://zer0day.ch:1337/announce", "udp://tracker.therarbg.to:6969/announce", "udp://tracker.publictracker.xyz:6969/announce", "udp://tracker.opentrackr.com:6969/announce",
    "udp://tracker.ilibr.org:6969/announce", "udp://tracker.auctor.tv:6969/announce", "udp://t.overflow.biz:6969/announce", "udp://mail.segso.net:6969/announce",
    "udp://ipv4announce.sktorrent.eu:6969/announce", "udp://bittorrent-tracker.e-n-c-r-y-p-t.net:1337/announce", "udp://tracker.teambelgium.net:6969/announce",
    "udp://tracker.plx.im:6969/announce", "udp://tracker.playground.ru:6969/announce", "udp://tracker.nexusstream.eu:6969/announce", "udp://tracker.fnix.net:6969/announce",
    "udp://tracker.ddunlimited.net:6969/announce", "udp://tracker.aruku.ovh:8081/announce", "udp://tracker.0x7c0.com:6969/announce", "udp://tracker.004430.xyz:1337/announce",
    "udp://tr4ck3r.duckdns.org:6969/announce", "udp://torrentclub.online:54123/announce", "udp://seedpeer.net:6969/announce", "udp://open.ftorrent.com:443/announce",
    "udp://open.demonoid.ch:6969/announce", "udp://martin-gebhardt.eu:25/announce", "udp://leet-tracker.moe:1337/announce", "udp://evan.im:6969/announce",
    "udp://opentracker.io:6969/announce", "udp://tracker.tiny-vps.com:6969/announce", "udp://tracker.theoks.net:6969/announce", "udp://tracker1.bt.moack.co.kr:80/announce",
    "http://tracker.opentrackr.org:1337/announce", nullptr };
static const char* const kBuiltinMore[] = { // ngosang/trackerslist + XIU2/TrackersListCollection, Dec 2026: every tracker not in the lists above
    "http://1337.abcvg.info:80/announce",
    "http://207.241.226.111:6969/announce",
    "http://207.241.231.226:6969/announce",
    "http://bt1.archive.org:6969/announce",
    "http://bt2.archive.org:6969/announce",
    "http://nyaa.tracker.wf:7777/announce",
    "http://open.tracker.cl:1337/announce",
    "http://opentracker.lain.moscow:6969/announce",
    "http://retracker01-msk-virt.corbina.net:80/announce",
    "http://static.nyap2p.com:8080/announce",
    "http://t.overflow.biz:6969/announce",
    "http://torrentsmd.com:8080/announce",
    "http://tr.highstar.shop:80/announce",
    "http://tr.nyacat.pw:80/announce",
    "http://tracker.23794.top:6969/announce",
    "http://tracker.bittor.pw:1337/announce",
    "http://tracker.dhitechnical.com:6969/announce",
    "http://tracker.dler.org:6969/announce",
    "http://tracker.edkj.club:6969/announce",
    "http://tracker.internetwarriors.net:1337/announce",
    "http://tracker.mywaifu.best:6969/announce",
    "http://tracker.okade.pro:1337/announce",
    "http://tracker.zhuqiy.dgj055.icu:80/announce",
    "http://tracker1.itzmx.com:8080/announce",
    "http://tracker2.dler.org:80/announce",
    "http://www.wareztorrent.com:80/announce",
    "https://004430.xyz:443/announce",
    "https://1.tracker.eu.org:443/announce",
    "https://1337.abcvg.info:443/announce",
    "https://ht.therarbg.to:443/announce",
    "https://open.ftorrent.com:443/announce",
    "https://t.213891.xyz:443/announce",
    "https://t1.hloli.org:443/announce",
    "https://tr.abiir.top:443/announce",
    "https://tr.abir.ga:443/announce",
    "https://tr.burnabyhighstar.com:443/announce",
    "https://tr.nyacat.pw:443/announce",
    "https://track3r.site:443/announce",
    "https://tracker.7471.top:443/announce",
    "https://tracker.aburaya.live:443/announce",
    "https://tracker.augrains.com:443/announce",
    "https://tracker.foreverpirates.co:443/announce",
    "https://tracker.gcrenwp.top:443/announce",
    "https://tracker.jdx3.org:443/announce",
    "https://tracker.kuroy.me:443/announce",
    "https://tracker.pmman.tech:443/announce",
    "https://tracker.qingwapt.org:443/announce",
    "https://tracker.vectahosting.eu:443/announce",
    "https://tracker.yume-hatsuyuki.moe:443/announce",
    "https://tracker.zhuqiy.com:443/announce",
    "https://tracker1.520.jp:443/announce",
    "udp://52.58.128.163:6969/announce",
    "udp://93.158.213.92:6969/announce",
    "udp://[2a03:7220:8083:cd00::1]:451/announce",
    "udp://[2a04:ac00:1:3dd8::1:2710]:2710/announce",
    "udp://admin.52ywp.com:6969/announce",
    "udp://announce.augrains.com:6969/announce",
    "udp://archive.torrentonline.cc:42069/announce",
    "udp://discover.curiousfacts.blog:6969/announce",
    "udp://edgev.duckdns.org:6969/announce",
    "udp://hidden.torrentonline.cc:42069/announce",
    "udp://kolankoalastree.newtrackon.co.nz:1337/announce",
    "udp://ns575949.ip-51-222-82.net:6969/announce",
    "udp://open.tracker.cl:1337/announce",
    "udp://open.tracker.ink:6969/announce",
    "udp://opentor.org:2710/announce",
    "udp://opentracker.lain.moscow:6969/announce",
    "udp://opentracker2.lain.moscow:6969/announce",
    "udp://p4p.arenabg.com:1337/announce",
    "udp://retracker.hotplug.ru:2710/announce",
    "udp://retracker01-msk-virt.corbina.net:80/announce",
    "udp://stairs.lat:6969/announce",
    "udp://su-data.com:6969/announce",
    "udp://t1.itrus.su:1212/announce",
    "udp://t1.torrentstream.org:2710/announce",
    "udp://t2.itrus.su:1212/announce",
    "udp://torrent.tracker.durukanbal.com:6969/announce",
    "udp://tr3.ysagin.top:2715/announce",
    "udp://tracker.23794.top:6969/announce",
    "udp://tracker.bunk.im:6969/announce",
    "udp://tracker.cn.nyaa.net:6969/announce",
    "udp://tracker.cyberia.is:6969/announce",
    "udp://tracker.dler.com:6969/announce",
    "udp://tracker.edkj.club:6969/announce",
    "udp://tracker.evergarden.uk:1914/announce",
    "udp://tracker.fastpeer.top:6969/announce",
    "udp://tracker.filemail.com:6969/announce",
    "udp://tracker.flatuslifir.is:6969/announce",
    "udp://tracker.iperson.xyz:6969/announce",
    "udp://tracker.ixuexi.click:6969/announce",
    "udp://tracker.nyaa.net:6969/announce",
    "udp://tracker.okade.pro:1337/announce",
    "udp://tracker.openface.co:6969/announce",
    "udp://tracker.qu.ax:6969/announce",
    "udp://tracker.skyts.net:6969/announce",
    "udp://tracker.startwork.cv:1337/announce",
    "udp://tracker.t-rb.org:6969/announce",
    "udp://tracker.torrents.observer:80/announce",
    "udp://tracker.transfur.org:6969/announce",
    "udp://tracker.wildkat.net:6969/announce",
    "udp://tracker.willy.pro:6969/announce",
    "udp://tracker1.itzmx.com:8080/announce",
    "udp://tracker2.itzmx.com:6961/announce",
    "udp://tracker3.itzmx.com:6961/announce",
    "udp://tracker4.itzmx.com:2710/announce",
    "udp://whybother.torrentonline.cc:42069/announce",
    nullptr };
#include "trackers_builtin.inc"
static std::vector<std::string> g_pubTrackers, g_extraTrackers; // guarded by g_cs
static TrackerListInfo g_listInfo;                              // guarded by g_cs
// Per-scheme quotas are kept as a mechanism but are unlimited.
static const size_t MAX_PUBLIC_TRACKERS = SIZE_MAX, QUOTA_UDP = SIZE_MAX, QUOTA_HTTP = SIZE_MAX, QUOTA_HTTPS = SIZE_MAX; // no cap: pacing comes from the announce rate and the health table

static std::string TrackerHost(const std::string& u) {
    size_t a = u.find("://"); if (a == std::string::npos) return u; a += 3;
    size_t b = u.find_first_of("/", a); std::string h = u.substr(a, b == std::string::npos ? std::string::npos : b - a); // host:port - the port is part of the identity (one host may run several trackers)
    for (auto& c : h) c = (char)tolower((unsigned char)c);
    std::string sch = u.substr(0, a); if (sch.compare(0, 4, "http") == 0) h = "h:" + h; // udp://x:p and http://x:p are different services; keep both
    return h;
}
// merge lists in order, one tracker per host:port, at most MAX_PUBLIC_TRACKERS (and the per-scheme quotas)
static std::vector<std::string> MergeTrackers(const std::vector<std::vector<std::string>>& lists) {
    std::vector<std::string> out; std::set<std::string> hosts, bare; size_t nUdp = 0, nHttp = 0, nHttps = 0;
    for (auto& l : lists) for (auto& u : l) {
        if (out.size() >= MAX_PUBLIC_TRACKERS) return out;
        std::string h = TrackerHost(u); if (h.empty() || hosts.count(h)) continue;
        // the same machine over http and udp on the same port is still one tracker for our purposes
        std::string hb = h.compare(0, 2, "h:") == 0 ? h.substr(2) : h; if (bare.count(hb)) continue;
        size_t* q = u.compare(0, 8, "https://") == 0 ? &nHttps : u.compare(0, 7, "http://") == 0 ? &nHttp : &nUdp;
        size_t cap = q == &nHttps ? QUOTA_HTTPS : q == &nHttp ? QUOTA_HTTP : QUOTA_UDP; if (*q >= cap) continue;
        (*q)++; hosts.insert(h); bare.insert(hb); out.push_back(u);
    }
    return out;
}
static std::vector<std::string> ParseTrackerList(const bytes& body) {
    std::vector<std::string> v; size_t pos = 0;
    while (pos < body.size() && v.size() < 20000) {
        size_t e = body.find('\n', pos); if (e == bytes::npos) e = body.size();
        std::string l = body.substr(pos, e - pos); pos = e + 1;
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ' || l.back() == '\t')) l.pop_back();
        while (!l.empty() && (l[0] == ' ' || l[0] == '\t')) l.erase(0, 1);
        if ((l.compare(0, 6, "udp://") == 0 || l.compare(0, 7, "http://") == 0 || l.compare(0, 8, "https://") == 0) && l.size() < 300 && l.find(' ') == std::string::npos) v.push_back(l);
    }
    return v;
}
static std::vector<std::string> ArrToVec(const char* const* a) { std::vector<std::string> v; for (int i = 0; a[i]; i++) v.push_back(a[i]); return v; }
static std::vector<std::string> BuiltinMerged() { return MergeTrackers({ ArrToVec(kBuiltinBest), ArrToVec(kBuiltinIps), ArrToVec(kBuiltinLive), ArrToVec(kBuiltinRest), ArrToVec(kBuiltinMore), ArrToVec(kBuiltinTail) }); }
// long-tail tracker: only in the unverified list and never answered yet
static std::set<std::string> g_liveSet; // answered in the last daily check of the BITTI repository (g_cs)
bool TrackerIsTail(const std::string& u) { if (g_liveSet.count(u)) return false; static const std::set<std::string> s = [] { std::set<std::string> r; for (int i = 0; kBuiltinTail[i]; i++) r.insert(kBuiltinTail[i]); return r; }(); return s.count(u) != 0; }
std::vector<std::string> PublicTrackers() {
    if (g_pubTrackers.empty()) g_pubTrackers = BuiltinMerged();
    return g_pubTrackers;
}
// user-defined extra trackers (setting "extraTrackers", one URL per line): added to every non-private torrent like the public list. Called with g_cs held.
std::vector<std::string> ExtraTrackers() { return g_extraTrackers; }
void SetExtraTrackersText(const std::string& text) {
    std::vector<std::string> v; std::set<std::string> seen; size_t pos = 0;
    while (pos <= text.size() && v.size() < 64) {
        size_t e = text.find_first_of("\r\n,", pos); if (e == std::string::npos) e = text.size();
        std::string l = text.substr(pos, e - pos); pos = e + 1;
        while (!l.empty() && isspace((unsigned char)l.back())) l.pop_back(); while (!l.empty() && isspace((unsigned char)l[0])) l.erase(0, 1);
        if (l.size() < 9 || l.size() > 300 || l.find_first_of(" \t") != std::string::npos) continue;
        if (!(l.compare(0, 6, "udp://") == 0 || l.compare(0, 7, "http://") == 0 || l.compare(0, 8, "https://") == 0)) continue;
        if (seen.insert(l).second) v.push_back(l);
    }
    g_extraTrackers.swap(v);
}
// exposed for the unit tests
std::vector<std::string> ParseTrackerListForTest(const bytes& body) { return ParseTrackerList(body); }
std::vector<std::string> MergeTrackersForTest(const std::vector<std::vector<std::string>>& l) { return MergeTrackers(l); }

// ---- tracker health table (WP3): one row per scheme+host:port, shared by every torrent. Own tiny spin lock (worker threads report here without g_cs).
static std::atomic_flag g_hl = ATOMIC_FLAG_INIT;
struct HLock { HLock() { while (g_hl.test_and_set(std::memory_order_acquire)) Sleep(0); } ~HLock() { g_hl.clear(std::memory_order_release); } };
struct HRow { std::string url; int fails = 0; double ms = 0; u64 skipUntil = 0; int64_t lastOk = 0; bool seenOk = false; };
static std::map<std::string, HRow> g_health;
static std::string HealthKey(const std::string& u) {
    size_t a = u.find("://"); if (a == std::string::npos) return u; size_t b = u.find('/', a + 3);
    std::string k = u.substr(0, b == std::string::npos ? std::string::npos : b); for (auto& c : k) c = (char)tolower((unsigned char)c); return k;
}
void TrackerHealthNote(const std::string& url, bool ok, int ms) {
    HLock l; std::string k = HealthKey(url); auto it = g_health.find(k);
    if (it == g_health.end()) { if (g_health.size() >= 20000) return; it = g_health.emplace(k, HRow()).first; it->second.url = url; }
    HRow& r = it->second;
    if (ok) { r.fails = 0; r.skipUntil = 0; r.seenOk = true; r.lastOk = UnixNow(); if (ms > 0) r.ms = r.ms > 0 ? r.ms * 0.7 + ms * 0.3 : ms; }
    else { r.fails++; int lim = r.seenOk ? 5 : 3; if (r.fails >= lim) r.skipUntil = NowMs() + (r.seenOk ? 600000ull : std::min<u64>(6ull * 3600000, 600000ull << std::min(r.fails - lim, 6))); } // 5 consecutive failures (across all torrents): skip this host for 10 minutes, then one probe
}
bool TrackerHealthSkip(const std::string& url) { HLock l; auto it = g_health.find(HealthKey(url)); return it != g_health.end() && it->second.skipUntil > NowMs(); }
// 0 (skipped / failing) .. 1 (answers quickly); unknown trackers 0.9. The announce scheduler starts the healthiest first.
double TrackerHealthScore(const std::string& url) {
    HLock l; auto it = g_health.find(HealthKey(url)); if (it == g_health.end()) return 0.9;
    const HRow& r = it->second; if (r.skipUntil > NowMs()) return 0.0;
    double v = r.fails ? 0.5 / (1 + r.fails) : 1.0; if (r.ms > 0) v *= 1.0 / (1.0 + r.ms / 4000.0); return v;
}
void TrackerHealthReset() { HLock l; for (auto& kv : g_health) { kv.second.fails = 0; kv.second.skipUntil = 0; } } // network changed: yesterday's failures say nothing about this network
void eng::GetTrackerHealth(std::vector<TrackerHealthRow>& out, int maxRows) {
    out.clear(); HLock l; u64 now = NowMs();
    for (auto& kv : g_health) { TrackerHealthRow r; r.url = kv.second.url; r.fails = kv.second.fails; r.ms = kv.second.ms; r.skipped = kv.second.skipUntil > now; r.lastOk = kv.second.lastOk; out.push_back(r); }
    std::sort(out.begin(), out.end(), [](const TrackerHealthRow& a, const TrackerHealthRow& b) { if (a.skipped != b.skipped) return a.skipped > b.skipped; return a.fails > b.fails; });
    if (maxRows > 0 && (int)out.size() > maxRows) out.resize(maxRows);
}
// true for an address inside this PC or home network, or anything that is not plainly a public host name or public IP
bool UrlIsLocal(const std::string& url) {
    size_t a = url.find("://"); if (a == std::string::npos) return true; a += 3; std::string h = url.substr(a, url.find_first_of("/?#\\", a) - a);
    size_t at = h.rfind('@'); if (at != std::string::npos) h.erase(0, at + 1);
    if (!h.empty() && h[0] == '[') { in6_addr v6; size_t e = h.find(']'); return e == std::string::npos || inet_pton(AF_INET6, h.substr(1, e - 1).c_str(), &v6) != 1 || (((const uint8_t*)&v6)[0] & 0xE0) != 0x20; }
    h = h.substr(0, h.find(':')); while (!h.empty() && h.back() == '.') h.pop_back(); for (auto& c : h) c = (char)tolower((unsigned char)c);
    size_t dot = h.rfind('.'); if (dot == std::string::npos) return true; std::string last = h.substr(dot + 1);
    for (const char* s : { "localhost", "local", "lan", "home", "internal", "intranet", "arpa", "localdomain" }) if (last == s) return true;
    if (!last.empty() && last.find_first_not_of("0123456789abcdefx") == std::string::npos && isdigit((unsigned char)last[0])) { // ends in a number: an IPv4 address in some spelling; only the normal one is accepted
        in_addr v4; if (inet_pton(AF_INET, h.c_str(), &v4) != 1) return true; uint32_t ip = ntohl(v4.s_addr); uint8_t x = ip >> 24, y = (ip >> 16) & 255;
        return x == 0 || x == 10 || x == 127 || x >= 224 || (x == 172 && (y & 0xF0) == 16) || (x == 192 && y == 168) || (x == 169 && y == 254) || (x == 100 && (y & 0xC0) == 64);
    }
    return false;
}
bool UrlHostIsV6Literal(const std::string& url) { size_t a = url.find("://"); return a != std::string::npos && a + 3 < url.size() && url[a + 3] == '['; }
// an IPv6 default route whose source address is a global unicast one (2000::/3); asks the kernel only (connect() on UDP sends nothing). Cached 5 s.
bool HaveGlobalV6() {
    static std::atomic<u64> at{0}; static std::atomic<bool> last{false}; u64 now = NowMs(); if (at && now - at < 5000) return last; bool v = false; // any thread: trackers, DNS and the DHT ask
    if (getenv("BITTI_TEST_V6")) return true; // test hook: pretend a global IPv6 address exists (loopback ::1 tests)
    SOCKET t = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP); if (t == INVALID_SOCKET) return false;
    sockaddr_in6 g = {}; g.sin6_family = AF_INET6; g.sin6_port = htons(53); inet_pton(AF_INET6, "2001:4860:4860::8888", &g.sin6_addr);
    if (connect(t, (sockaddr*)&g, sizeof g) == 0) { sockaddr_in6 me = {}; socklen_t ml = sizeof me; if (getsockname(t, (sockaddr*)&me, &ml) == 0) v = (((const uint8_t*)&me.sin6_addr)[0] & 0xE0) == 0x20; }
    closesocket(t); last = v; at = now; return v;
}

void ApplyPublicTrackersAll(); // engine_core.cpp
static std::atomic<bool> g_trkRefreshNow{false}, g_trkForce{false};
void TrackerListRefreshSoon() { g_trkRefreshNow = true; }
void eng::RefreshTrackerList() { g_trkRefreshNow = true; g_trkForce = true; }
void eng::GetTrackerListInfo(TrackerListInfo& out) {
    Lock l; out = g_listInfo; std::vector<std::string> v = PublicTrackers(); out.count = (int)v.size(); out.udp = out.http = out.https = out.healthy = out.skipped = 0;
    HLock hl; u64 now = NowMs(); out.known = (int)g_health.size();
    for (auto& u : v) {
        if (u.compare(0, 8, "https://") == 0) out.https++; else if (u.compare(0, 7, "http://") == 0) out.http++; else out.udp++;
        auto it = g_health.find(HealthKey(u)); if (it == g_health.end()) continue;
        if (it->second.skipUntil > now) out.skipped++; else if (it->second.seenOk && it->second.fails == 0) out.healthy++;
    }
}
bool OfflineMode() { Lock l; return g_set.XBool("offline", false); } // BITTI's own requests (update check, tracker lists, public DNS); torrents are not affected
static DWORD WINAPI TrackerListThread(LPVOID) {
    std::wstring cache = g_dataDir + L"\\trackers.txt";
    std::vector<std::string> builtin = BuiltinMerged();
    { bytes c; if (ReadWholeFile(cache, c)) { auto v = ParseTrackerList(c); if (!v.empty()) { Lock l; g_pubTrackers = MergeTrackers({v, builtin}); ApplyPublicTrackersAll(); } } }
    int failStreak = 0;
    for (;;) {
        while (OfflineMode() && g_running) Sleep(500); // offline mode: the lists built into BITTI stay in use
        if (!g_running) break;
        // group: 0 best, 1 best-by-IP, 2 all UDP, 3 other projects' "best" lists, 4 all HTTP, 5 all HTTPS, 6 all by IP; the jsDelivr mirror is only used when the raw file failed.
        struct Src { std::string name, url, mirror; int group; };
        std::vector<Src> srcs;
        static const std::string G = "https://raw.githubusercontent.com/ngosang/trackerslist/master/", M = "https://cdn.jsdelivr.net/gh/ngosang/trackerslist@master/";
        if (const char* o = getenv("BITTI_TRACKERLIST")) srcs.push_back({ "test override", o, "", 0 }); // test override
        else {
            srcs.push_back({ "BITTI daily check", "https://raw.githubusercontent.com/nanumanojbhat/BITTI/data/trackers.txt", "https://cdn.jsdelivr.net/gh/nanumanojbhat/BITTI@data/trackers.txt", 7 }); // every tracker in it answered today
            srcs.push_back({ "ngosang best", G + "trackers_best.txt", M + "trackers_best.txt", 0 });
            srcs.push_back({ "ngosang best ip", G + "trackers_best_ip.txt", M + "trackers_best_ip.txt", 1 });
            srcs.push_back({ "ngosang all http", G + "trackers_all_http.txt", M + "trackers_all_http.txt", 4 });
            srcs.push_back({ "ngosang all https", G + "trackers_all_https.txt", M + "trackers_all_https.txt", 5 });
            srcs.push_back({ "ngosang all udp", G + "trackers_all_udp.txt", M + "trackers_all_udp.txt", 2 });
            srcs.push_back({ "ngosang all ip", G + "trackers_all_ip.txt", M + "trackers_all_ip.txt", 6 });
            srcs.push_back({ "XIU2 best", "https://raw.githubusercontent.com/XIU2/TrackersListCollection/master/best.txt", "", 3 }); // third-party list, plain text (checked reachable, content untrusted: scheme whitelist + size cap above)
            srcs.push_back({ "cf.trackerslist best", "https://cf.trackerslist.com/best.txt", "", 3 });
            srcs.push_back({ "newtrackon stable", "https://newtrackon.com/api/stable", "", 3 });
        }
        std::vector<std::string> grp[8]; int okSrc = 0; std::vector<TrackerListSource> info;
        for (auto& sr : srcs) {
            if (!g_running) break;
            u64 t0 = NowMs(); bytes body; std::wstring err; bool ok = HttpFetch(sr.url, body, err, 1 << 20);
            if (!ok && !sr.mirror.empty() && g_running) { body.clear(); ok = HttpFetch(sr.mirror, body, err, 1 << 20); }
            TrackerListSource si; si.name = sr.name; si.ms = (int)(NowMs() - t0); si.at = UnixNow();
            if (ok) { auto v = ParseTrackerList(body); si.count = (int)v.size(); si.ok = !v.empty(); if (!v.empty()) { grp[sr.group].insert(grp[sr.group].end(), v.begin(), v.end()); okSrc++; } }
            info.push_back(si);
        }
        if (okSrc > 0) {
            failStreak = 0;
            std::vector<std::string> best = ArrToVec(kBuiltinBest), ips = ArrToVec(kBuiltinIps), rest = ArrToVec(kBuiltinRest);
            std::vector<std::string> live = grp[7]; if (grp[7].size() > 120) grp[7].resize(120); // the best answered ones go first, the rest only lose their "unproven" mark
            std::vector<std::string> fetched = MergeTrackers({ grp[7], grp[0], grp[3], grp[1], grp[4], grp[5], grp[6], grp[2] });
            std::string txt; for (auto& u : fetched) txt += u + "\n";
            WriteWholeFileAtomic(cache, txt);
            Lock l; if (!live.empty()) g_liveSet = std::set<std::string>(live.begin(), live.end()); g_pubTrackers = MergeTrackers({ grp[7], grp[0], best, grp[3], grp[1], ips, grp[4], grp[5], grp[6], grp[2], ArrToVec(kBuiltinLive), rest, ArrToVec(kBuiltinMore), ArrToVec(kBuiltinTail) }); g_listInfo.sources = info; g_listInfo.updatedAt = UnixNow(); ApplyPublicTrackersAll();
        } else { failStreak++; Lock l; g_listInfo.sources = info; }
        // success: refresh every 12 h; failure: 1, 2, 4 ... up to 30 minutes (the network may simply not be up yet)
        int waitS = okSrc > 0 ? 12 * 3600 : std::min(30 * 60, 60 << std::min(failStreak - 1, 5));
        g_trkRefreshNow = false; bool force = false; g_trkForce = false;
        for (int k = 0; k < waitS * 2 && g_running; k++) { if (g_trkForce) { force = true; break; } if (g_trkRefreshNow && (okSrc == 0 || k > 60)) break; Sleep(500); }
        (void)force;
        if (!g_running) break;
    }
    return 0;
}
void StartTrackerListUpdater() { HANDLE h = CreateThread(nullptr, 256 * 1024, TrackerListThread, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr); if (h) CloseHandle(h); }

// ============================================================== diagnostics + tuning helpers
DiagCounters g_diag;
int TuneInt(const char* key, int def, int lo, int hi) { int v = g_set.XInt(key, def); return v < lo ? lo : v > hi ? hi : v; }
#ifndef BITTI_ANDROID
void DnsStats(DnsStatsT& s) { s = DnsStatsT(); }
void DnsFlushNegative() {}
void DnsSetFallback(bool) {} // Windows: see NetLookup (engine_priv.cpp)
#endif
// A string that changes whenever the address the phone uses to reach the internet changes (Wi-Fi <-> mobile data, new DHCP lease, VPN up/down).
// Connecting a UDP socket sends nothing; it only asks the kernel which source address the default route would use (no netlink / permissions needed).
std::string LocalRouteSig() {
    std::string sig; char b[64];
    { SOCKET t = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); if (t != INVALID_SOCKET) { sockaddr_in g = {}; g.sin_family = AF_INET; g.sin_port = htons(53); inet_pton(AF_INET, "8.8.8.8", &g.sin_addr);
        if (connect(t, (sockaddr*)&g, sizeof g) == 0) { sockaddr_in me = {}; socklen_t ml = sizeof me; if (getsockname(t, (sockaddr*)&me, &ml) == 0) { inet_ntop(AF_INET, &me.sin_addr, b, sizeof b); sig += b; } } closesocket(t); } }
    sig += "|";
    { SOCKET t = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP); if (t != INVALID_SOCKET) { sockaddr_in6 g = {}; g.sin6_family = AF_INET6; g.sin6_port = htons(53); inet_pton(AF_INET6, "2001:4860:4860::8888", &g.sin6_addr);
        if (connect(t, (sockaddr*)&g, sizeof g) == 0) { sockaddr_in6 me = {}; socklen_t ml = sizeof me; if (getsockname(t, (sockaddr*)&me, &ml) == 0) { inet_ntop(AF_INET6, &me.sin6_addr, b, sizeof b); sig += b; } } closesocket(t); } }
    return sig;
}

// ============================================================== reliability: errors, strikes, schedule, watchdog, "why no peers", diagnostics
static bool g_netUp = true; static u64 g_netUpAt = 0;
bool NetworkUp() { return g_netUp; }

// Windows error codes (and, on the Android daemon, raw errno values passed through the shim) -> stable machine-readable code
const char* ClassifyIoError(DWORD e) {
    if (e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL) return "disk_full";
#ifdef _WIN32
    if (e == 5 || e == 19 || e == 1314) return "permission_denied";   // access denied, write protected, privilege not held
    if (e == 2 || e == 3 || e == 15) return "file_missing";           // file / path / drive not found
#else
    if (e == 122) return "disk_full";                                   // EDQUOT
    if (e == 13 || e == 1 || e == 30) return "permission_denied";     // EACCES, EPERM, EROFS
    if (e == 2 || e == 20) return "file_missing";                       // ENOENT, ENOTDIR
#endif
    return "disk_io";
}
// Stops the torrent in the error state (nothing retries until the user resumes it) and records code + text for the status JSON.
void SetTorrentError(Torrent* t, const char* code, const std::wstring& msg) {
    bool same = t->state == TS_ERROR && t->errCode == code;
    t->error = msg; t->errCode = code; t->state = TS_ERROR; t->dirty = true;
    if (!same) { CorePushEvent(L"Torrent stopped", t->name + L": " + msg); fprintf(stderr, "[error] torrent %d stopped: %s\n", t->id, code); }
}

// Hash failure bookkeeping: every contributor of the bad piece gets a strike (per connection on Peer::badStrikes, per address on Torrent::badStrikes).
void NoteHashFailure(Torrent* t, int piece, const std::set<uint32_t>& contributors) {
    t->hashFailTotal++; t->pieceFails[piece]++;
    for (uint32_t ip : contributors) { int& s = t->badStrikes[ip]; if (contributors.size() == 1) s += 2; else s += 1; } // the sole source of a bad piece is much more likely the culprit
    if (t->badStrikes.size() > 5000) t->badStrikes.erase(t->badStrikes.begin());
}
int PeerBadStrikes(const Torrent* t, const Addr& a) { auto it = t->badStrikes.find(a.ip); return it == t->badStrikes.end() ? 0 : it->second; }

// bandwidth schedule: only ever lowers the limit
int BwSchedApply(bool download, int cur) {
    if (!g_set.bwSchedEnabled) return cur;
    int lim = download ? g_set.bwSchedDl : g_set.bwSchedUl; if (lim <= 0) return cur;
    static u64 lastSec = 0; static bool active = false; u64 sec = NowMs() / 1000;
    if (sec != lastSec) {
        lastSec = sec; SYSTEMTIME st; GetLocalTime(&st); int m = st.wHour * 60 + st.wMinute, a = g_set.bwSchedFrom, b = g_set.bwSchedTo;
        bool day = (g_set.bwSchedDays & (1 << st.wDayOfWeek)) != 0;
        active = day && (a == b || (a < b ? (m >= a && m < b) : (m >= a || m < b)));
    }
    if (!active) return cur;
    return cur > 0 ? std::min(cur, lim) : lim;
}
bool SeedTimeExceeded(const Torrent* t) { return g_set.seedTimeLimitMin > 0 && t->seedSecs >= (int64_t)g_set.seedTimeLimitMin * 60; }

// "no peers" diagnosis from data the engine already has
std::string NoPeersReason(Torrent* t, std::wstring* text) {
    auto R = [&](const char* code, const wchar_t* msg) { if (text) *text = msg; return std::string(code); };
    if (t->removeReq || !(t->state == TS_DOWNLOADING || t->state == TS_METADATA)) return std::string();
    int live = 0, conn = 0; for (auto p : t->peers) { if (p->dead) continue; if (p->handshook) live++; else conn++; }
    if (live > 0) return std::string();
    if (!g_netUp || NetBlocked()) return R("no_network", L"No network connection (or the bound adapter / kill switch blocks traffic)");
    int trTotal = 0, trWork = 0, trFail = 0, trZero = 0; for (auto& tr : t->trackers) { trTotal++; if (tr.working) { trWork++; if (tr.seeds == 0 && tr.leechers == 0) trZero++; } else if (tr.fails > 0) trFail++; }
    DhtStatsT ds; DhtStats(ds); bool dhtUsable = g_set.dht && !t->isPrivate; u64 now = NowMs();
    if (!t->hasMeta) { if (t->cands.empty() && trWork == 0 && (!dhtUsable || ds.nodes == 0)) return R("metadata_pending", L"Waiting for metadata: no peer or tracker has answered yet"); return R("metadata_pending", L"Waiting for metadata from peers"); }
    if (!t->cands.empty()) {
        bool allFailed = t->connTry >= 5 && t->connOk == 0; int tried = 0; for (auto& kv : t->cands) if (kv.second.lastTry) tried++;
        if (allFailed || (tried >= 5 && tried == (int)t->cands.size() && t->connOk == 0)) return R("all_peers_failed_connect", L"Peers are known but none accepted a connection (firewall, NAT or blocked ports)");
        if (conn > 0) return std::string(); // connecting right now
        return R("all_peers_failed_connect", L"Peers are known but not connected yet; retrying");
    }
    if (trTotal > 0 && trWork == 0 && trFail > 0 && (!dhtUsable || ds.nodes == 0)) return R("trackers_unreachable", L"No tracker answered (they are down, blocked or the network is filtered)");
    if (dhtUsable && ds.nodes == 0 && trWork == 0) return R("dht_empty", L"The DHT has no nodes yet and no tracker answered");
    bool old = t->activeSince && now - t->activeSince > 600000;
    if (old && (trZero > 0 || (trWork > 0 && trZero == trWork)) && t->connOk == 0) return R("dead_torrent_suspected", L"Trackers report no seeds or peers and nothing was found for 10 minutes: the torrent may be dead");
    if (trWork > 0) return R("trackers_ok_no_peers", L"Trackers answered but know no peers for this torrent");
    if (trTotal == 0 && !dhtUsable) return R("no_sources", L"No tracker and the DHT is not available for this torrent");
    if (old) return R("dead_torrent_suspected", L"No peers found for 10 minutes from any source: the torrent may be dead");
    return R("trackers_ok_no_peers", L"Still looking for peers (trackers / DHT have not returned any yet)");
}

void ReliabilityOnComplete(Torrent* t) {
    if (g_set.moveOnComplete && !g_set.moveOnCompleteDir.empty()) t->movedOnComplete = true; // pending: carried out by ReliabilityTick as soon as the torrent is idle
}

void ReliabilityTick(u64 now) {
    if (now - g_netUpAt > 5000) { g_netUpAt = now; g_netUp = LocalRouteSig() != "|"; }
    for (auto t : g_torrents) {
        if (t->removeReq) continue;
        // seed time
        if (t->state == TS_SEEDING) { if (t->lastSeedTick) t->seedSecs += (int64_t)std::min<u64>(5000, now - t->lastSeedTick) / 1000; t->lastSeedTick = now; } else t->lastSeedTick = 0;
        // move on complete
        if (t->movedOnComplete) {
            if (!g_set.moveOnComplete || g_set.moveOnCompleteDir.empty() || t->vaulted) t->movedOnComplete = false; // switched off meanwhile / the vault decides where the data goes
            else if (CoreIsComplete(t) && !t->moving && !t->checkThread && t->state != TS_CHECKING && t->diskPending == 0) { t->movedOnComplete = false; if (eng::MoveStorage(t->id, g_set.moveOnCompleteDir)) CorePushEvent(L"Moving finished download", t->name + L" \x2192 " + g_set.moveOnCompleteDir); }
        }
        // stall watchdog
        bool act = g_set.stallWatchdog && g_netUp && (t->state == TS_DOWNLOADING || t->state == TS_METADATA) && !t->moving && !CoreIsComplete(t);
        if (!act) { t->wdSince = 0; t->wdStep = 0; t->wdNext = 0; t->lastDownloaded = t->downloaded; continue; }
        bool moving = t->dl.rate > 0 || t->downloaded != t->lastDownloaded; t->lastDownloaded = t->downloaded;
        for (auto& w : t->webSeeds) if (w.dl.rate > 0) moving = true;
        if (moving) { t->wdSince = 0; t->wdStep = 0; t->wdNext = 0; continue; }
        if (!t->wdSince) t->wdSince = now;
        if (now - t->wdSince < 60000 || now < t->wdNext) continue;
        // one recovery round: force a re-announce of every tracker, restart DHT / LSD lookups, retry failed candidates, drop connections that deliver nothing
        for (auto& tr : t->trackers) if (!tr.busy) { tr.force = true; tr.next = 0; }
        CoreFindMore(t, true);
        int dropped = 0;
        if (t->state == TS_DOWNLOADING) for (auto p : t->peers) if (!p->dead && p->handshook && p->dl.rate <= 0 && now - std::max(p->lastPiece, p->connectedAt) > 60000) { CoreKillPeer(p, false); dropped++; }
        t->wdCount++; t->wdStep++; t->wdNext = now + std::min<u64>(960000, 60000ULL << std::min(t->wdStep, 4)); // 2, 4, 8, 16, 16 ... minutes between rounds: never a tight loop
        fprintf(stderr, "[watchdog] torrent %d stalled %llus: re-announce + DHT + %d stalled link(s) dropped (round %d, next in %llus)\n", t->id, (unsigned long long)((now - t->wdSince) / 1000), dropped, t->wdCount, (unsigned long long)((t->wdNext - now) / 1000));
    }
}

void eng::NetworkChanged() { Lock l; g_netUpAt = 0; CoreNetworkChanged(); g_netUp = LocalRouteSig() != "|"; }

bool eng::GetDiagnostics(int id, DiagnosticsSnap& o) {
    Lock l; o = DiagnosticsSnap(); o.torrentId = id; u64 now = NowMs();
    std::vector<Torrent*> ts;
    if (id > 0) { Torrent* t = FindTorrent(id); if (!t) return false; ts.push_back(t); } else for (auto t : g_torrents) if (!t->removeReq && (t->state == TS_DOWNLOADING || t->state == TS_SEEDING || t->state == TS_METADATA)) ts.push_back(t);
    o.found = true;
    std::vector<std::pair<double, DiagPeerRow>> rows;
    for (auto t : ts) {
        o.peersFound += (int)t->cands.size(); o.connTry += t->connTry; o.connOk += t->connOk; for (int i = 0; i < 8; i++) o.connFail[i] += t->cf[i];
        o.hashFailures += t->hashFailTotal; o.badPeerCount += (int)t->badStrikes.size(); o.stallRecoveries += t->wdCount; o.completedBytes += t->hasMeta ? [&] { int64_t n = 0; for (int i = 0; i < t->numPieces; i++) if (t->have[i]) n += (i == t->numPieces - 1 ? t->total - (int64_t)i * t->pieceLen : t->pieceLen); return n; }() : 0; o.totalBytes += t->total;
        if (t->wdSince && now > t->wdSince) o.stalledForSec = std::max<int64_t>(o.stalledForSec, (int64_t)((now - t->wdSince) / 1000));
        for (auto p : t->peers) {
            if (p->dead) continue; if (p->connecting) { o.connecting++; continue; } if (!p->handshook) continue;
            o.peersConnected++; if (p->seed) o.seedsConnected++; if (!p->peerChoking) o.peersUnchoked++; o.requestsInFlight += (int)p->out.size();
            DiagPeerRow r; r.addr = p->addr.str(); r.client = p->client; r.dl = p->dl.rate; r.ul = p->ul.rate; r.unchoked = !p->peerChoking; r.utp = p->utp != nullptr; r.outReqs = (int)p->out.size(); r.badStrikes = p->badStrikes;
            rows.push_back({ p->dl.rate, r });
        }
        if (id > 0) for (auto& tr : t->trackers) { DiagTrackerRow r; r.url = FromUtf8(tr.url); r.status = tr.status; r.fails = tr.fails; r.working = tr.working; r.seeds = tr.seeds; r.leechers = tr.leechers; r.peersGot = tr.peersGot; o.trackers.push_back(r); }
    }
    std::stable_sort(rows.begin(), rows.end(), [](const std::pair<double, DiagPeerRow>& a, const std::pair<double, DiagPeerRow>& b) { return a.first > b.first; });
    for (size_t i = 0; i < rows.size() && i < 10; i++) o.topPeers.push_back(rows[i].second);
    if (id > 0) { Torrent* t = ts[0]; static const wchar_t* names[] = { L"paused", L"queued", L"checking", L"metadata", L"downloading", L"seeding", L"error", L"finished" }; o.state = names[(int)t->state < 8 ? (int)t->state : 0]; o.errorText = t->error; o.errorCode = t->error.empty() ? std::string() : (t->errCode.empty() ? std::string("error") : t->errCode); o.noPeersReason = NoPeersReason(t, &o.noPeersText); }
    DhtStatsT ds; DhtStats(ds); o.dhtNodes = ds.nodes; o.dhtOn = g_set.dht; o.dhtBootstrapped = ds.bootstrapped;
    o.listenPort = g_port; o.portReachableKnown = CoreIncomingSeen(); o.portReachable = CoreIncomingSeen(); o.networkUp = g_netUp && !NetBlocked();
    return true;
}
