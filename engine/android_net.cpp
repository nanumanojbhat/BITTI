// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// android_net.cpp - DNS resolver for the static Android daemon.
//
// A static binary has no resolver of its own, so BITTI resolves names itself:
//   1. UDP to the servers the app passes in BITTI_DNS (a loopback proxy in BittiService that uses Android's resolver), A and AAAA in parallel,
//      retransmitted; after ~0.9 s the same query is also sent to public resolvers (1.1.1.1, 8.8.8.8, 9.9.9.9, 8.8.4.4) - "hedged": the first good answer wins
//   2. DNS-over-HTTPS to 1.1.1.1 / 8.8.8.8 by IP (works where UDP/53 is filtered)
//   3. a built-in table of well-known DHT routers (so discovery still works with no DNS at all)
// Results are cached (positive 10 min, NXDOMAIN 30 s, timeouts 8 s), identical in-flight lookups are merged, expired entries are served stale when a refresh fails,
// and at most 12 lookups run at once so a flood of dead tracker names cannot starve the useful ones.
// Callers are always worker threads (tracker announces, DHT bootstrap, HTTP clients); the engine's main loop never resolves names.
#undef getaddrinfo
#undef freeaddrinfo
#include <netdb.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <poll.h>
#include <pthread.h>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cerrno>
#include <ctime>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <random>
#include <atomic>
#include <algorithm>

// ---- shared counters (see DnsStatsT in internal.h; internal.h is not included here to keep this file free of the engine headers)
struct DnsStatsT { int hit = 0, miss = 0, fail = 0, joined = 0, viaProxy = 0, viaDirect = 0, viaDoh = 0, viaStatic = 0, cacheSize = 0, negCached = 0; };
bool NetDohResolve(const std::string& name, bool want6, std::vector<std::string>& v4, std::vector<std::string>& v6, uint32_t& ttl, int timeoutMs);

namespace {
std::atomic<int> c_hit{0}, c_miss{0}, c_fail{0}, c_joined{0}, c_proxy{0}, c_direct{0}, c_doh{0}, c_static{0};
const int POS_TTL_MS = 600 * 1000, NEG_TTL_MS = 30 * 1000, FAIL_TTL_MS = 8 * 1000, STALE_MS = 6 * 3600 * 1000;
const int UDP_PHASE_MS = 3600, MAX_LIVE = 12;

int64_t MonoMs() { timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000; }

struct Res { std::vector<std::string> v4, v6; int status = 2; /* 0 ok, 1 NXDOMAIN / no address, 2 failed (timeout) */ int via = 0; /* 1 proxy, 2 direct UDP, 3 DoH, 4 static */ };
struct CEnt { Res r; int64_t exp = 0; Res stale; int64_t staleUntil = 0; };
struct Infl { pthread_cond_t cv; bool done = false; Res r; int refs = 0; };

pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER; pthread_cond_t g_slotCv = PTHREAD_COND_INITIALIZER;
std::map<std::string, CEnt> g_cache; std::map<std::string, Infl*> g_infl; int g_live = 0;

struct StaticHost { const char* name; const char* ips; };
// Well-known DHT routers and a few public trackers, used ONLY when every live resolution path failed. Addresses can go stale; they are a last resort,
// the engine also persists the DHT routing table (dht.dat) and hard-codes tracker IPs, so this is the third line of defence.
const StaticHost kStatic[] = {
    { "router.bittorrent.com", "67.215.246.10" },
    { "router.utorrent.com", "82.221.103.244" },
    { "dht.transmissionbt.com", "87.98.162.88 212.129.33.59" },
    { "tracker.opentrackr.org", "93.158.213.92" },
    { "open.stealth.si", "151.242.104.187" },
    { "tracker.torrent.eu.org", "89.234.156.205" },
    { "open.demonii.com", "185.121.168.96" },
    { "explodie.org", "135.125.236.64" },
    { "tracker.dler.org", "211.75.205.188" },
    { "tracker.bittor.pw", "185.121.168.96" },
    { nullptr, nullptr } };

std::string Lower(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); while (!s.empty() && s.back() == '.') s.pop_back(); return s; }

bool BuildQ(const std::string& name, uint16_t type, uint16_t id, std::string& q) {
    q.clear(); q += (char)(id >> 8); q += (char)id; q.append("\x01\x00\x00\x01\x00\x00\x00\x00\x00\x00", 10);
    size_t p = 0; while (p <= name.size()) { size_t d = name.find('.', p); if (d == std::string::npos) d = name.size(); size_t l = d - p; if (l > 63) return false; if (l) { q += (char)l; q.append(name, p, l); } p = d + 1; if (d == name.size()) break; }
    q += '\0'; q += (char)(type >> 8); q += (char)type; q.append("\x00\x01", 2); return q.size() < 512;
}
size_t SkipName(const unsigned char* b, size_t n, size_t p) {
    while (p < n) { unsigned c = b[p]; if (c == 0) return p + 1; if ((c & 0xC0) == 0xC0) return p + 2; p += c + 1; } return n + 1;
}
// rcode out; addresses of `type` appended (0.0.0.0 / 127.x / :: answers from ad-blocking resolvers are dropped)
bool ParseR(const unsigned char* b, size_t n, uint16_t id, uint16_t type, int& rcode, std::vector<std::string>& out) {
    if (n < 12 || ((b[0] << 8) | b[1]) != id || !(b[2] & 0x80)) return false;
    rcode = b[3] & 15; if (rcode != 0) return true;
    unsigned qd = (b[4] << 8) | b[5], an = (b[6] << 8) | b[7]; size_t p = 12;
    for (unsigned i = 0; i < qd; i++) { p = SkipName(b, n, p); p += 4; if (p > n) return false; }
    for (unsigned i = 0; i < an; i++) {
        p = SkipName(b, n, p); if (p + 10 > n) return false;
        unsigned t = (b[p] << 8) | b[p + 1], rl = (b[p + 8] << 8) | b[p + 9]; p += 10; if (p + rl > n) return false;
        if (t == type && ((type == 1 && rl == 4) || (type == 28 && rl == 16))) {
            bool bad = false;
            if (type == 1) bad = b[p] == 0 || b[p] == 127; else { bad = true; for (unsigned k = 0; k < 16; k++) if (b[p + k]) { bad = false; break; } }
            if (!bad) { char s[64]; inet_ntop(type == 1 ? AF_INET : AF_INET6, b + p, s, sizeof s); out.push_back(s); }
        }
        p += rl;
    }
    return true;
}

struct Srv { int fd = -1; sockaddr_storage ss; socklen_t sl = 0; int kind = 0; /* 0 proxy/phone resolver, 1 public fallback */ int sends = 0, maxSends = 3; int64_t nextAt = 0; int64_t interval = 1000; };

std::vector<std::string> EnvServers() {
    std::vector<std::string> out; const char* e = getenv("BITTI_DNS"); std::string s = e ? e : "";
    size_t p = 0; while (p < s.size()) { size_t q = s.find_first_of(", ;", p); if (q == std::string::npos) q = s.size(); if (q > p) out.push_back(s.substr(p, q - p)); p = q + 1; }
    return out;
}
bool MakeAddr(const std::string& sv, sockaddr_storage& ss, socklen_t& sl) {
    memset(&ss, 0, sizeof ss); sockaddr_in* a4 = (sockaddr_in*)&ss; sockaddr_in6* a6 = (sockaddr_in6*)&ss;
    std::string host = sv; int prt = 53; { size_t c = sv.find(':'); if (c != std::string::npos && sv.find(':', c + 1) == std::string::npos) { host = sv.substr(0, c); prt = atoi(sv.c_str() + c + 1); } }
    if (inet_pton(AF_INET, host.c_str(), &a4->sin_addr) == 1) { a4->sin_family = AF_INET; a4->sin_port = htons((uint16_t)prt); sl = sizeof *a4; return true; }
    if (inet_pton(AF_INET6, sv.c_str(), &a6->sin6_addr) == 1) { a6->sin6_family = AF_INET6; a6->sin6_port = htons(53); sl = sizeof *a6; return true; }
    return false;
}
bool SameSrc(const sockaddr_storage& a, const sockaddr_storage& b) {
    if (a.ss_family != b.ss_family) return false;
    if (a.ss_family == AF_INET) { const sockaddr_in* x = (const sockaddr_in*)&a; const sockaddr_in* y = (const sockaddr_in*)&b; return x->sin_addr.s_addr == y->sin_addr.s_addr && x->sin_port == y->sin_port; }
    const sockaddr_in6* x = (const sockaddr_in6*)&a; const sockaddr_in6* y = (const sockaddr_in6*)&b; return memcmp(&x->sin6_addr, &y->sin6_addr, 16) == 0 && x->sin6_port == y->sin6_port;
}
std::atomic<bool> g_fallback{true};
bool FallbackEnabled() { const char* e = getenv("BITTI_DNS_FALLBACK"); return g_fallback && !(e && e[0] == '0'); }

Res ResolveLive(const std::string& name, bool want6) {
    Res out; static std::mt19937 rng((unsigned)time(nullptr) ^ (unsigned)getpid()); static pthread_mutex_t rm = PTHREAD_MUTEX_INITIALIZER;
    uint16_t idA, id6; pthread_mutex_lock(&rm); idA = (uint16_t)rng(); id6 = (uint16_t)rng(); pthread_mutex_unlock(&rm); if (id6 == idA) id6 ^= 0x5555;
    std::string qA, q6; if (!BuildQ(name, 1, idA, qA)) return out; if (want6) BuildQ(name, 28, id6, q6);
    std::vector<Srv> srv; std::set<std::string> seen; bool sawProxy = false;
    for (auto& s : EnvServers()) { Srv v; v.kind = 0; v.maxSends = 4; v.interval = 800; if (MakeAddr(s, v.ss, v.sl) && seen.insert(s).second) { v.fd = socket(v.ss.ss_family, SOCK_DGRAM, 0); if (v.fd >= 0) { srv.push_back(v); sawProxy = true; } } }
    size_t nPrimary = srv.size();
    if (FallbackEnabled()) {
        std::vector<std::string> fbv = { "1.1.1.1", "8.8.8.8", "9.9.9.9", "8.8.4.4" };
        if (const char* pub = getenv("BITTI_DNS_PUBLIC")) { fbv.clear(); std::string e = pub; size_t p0 = 0; while (p0 < e.size()) { size_t q0 = e.find(',', p0); if (q0 == std::string::npos) q0 = e.size(); if (q0 > p0) fbv.push_back(e.substr(p0, q0 - p0)); p0 = q0 + 1; } } // test hook: replace the public resolvers
        for (int i = 0; i < (int)fbv.size(); i++) {
            std::string s = fbv[i]; if (seen.count(s)) continue; seen.insert(s); Srv v; v.kind = nPrimary == 0 && i < 2 ? 0 : 1; v.maxSends = 3; v.interval = 1200;
            if (!MakeAddr(s, v.ss, v.sl)) continue; v.fd = socket(AF_INET, SOCK_DGRAM, 0); if (v.fd < 0) continue; v.nextAt = nPrimary == 0 ? (i < 2 ? 0 : 1200) : (i < 2 ? 900 : 1800); srv.push_back(v);
        }
    }
    (void)sawProxy; bool hasFallback = false; for (auto& v : srv) if (v.kind == 1) hasFallback = true;
    int64_t t0 = MonoMs(), deadline = t0 + UDP_PHASE_MS;
    bool gotA = false, got6 = !want6, nxPrimary = false, nxConfirmed = false; int64_t tA = 0, tNx = 0; int viaA = 0;
    for (;;) {
        int64_t now = MonoMs() - t0; int64_t nextEvent = UDP_PHASE_MS;
        for (auto& s : srv) {
            if (s.kind == 1 && !FallbackEnabled()) continue; // switched off (VPN binding, proxy, offline mode) while this lookup was running
            if (s.sends < s.maxSends) {
                if (now >= s.nextAt) {
                    sendto(s.fd, qA.data(), qA.size(), 0, (sockaddr*)&s.ss, s.sl);
                    if (want6 && !got6) sendto(s.fd, q6.data(), q6.size(), 0, (sockaddr*)&s.ss, s.sl);
                    s.sends++; s.nextAt = now + s.interval;
                }
                nextEvent = std::min<int64_t>(nextEvent, s.nextAt);
            }
        }
        int64_t waitMs = std::max<int64_t>(5, std::min<int64_t>(nextEvent - now, deadline - MonoMs()));
        if (gotA && !got6) waitMs = std::min<int64_t>(waitMs, 100);
        if (nxPrimary && !nxConfirmed) waitMs = std::min<int64_t>(waitMs, 100);
        std::vector<pollfd> pf; for (auto& s : srv) pf.push_back({ s.fd, POLLIN, 0 });
        if (pf.empty()) break;
        int r = poll(pf.data(), pf.size(), (int)waitMs);
        if (r > 0) for (size_t i = 0; i < srv.size(); i++) {
            if (!(pf[i].revents & POLLIN)) continue;
            for (int k = 0; k < 4; k++) {
                unsigned char buf[1500]; sockaddr_storage from; socklen_t fl = sizeof from; ssize_t n = recvfrom(srv[i].fd, buf, sizeof buf, MSG_DONTWAIT, (sockaddr*)&from, &fl);
                if (n <= 0) break; if (!SameSrc(from, srv[i].ss)) continue;
                int rc = 0; std::vector<std::string> a;
                if (ParseR(buf, (size_t)n, idA, 1, rc, a)) {
                    if (rc == 0 && !gotA) { out.v4 = a; gotA = true; tA = MonoMs(); viaA = srv[i].kind == 0 && !(nPrimary == 0) ? 1 : 2; }
                    else if (rc == 3) { if (srv[i].kind == 0 && nPrimary > 0 && hasFallback) { if (!nxPrimary) { nxPrimary = true; tNx = MonoMs(); for (auto& s2 : srv) if (s2.kind == 1 && s2.sends == 0) s2.nextAt = 0; } } else nxConfirmed = true; }
                } else if (want6 && ParseR(buf, (size_t)n, id6, 28, rc, a)) {
                    if (rc == 0 && !got6) { out.v6 = a; got6 = true; }
                }
            }
        }
        int64_t nowAbs = MonoMs();
        if (gotA && (got6 || nowAbs - tA > 400)) break;
        if (nxConfirmed || (nxPrimary && nowAbs - tNx > 1500)) { gotA = true; nxConfirmed = true; break; }
        if (nowAbs >= deadline) break;
    }
    for (auto& s : srv) if (s.fd >= 0) close(s.fd);
    if (gotA && !nxConfirmed) { out.via = viaA; out.status = (!out.v4.empty() || !out.v6.empty()) ? 0 : 1; if (out.status == 0) { if (viaA == 1) c_proxy++; else c_direct++; } return out; }
    if (nxConfirmed) { out.status = 1; return out; }
    // UDP produced nothing: DNS-over-HTTPS by IP (survives networks that filter UDP/53)
    if (FallbackEnabled()) {
        std::vector<std::string> v4, v6; uint32_t ttl = 0;
        if (NetDohResolve(name, want6, v4, v6, ttl, 2500) && (!v4.empty() || !v6.empty())) { out.v4 = v4; out.v6 = v6; out.status = 0; out.via = 3; c_doh++; return out; }
    }
    out.status = 2; return out;
}

bool StaticLookup(const std::string& name, Res& r) {
    for (int i = 0; kStatic[i].name; i++) if (name == kStatic[i].name) {
        std::string s = kStatic[i].ips; size_t p = 0; while (p < s.size()) { size_t q = s.find(' ', p); if (q == std::string::npos) q = s.size(); if (q > p) r.v4.push_back(s.substr(p, q - p)); p = q + 1; }
        r.status = 0; r.via = 4; return !r.v4.empty();
    }
    return false;
}

bool Resolve(const std::string& nameIn, bool want6, std::vector<std::string>& v4, std::vector<std::string>& v6) {
    std::string name = Lower(nameIn), key = name + (want6 ? "|6" : "|4");
    int64_t now = MonoMs();
    pthread_mutex_lock(&g_mu);
    auto it = g_cache.find(key);
    if (it != g_cache.end() && it->second.exp > now) { c_hit++; Res r = it->second.r; pthread_mutex_unlock(&g_mu); v4 = r.v4; v6 = r.v6; return r.status == 0; }
    auto fi = g_infl.find(key);
    if (fi != g_infl.end()) { // the same name is already being resolved: wait for that answer instead of asking again
        Infl* f = fi->second; f->refs++; c_joined++;
        timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_sec += 14;
        while (!f->done) { if (pthread_cond_timedwait(&f->cv, &g_mu, &ts) != 0) break; }
        Res r = f->r; bool done = f->done; if (--f->refs == 0) { pthread_cond_destroy(&f->cv); delete f; }
        pthread_mutex_unlock(&g_mu); v4 = r.v4; v6 = r.v6; return done && r.status == 0;
    }
    Infl* f = new Infl; pthread_cond_init(&f->cv, nullptr); f->refs = 1; g_infl[key] = f; c_miss++;
    Res stale; bool haveStale = it != g_cache.end() && it->second.staleUntil > now && it->second.stale.status == 0; if (haveStale) stale = it->second.stale;
    while (g_live >= MAX_LIVE) pthread_cond_wait(&g_slotCv, &g_mu);
    g_live++; pthread_mutex_unlock(&g_mu);

    Res r = ResolveLive(name, want6);
    if (r.status != 0) { // at most 8 lines per 10 s: public tracker lists contain many dead names
        static std::atomic<int64_t> winStart{0}; static std::atomic<int> inWin{0}, dropped{0}; int64_t nw = MonoMs();
        if (nw - winStart > 10000) { int dr = dropped.exchange(0); if (dr) fprintf(stderr, "dns: ... and %d more failed lookups\n", dr); winStart = nw; inWin = 0; }
        if (inWin++ < 8) fprintf(stderr, "dns: cannot resolve %s (%s; servers=%s)\n", name.c_str(), r.status == 1 ? "no such name" : "timed out", getenv("BITTI_DNS") ? getenv("BITTI_DNS") : "public only"); else dropped++;
    }
    int ttlMs = r.status == 0 ? POS_TTL_MS : r.status == 1 ? NEG_TTL_MS : FAIL_TTL_MS;
    if (r.status == 2) { // timeouts: an old answer beats none; otherwise the built-in table
        if (haveStale) { r = stale; r.via = 5; ttlMs = 60 * 1000; c_static++; }
        else { Res s; if (StaticLookup(name, s)) { r = s; ttlMs = 60 * 1000; c_static++; } else c_fail++; }
    } else if (r.status == 1) {
        if (haveStale) { /* the name used to resolve: do not trust a single NXDOMAIN over a known-good answer for long */ ttlMs = 10 * 1000; }
    }
    pthread_mutex_lock(&g_mu);
    g_live--; pthread_cond_signal(&g_slotCv);
    if (g_cache.size() > 3000) { for (auto i2 = g_cache.begin(); i2 != g_cache.end();) { if (i2->second.exp < now && i2->second.staleUntil < now) i2 = g_cache.erase(i2); else ++i2; } if (g_cache.size() > 3000) g_cache.clear(); }
    CEnt& e = g_cache[key]; int64_t t = MonoMs(); e.r = r; e.exp = t + ttlMs;
    if (r.status == 0 && r.via < 4) { e.stale = r; e.staleUntil = t + STALE_MS; }
    else if (haveStale) { e.stale = stale; e.staleUntil = t + STALE_MS; }
    else e.staleUntil = 0;
    f->r = r; f->done = true; pthread_cond_broadcast(&f->cv); g_infl.erase(key);
    if (--f->refs == 0) { pthread_cond_destroy(&f->cv); delete f; }
    pthread_mutex_unlock(&g_mu);
    v4 = r.v4; v6 = r.v6; return r.status == 0;
}

struct AiBlock { addrinfo ai; sockaddr_storage ss; };
addrinfo* MakeAi(int fam, const void* addr, int port, int socktype, int proto) {
    AiBlock* b = (AiBlock*)calloc(1, sizeof(AiBlock)); b->ai.ai_family = fam; b->ai.ai_socktype = socktype ? socktype : SOCK_STREAM; b->ai.ai_protocol = proto;
    if (fam == AF_INET) { sockaddr_in* s = (sockaddr_in*)&b->ss; s->sin_family = AF_INET; s->sin_port = htons((uint16_t)port); memcpy(&s->sin_addr, addr, 4); b->ai.ai_addrlen = sizeof *s; }
    else { sockaddr_in6* s = (sockaddr_in6*)&b->ss; s->sin6_family = AF_INET6; s->sin6_port = htons((uint16_t)port); memcpy(&s->sin6_addr, addr, 16); b->ai.ai_addrlen = sizeof *s; }
    b->ai.ai_addr = (sockaddr*)&b->ss; return &b->ai;
}
} // namespace

// ---- public hooks (declared in internal.h)
void DnsStats(DnsStatsT& s) {
    s.hit = c_hit; s.miss = c_miss; s.fail = c_fail; s.joined = c_joined; s.viaProxy = c_proxy; s.viaDirect = c_direct; s.viaDoh = c_doh; s.viaStatic = c_static;
    int64_t now = MonoMs(); pthread_mutex_lock(&g_mu); s.cacheSize = (int)g_cache.size(); s.negCached = 0; for (auto& kv : g_cache) if (kv.second.exp > now && kv.second.r.status != 0) s.negCached++; pthread_mutex_unlock(&g_mu);
}
// the network changed (Wi-Fi <-> mobile): failed lookups may succeed now
void DnsSetFallback(bool on) { g_fallback = on; }
void DnsFlushNegative() { pthread_mutex_lock(&g_mu); for (auto it = g_cache.begin(); it != g_cache.end();) { if (it->second.r.status != 0) it = g_cache.erase(it); else ++it; } pthread_mutex_unlock(&g_mu); }
// test hook: resolve through the cache without the addrinfo wrapper
bool BittiResolveForTest(const char* name, bool want6, std::vector<std::string>& v4, std::vector<std::string>& v6) { return Resolve(name, want6, v4, v6); }

int bitti_getaddrinfo(const char* node, const char* service, const addrinfo* hints, addrinfo** res) {
    int fam = hints ? hints->ai_family : AF_UNSPEC, st = hints ? hints->ai_socktype : 0, pr = hints ? hints->ai_protocol : 0; int port = service ? atoi(service) : 0;
    std::vector<std::string> a4, a6; std::string host = node ? node : "";
    if (host.empty()) { a4.push_back("0.0.0.0"); }
    else {
        in_addr x; in6_addr y;
        if (inet_pton(AF_INET, host.c_str(), &x) == 1) a4.push_back(host);
        else if (inet_pton(AF_INET6, host.c_str(), &y) == 1) a6.push_back(host);
        else if (host == "localhost") a4.push_back("127.0.0.1");
        else if (!Resolve(host, fam != AF_INET, a4, a6)) { return EAI_NONAME; }
    }
    addrinfo* head = nullptr; addrinfo** tail = &head;
    auto add = [&](int f, const std::string& s) { unsigned char raw[16]; if (inet_pton(f, s.c_str(), raw) != 1) return; addrinfo* a = MakeAi(f, raw, port, st, pr); *tail = a; tail = &a->ai_next; };
    if (fam != AF_INET6) for (auto& s : a4) add(AF_INET, s);
    if (fam != AF_INET) for (auto& s : a6) add(AF_INET6, s);
    if (!head) return EAI_NONAME; *res = head; return 0;
}
void bitti_freeaddrinfo(addrinfo* ai) { while (ai) { addrinfo* n = ai->ai_next; free(ai); ai = n; } }
