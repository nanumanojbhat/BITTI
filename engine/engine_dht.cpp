// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// engine_dht.cpp - Mainline DHT (BEP 5) with IPv6 (BEP 32), node ids derived from the external address (BEP 42) and the BEP 33 scrape
#include "internal.h"
#include "brand.h"
#include <cmath>

struct Node { bytes id; Addr a; u64 lastSeen = 0; int fails = 0; bool verified = false; };
struct LNode { bytes id; Addr a; bool queried = false, responded = false; bytes token; };
struct Lookup {
    int tid = 0; bytes target; std::vector<LNode> nodes; int inflight = 0; u64 started = 0; bool done = false; bool findNode = false; int peersFound = 0;
    int fam = -1;                                   // -1: both address families, 0: IPv4 only, 1: IPv6 only (bootstrap lookups)
    bool scrape = false; uint8_t bfSd[256], bfPe[256]; int bfReplies = 0; // BEP 33: merged bloom filters of the answers
    Lookup() { memset(bfSd, 0, sizeof bfSd); memset(bfPe, 0, sizeof bfPe); }
};
struct Pending { u64 sent; int lookup; Addr a; std::string q; };

// One routing table per address family (BEP 32): g_nodes holds both (Addr orders v4 before v6), counts and node ids are per family.
static bytes g_nid[2];                                  // our node id: [0] used with IPv4 contacts, [1] with IPv6 contacts (equal until BEP 42 gives each its own)
static bytes g_extIp[2];                                // external address voted by other nodes / peers (4 or 16 raw bytes; empty = unknown)
static std::map<bytes, std::set<uint32_t>> g_ipVotes[2];
static std::map<Addr, Node> g_nodes;
static int g_bucketCnt[2][161], g_famCnt[2];
static bool g_have6 = false;                            // an IPv6 UDP socket exists and the phone has a global IPv6 source address (re-checked every tick)
static std::map<uint16_t, Pending> g_pendingQ;
static std::vector<Lookup> g_lookups;
static uint16_t g_tidSeq = 1;
static std::vector<Addr> g_bootstrap;
static volatile bool g_bootResolved = false, g_resolve6 = false;
static u64 g_lastBoot = 0, g_lastBoot6 = 0, g_lastRefresh = 0, g_lastSecret = 0;
static bytes g_secret, g_oldSecret;
static volatile bool g_resolving = false; static u64 g_lastResolve = 0;
static std::map<bytes, std::vector<std::pair<Addr, u64>>> g_store; // peers announced to us
static int64_t g_scrapes = 0; static uint32_t g_voteSeq = 0;

static bytes Xor(const bytes& a, const bytes& b) { bytes o(20, 0); for (int i = 0; i < 20; i++) o[i] = a[i] ^ b[i]; return o; }
static bytes MakeToken(const Addr& a, const bytes& secret) { bytes s = secret; PutU32(s, a.ip); return Sha1Of(s.data(), s.size()).substr(0, 8); }

int DhtNodeCount() { int n = 0; for (auto& kv : g_nodes) if (kv.second.verified) n++; return n; }

// ---- CRC32C (Castagnoli, reflected 0x82F63B78) for BEP 42
uint32_t Crc32c(const uint8_t* d, size_t n) {
    static uint32_t T[256]; static bool init = false;
    if (!init) { for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = (c >> 1) ^ ((c & 1) ? 0x82F63B78u : 0); T[i] = c; } init = true; }
    uint32_t c = 0xFFFFFFFFu; for (size_t i = 0; i < n; i++) c = T[(c ^ d[i]) & 0xFF] ^ (c >> 8); return c ^ 0xFFFFFFFFu;
}
// BEP 42: the first 21 bits of the id are the first 21 bits of crc32c((ip & mask) with r in its top 3 bits); the last id byte carries r.
// mask IPv4 0x030f3fff, IPv6 0x0103070f1f3f7fff on the first 8 bytes. (Masks from memory of the BEP; the five IPv4 test vectors in Crc32cSelfTest were re-derived and match the BEP's published prefixes. IPv6 is UNVERIFIED against a published vector.)
static uint32_t Bep42Crc(const bytes& ip, uint8_t r) {
    uint8_t buf[8]; size_t n;
    if (ip.size() == 4) { static const uint8_t m[4] = { 0x03, 0x0f, 0x3f, 0xff }; for (int i = 0; i < 4; i++) buf[i] = (uint8_t)ip[i] & m[i]; n = 4; }
    else { static const uint8_t m[8] = { 0x01, 0x03, 0x07, 0x0f, 0x1f, 0x3f, 0x7f, 0xff }; for (int i = 0; i < 8; i++) buf[i] = (uint8_t)ip[i] & m[i]; n = 8; }
    buf[0] |= (uint8_t)((r & 7) << 5); return Crc32c(buf, n);
}
static bytes Bep42Id(const bytes& ip) {
    uint8_t r = (uint8_t)(Rand32() & 7); uint32_t c = Bep42Crc(ip, r); bytes id = RandBytes(20);
    id[0] = (char)(c >> 24); id[1] = (char)(c >> 16); id[2] = (char)(((uint8_t)id[2] & 7) | ((c >> 8) & 0xF8)); id[19] = (char)r; return id;
}
static bool Bep42Ok(const bytes& id, const bytes& ip) {
    if (id.size() != 20 || (ip.size() != 4 && ip.size() != 16)) return false;
    uint32_t c = Bep42Crc(ip, (uint8_t)id[19] & 7);
    return (uint8_t)id[0] == (uint8_t)(c >> 24) && (uint8_t)id[1] == (uint8_t)(c >> 16) && ((uint8_t)id[2] & 0xF8) == (uint8_t)((c >> 8) & 0xF8);
}
bool Crc32cSelfTest() {
    if (Crc32c((const uint8_t*)"123456789", 9) != 0xE3069283u) return false; // standard CRC-32C check value
    struct V { uint8_t ip[4]; uint8_t r; uint8_t id[3]; } v[] = { { {124, 31, 75, 21}, 1, {0x5f, 0xbf, 0xb8} }, { {21, 75, 31, 124}, 86, {0x5a, 0x3c, 0xe8} }, { {65, 23, 51, 170}, 22, {0xa5, 0xd4, 0x30} },
                                                                  { {84, 124, 73, 14}, 65, {0x1b, 0x03, 0x20} }, { {43, 213, 53, 83}, 90, {0xe5, 0x6f, 0x68} } }; // the BEP 42 examples (first 21 bits; the low 3 bits of the third byte are random)
    for (auto& x : v) { bytes ip((const char*)x.ip, 4); uint32_t c = Bep42Crc(ip, x.r); if ((uint8_t)(c >> 24) != x.id[0] || (uint8_t)(c >> 16) != x.id[1] || ((uint8_t)(c >> 8) & 0xF8) != (x.id[2] & 0xF8)) return false; }
    return true;
}

static int Bucket(const bytes& id, int fam) {
    const bytes& me = g_nid[fam];
    if (id.size() != 20 || me.size() != 20) return 0;
    for (int i = 0; i < 20; i++) { uint8_t x = (uint8_t)(id[i] ^ me[i]); if (x) { int b = 0; while (!(x & 0x80)) { x <<= 1; b++; } return i * 8 + b; } }
    return 160;
}
static void RecountBuckets() { memset(g_bucketCnt, 0, sizeof g_bucketCnt); g_famCnt[0] = g_famCnt[1] = 0; for (auto& kv : g_nodes) { int f = kv.first.is6; g_bucketCnt[f][Bucket(kv.second.id, f)]++; g_famCnt[f]++; } }

static bool PublicIpBytes(const bytes& ip) {
    if (ip.size() == 4) { uint8_t a = (uint8_t)ip[0], b = (uint8_t)ip[1]; return !(a == 0 || a == 10 || a == 127 || a >= 224 || (a == 172 && (b & 0xF0) == 16) || (a == 192 && b == 168) || (a == 169 && b == 254) || (a == 100 && (b & 0xC0) == 64)); }
    if (ip.size() == 16) return ((uint8_t)ip[0] & 0xE0) == 0x20; // global unicast 2000::/3
    return false;
}
// a vote for our external address: three distinct voters agreeing (and more than the current choice) re-derive the node id (BEP 42). Setting dhtBep42=0 keeps random ids.
static void Vote(const bytes& ip, uint32_t voter) {
    if (!PublicIpBytes(ip)) return; int fam = ip.size() == 16;
    auto& tally = g_ipVotes[fam]; if (tally.size() > 40) tally.clear();
    auto& voters = tally[ip]; voters.insert(voter); if (voters.size() < 3) return;
    if (g_extIp[fam] == ip) return;
    auto cur = g_extIp[fam].empty() ? tally.end() : tally.find(g_extIp[fam]);
    if (cur != tally.end() && voters.size() <= cur->second.size()) return;
    g_extIp[fam] = ip;
    if (TuneInt("dhtBep42", 1, 0, 1)) { g_nid[fam] = Bep42Id(ip); if (fam == 0 && g_extIp[1].empty()) g_nid[1] = g_nid[0]; RecountBuckets(); fprintf(stderr, "[dht] external %s address confirmed, node id derived (BEP 42)\n", fam ? "IPv6" : "IPv4"); }
}
void DhtVoteExternalIp(const bytes& ip) { Vote(ip, 0x80000000u | (++g_voteSeq)); } // BEP 10 yourip: every message counts as a distinct voter, so it only matters together with the DHT's own votes

// Public DHT routers. The host names are resolved (in parallel, on worker threads); the addresses below are the fallback that makes bootstrap work even with
// no DNS at all (UNVERIFIED: they were the routers' addresses when this was written and can go stale; the saved routing table dht.dat is the primary way back in).
static const char* const kBootHosts[][2] = { {"router.bittorrent.com", "6881"}, {"router.utorrent.com", "6881"}, {"dht.transmissionbt.com", "6881"}, {"dht.libtorrent.org", "25401"},
                                             {"dht.aelitis.com", "6881"}, {"router.bitcomet.com", "6881"}, {"dht.anacrolix.link", "42069"},
                                             {"router.silotis.us", "6881"}, {"router.bittorrent.cloud", "42069"}, {"router.bt.ouinet.work", "6881"}, {nullptr, nullptr} };
static const char* const kBootIps[] = { "67.215.246.10:6881", "82.221.103.244:6881", "87.98.162.88:6881", "212.129.33.59:6881", nullptr };
static std::atomic<int> g_resolvers{0}; static volatile bool g_dnsBootOk = false;
static void AddBootstrap(const Addr& a) { if (!a.valid() || g_bootstrap.size() >= 60) return; for (auto& b : g_bootstrap) if (b == a) return; g_bootstrap.push_back(a); }
static DWORD WINAPI ResolveHostThread(LPVOID arg) {
    int idx = (int)(intptr_t)arg; const char* const* h = kBootHosts[idx];
    std::vector<Addr> found;
    for (int fam = 0; fam < (g_resolve6 ? 2 : 1); fam++) { // A records, then AAAA when this phone has IPv6 (few routers publish AAAA; that is fine, v6 contacts also arrive in `nodes6` answers)
        addrinfo hints = {}, *res = nullptr; hints.ai_family = fam ? AF_INET6 : AF_INET; hints.ai_socktype = SOCK_DGRAM;
        if (getaddrinfo(h[0], h[1], &hints, &res) == 0) { for (addrinfo* p = res; p; p = p->ai_next) found.push_back(fam ? Addr::From6(*(sockaddr_in6*)p->ai_addr) : Addr::From(*(sockaddr_in*)p->ai_addr)); freeaddrinfo(res); }
    }
    { Lock l; if (!found.empty()) { g_dnsBootOk = true; for (auto& a : found) AddBootstrap(a); g_bootResolved = true; } if (--g_resolvers == 0) g_resolving = false; }
    return 0;
}
static void StartResolve() {
    if (!NetUdpAllowed() || NetBlocked()) return; // no DHT behind a strict proxy or a closed kill switch, so no name lookups for it either
    g_resolving = true; g_lastResolve = NowMs(); g_resolve6 = g_have6;
    int n = 0; for (int i = 0; kBootHosts[i][0]; i++) n++;
    g_resolvers = n;
    for (int i = 0; i < n; i++) { HANDLE h = CreateThread(nullptr, 128 * 1024, ResolveHostThread, (LPVOID)(intptr_t)i, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr); if (h) CloseHandle(h); else { if (--g_resolvers == 0) g_resolving = false; } }
}
static void LoadBootIps() { for (int i = 0; kBootIps[i]; i++) { std::string s = kBootIps[i]; size_t c = s.rfind(':'); in_addr a; if (inet_pton(AF_INET, s.substr(0, c).c_str(), &a) == 1) { Addr ad; ad.ip = ntohl(a.s_addr); ad.port = (uint16_t)atoi(s.c_str() + c + 1); AddBootstrap(ad); } } g_bootResolved = true; }
static int64_t g_dhtSent = 0, g_dhtRecv = 0, g_dhtPeersFound = 0; static u64 g_lastSaveDht = 0;

static bool ComputeHave6() { return g_udp6 != INVALID_SOCKET && TuneInt("dht6", 1, 0, 1) && HaveGlobalV6(); }

void DhtInit(const bytes& saved) {
    BVal d;
    if (!saved.empty() && BDecode(saved, d) && d.t == BVal::DICT) {
        g_nid[0] = d.str("id"); g_nid[1] = d.str("id6");
        bytes ip4 = d.str("ip4"), ip6 = d.str("ip6"); if (ip4.size() == 4) g_extIp[0] = ip4; if (ip6.size() == 16) g_extIp[1] = ip6;
        bytes nodes = d.str("nodes");
        for (size_t i = 0; i + 26 <= nodes.size(); i += 26) { Node n; n.id = nodes.substr(i, 20); n.a = Addr::Compact(nodes.data() + i + 20); if (n.a.valid()) g_nodes[n.a] = n; }
        bytes nodes6 = d.str("nodes6");
        for (size_t i = 0; i + 38 <= nodes6.size(); i += 38) { Node n; n.id = nodes6.substr(i, 20); n.a = Addr::Compact6(nodes6.data() + i + 20); if (n.a.valid()) g_nodes[n.a] = n; }
    }
    if (g_nid[0].size() != 20) g_nid[0] = RandBytes(20);
    if (g_nid[1].size() != 20) g_nid[1] = g_nid[0];
    for (int f = 0; f < 2; f++) if (!g_extIp[f].empty() && TuneInt("dhtBep42", 1, 0, 1) && !Bep42Ok(g_nid[f], g_extIp[f])) g_nid[f] = Bep42Id(g_extIp[f]); // the saved id predates the address we now know
    RecountBuckets();
    g_secret = RandBytes(16); g_oldSecret = g_secret;
    fprintf(stderr, "[dht] crc32c / BEP 42 self-test %s\n", Crc32cSelfTest() ? "ok" : "FAILED");
    g_have6 = ComputeHave6(); LoadBootIps(); g_lastSaveDht = NowMs();
    StartResolve();
}

bytes DhtSave() {
    BVal d = BVal::Dict(); d["id"] = BVal::Str(g_nid[0]); d["id6"] = BVal::Str(g_nid[1]); if (g_extIp[0].size() == 4) d["ip4"] = BVal::Str(g_extIp[0]); if (g_extIp[1].size() == 16) d["ip6"] = BVal::Str(g_extIp[1]);
    std::vector<const Node*> v; for (auto& kv : g_nodes) if (kv.second.verified) v.push_back(&kv.second);
    std::sort(v.begin(), v.end(), [](const Node* a, const Node* b) { return a->lastSeen > b->lastSeen; });
    bytes nodes, nodes6; int n4 = 0, n6 = 0;
    for (auto n : v) { if (n->a.is6) { if (n6++ < 300) { nodes6 += n->id; nodes6 += n->a.compact(); } } else if (n4++ < 1000) { nodes += n->id; nodes += n->a.compact(); } }
    d["nodes"] = BVal::Str(nodes); if (!nodes6.empty()) d["nodes6"] = BVal::Str(nodes6);
    return BEncode(d);
}

static void AddNode(const bytes& id, const Addr& a, bool verified) {
    int fam = a.is6;
    if (id.size() != 20 || !a.valid() || id == g_nid[0] || id == g_nid[1]) return;
    if (fam && !g_have6) return;
    auto it = g_nodes.find(a);
    if (it == g_nodes.end()) {
        int b = Bucket(id, fam);
        // k-bucket-ish diversity: far buckets fill quickly, so cap nodes per bucket; a verified node may evict a dead/unverified one
        const int cap = b < 4 ? 64 : 32;
        if (g_bucketCnt[fam][b] >= cap || g_famCnt[fam] >= 3000) {
            if (!verified) return;
            auto victim = g_nodes.end();
            for (auto j = g_nodes.begin(); j != g_nodes.end(); ++j) if ((int)j->first.is6 == fam && Bucket(j->second.id, fam) == b && (!j->second.verified || j->second.fails > 0)) { victim = j; break; }
            if (victim == g_nodes.end()) return;
            g_bucketCnt[fam][b]--; g_famCnt[fam]--; g_nodes.erase(victim);
        }
        Node n; n.id = id; n.a = a; n.lastSeen = verified ? NowMs() : 0; n.verified = verified; g_nodes[a] = n; g_bucketCnt[fam][b]++; g_famCnt[fam]++;
    } else if (verified) {
        if (it->second.id != id) { g_bucketCnt[fam][Bucket(it->second.id, fam)]--; g_bucketCnt[fam][Bucket(id, fam)]++; }
        it->second.id = id; it->second.lastSeen = NowMs(); it->second.fails = 0; it->second.verified = true;
    }
}

static std::vector<const Node*> Closest(const bytes& target, size_t k, int fam) { // fam -1: any
    std::vector<std::pair<bytes, const Node*>> v;
    for (auto& kv : g_nodes) { if (fam >= 0 && (int)kv.first.is6 != fam) continue; if (kv.first.is6 && !g_have6) continue; if (kv.second.verified || kv.second.fails == 0) v.push_back({Xor(kv.second.id, target), &kv.second}); }
    size_t n = std::min(k, v.size());
    std::partial_sort(v.begin(), v.begin() + n, v.end(), [](const std::pair<bytes, const Node*>& a, const std::pair<bytes, const Node*>& b) { return a.first < b.first; });
    std::vector<const Node*> o; for (size_t i = 0; i < n; i++) o.push_back(v[i].second); return o;
}

static void SendQuery(const Addr& to, const char* q, BVal args, int lookup) {
    uint16_t tid = g_tidSeq++; if (!g_tidSeq) g_tidSeq = 1;
    BVal m = BVal::Dict(); bytes t; PutU16(t, tid); m["t"] = BVal::Str(t); m["y"] = BVal::Str("q"); m["q"] = BVal::Str(q);
    args["id"] = BVal::Str(g_nid[to.is6 ? 1 : 0]); m["a"] = args; m["v"] = BVal::Str("TE10");
    UdpSend(BEncode(m), to); g_dhtSent++;
    g_pendingQ[tid] = {NowMs(), lookup, to, q};
}

void DhtAddNode(const Addr& a) { if ((a.is6 && !g_have6) || !a.valid() || g_nodes.size() > 6000) return; BVal args = BVal::Dict(); SendQuery(a, "ping", args, 0); }

static bool StartLookup(const bytes& target, int tid, bool findNode, int fam = -1, bool scrape = false) {
    for (auto& l : g_lookups) if (!l.done && l.target == target && l.findNode == findNode && l.scrape == scrape) return true;
    Lookup L; L.tid = tid; L.target = target; L.started = NowMs(); L.findNode = findNode; L.fam = fam; L.scrape = scrape;
    size_t k4 = fam == 1 ? 0 : (g_have6 && fam < 0 ? 24 : 32), k6 = (!g_have6 || fam == 0) ? 0 : (fam == 1 ? 32 : 16); size_t c4 = 0, c6 = 0;
    if (k4) for (auto n : Closest(target, k4, 0)) { LNode ln; ln.id = n->id; ln.a = n->a; L.nodes.push_back(ln); c4++; }
    if (k6) for (auto n : Closest(target, k6, 1)) { LNode ln; ln.id = n->id; ln.a = n->a; L.nodes.push_back(ln); c6++; }
    if ((k4 && c4 < 8) || (k6 && c6 < 8)) for (auto& b : g_bootstrap) { if (b.is6 ? (!k6 || c6 >= 8) : (!k4 || c4 >= 8)) continue; LNode ln; ln.id = RandBytes(20); ln.a = b; L.nodes.push_back(ln); }
    if (L.nodes.empty()) return false;
    g_lookups.push_back(L); return true;
}

static void SortLookup(Lookup& L) {
    std::sort(L.nodes.begin(), L.nodes.end(), [&](const LNode& a, const LNode& b) { return Xor(a.id, L.target) < Xor(b.id, L.target); });
    if (L.nodes.size() > 64) L.nodes.resize(64);
}

// BEP 33: m = 2048 bits, k = 2 hash functions. size ~= ln(c / m) / (2 * ln(1 - 1/m)), c = number of zero bits (formula recalled from the BEP; UNVERIFIED against a published vector)
static int64_t BloomEstimate(const uint8_t bf[256]) {
    int ones = 0; for (int i = 0; i < 256; i++) for (int b = 0; b < 8; b++) if (bf[i] & (1 << b)) ones++;
    if (!ones) return 0; int zeros = 2048 - ones; if (zeros < 1) zeros = 1; const double m = 2048.0;
    return (int64_t)(std::log(zeros / m) / (2.0 * std::log(1.0 - 1.0 / m)) + 0.5);
}
static void StepLookup(int li) {
    Lookup& L = g_lookups[li]; if (L.done) return;
    int top = 0, considered = 0;
    for (auto& n : L.nodes) {
        if (considered >= 16) break; considered++;
        if (n.responded) { if (++top >= 8) break; continue; }
        if (n.queried) continue;
        if (L.inflight >= 8) break; // branching factor
        BVal args = BVal::Dict();
        if (L.findNode) args["target"] = BVal::Str(L.target); else { args["info_hash"] = BVal::Str(L.target); if (L.scrape) args["scrape"] = BVal::Int(1); } // BEP 33
        if (g_have6 && L.fam != 0) { BVal w = BVal::List(); w.l.push_back(BVal::Str("n4")); w.l.push_back(BVal::Str("n6")); args["want"] = w; } // BEP 32: a v4 contact may also hand out v6 contacts and vice versa
        n.queried = true; L.inflight++; SendQuery(n.a, L.findNode ? "find_node" : "get_peers", args, li + 1);
    }
    bool pendingTop = false; int c = 0;
    for (auto& n : L.nodes) { if (c++ >= 8) break; if (!n.responded && (!n.queried || L.inflight > 0)) pendingTop = true; }
    if ((!pendingTop && L.inflight == 0) || NowMs() - L.started > 45000) {
        L.done = true;
        if (L.scrape) { // BEP 33: size estimate from the merged bloom filters
            if (Torrent* t = FindTorrent(L.tid)) { if (L.bfReplies > 0) { t->dhtSeeds = BloomEstimate(L.bfSd); t->dhtPeersEst = BloomEstimate(L.bfPe); } t->dhtScrapeAt = NowMs(); g_scrapes++; g_diag.dhtScrapes++; }
        } else if (!L.findNode) {
            Torrent* t = FindTorrent(L.tid);
            if (t && (t->state == TS_DOWNLOADING || t->state == TS_SEEDING)) {
                int sent = 0;
                for (auto& n : L.nodes) {
                    if (!n.responded || n.token.empty()) continue; if (sent++ >= 8) break;
                    BVal args = BVal::Dict(); args["info_hash"] = BVal::Str(L.target); args["port"] = BVal::Int(ExtPort()); args["token"] = BVal::Str(n.token); args["implied_port"] = BVal::Int(1);
                    SendQuery(n.a, "announce_peer", args, 0);
                }
            }
        }
        L.nodes.clear(); L.nodes.shrink_to_fit();
    }
}

bool DhtScrapeStart(Torrent* t) { if (!t->hasMeta && t->ih.size() != 20) return false; return StartLookup(t->ih, t->id, false, -1, true); } // BEP 33 scrape: a get_peers walk with scrape=1 that only collects the bloom filters
bool DhtGetPeers(Torrent* t) {
    auto it = g_store.find(t->ih); // peers that announced to us directly
    if (it != g_store.end()) { std::vector<Addr> v; for (auto& e : it->second) v.push_back(e.first); AddPeersToTorrent(t, v, 2); }
    if (t->hyb.size() == 32) { bytes h2 = t->hyb.substr(0, 20); auto i2 = g_store.find(h2); if (i2 != g_store.end()) { std::vector<Addr> v; for (auto& e : i2->second) v.push_back(e.first); AddPeersAlt(t, v, 2); } StartLookup(h2, t->id, false); } // hybrid: the v2 swarm too
    return StartLookup(t->ih, t->id, false);
}
static std::string IpStr(const bytes& ip) { char b[64] = {}; if (ip.size() == 4) inet_ntop(AF_INET, (void*)ip.data(), b, sizeof b); else if (ip.size() == 16) inet_ntop(AF_INET6, (void*)ip.data(), b, sizeof b); return b; }
void DhtStats(DhtStatsT& s) {
    s.nodes = 0; s.nodes6 = 0; s.known = 0; s.known6 = 0;
    for (auto& kv : g_nodes) { if (kv.first.is6) { s.known6++; if (kv.second.verified) s.nodes6++; } else { s.known++; if (kv.second.verified) s.nodes++; } }
    s.pending = (int)g_pendingQ.size(); s.lookups = 0; for (auto& l : g_lookups) if (!l.done) s.lookups++;
    s.sent = g_dhtSent; s.recv = g_dhtRecv; s.peersFound = g_dhtPeersFound; s.bootstrapAddrs = (int)g_bootstrap.size(); s.bootstrapped = s.nodes >= 8; s.scrapes = g_scrapes;
    s.extIp4 = IpStr(g_extIp[0]); s.extIp6 = IpStr(g_extIp[1]);
    s.idCompliant = (!g_extIp[0].empty() && Bep42Ok(g_nid[0], g_extIp[0])) || (g_extIp[0].empty() && !g_extIp[1].empty() && Bep42Ok(g_nid[1], g_extIp[1]));
}
// the phone changed network: routers may be reachable differently, pending queries are lost; the votes for our external address start over (the id is kept until a new consensus appears)
void DhtNetworkChanged() { g_lastBoot = 0; g_lastBoot6 = 0; g_pendingQ.clear(); for (auto& l : g_lookups) l.inflight = 0; g_ipVotes[0].clear(); g_ipVotes[1].clear(); g_have6 = ComputeHave6(); if (!g_resolving) StartResolve(); }

static void Reply(const bytes& tid, const Addr& to, BVal r) {
    BVal m = BVal::Dict(); m["t"] = BVal::Str(tid); m["y"] = BVal::Str("r"); r["id"] = BVal::Str(g_nid[to.is6 ? 1 : 0]); m["r"] = r; m["v"] = BVal::Str("TE10");
    m["ip"] = BVal::Str(to.compact()); // BEP 42: tell the querier its external address (6 bytes IPv4+port, 18 bytes IPv6+port)
    UdpSend(BEncode(m), to);
}
static bytes CompactNodes(const bytes& target, int fam) { bytes o; for (auto n : Closest(target, 8, fam)) { if (!n->verified) continue; o += n->id; o += n->a.compact(); } return o; }
// which families the querier wants (BEP 32 `want`; default: its own)
static void WantFlags(const BVal* a, const Addr& from, bool& w4, bool& w6) {
    w4 = !from.is6; w6 = from.is6;
    if (const BVal* w = a->get("want")) if (w->t == BVal::LIST) { bool h4 = false, h6 = false; for (auto& e : w->l) if (e.t == BVal::STR) { if (e.s == "n4") h4 = true; else if (e.s == "n6") h6 = true; } if (h4 || h6) { w4 = h4; w6 = h6; } }
    if (w6 && !g_have6) w6 = false; // nothing to offer
}
static void ReplyNodes(BVal& r, const bytes& target, const BVal* a, const Addr& from) {
    bool w4, w6; WantFlags(a, from, w4, w6);
    if (w4) r["nodes"] = BVal::Str(CompactNodes(target, 0));
    if (w6) { bytes n6 = CompactNodes(target, 1); if (!n6.empty() || from.is6) r["nodes6"] = BVal::Str(n6); }
}

void DhtOnPacket(const char* data, int len, const Addr& from) {
    if (!g_set.dht) return;
    if (from.is6 && !g_have6) return;
    BVal m; if (!BDecode(bytes(data, len), m) || m.t != BVal::DICT) return;
    bytes y = m.str("y"), tid = m.str("t");
    if (y == "q") {
        const BVal* a = m.get("a"); if (!a) return; bytes q = m.str("q"), id = a->str("id");
        if (id.size() != 20) return;
        AddNode(id, from, false);
        BVal r = BVal::Dict();
        if (q == "ping") Reply(tid, from, r);
        else if (q == "find_node") { ReplyNodes(r, a->str("target"), a, from); Reply(tid, from, r); }
        else if (q == "get_peers") {
            bytes ih = a->str("info_hash"); if (ih.size() != 20) return;
            r["token"] = BVal::Str(MakeToken(from, g_secret));
            auto it = g_store.find(ih);
            if (it != g_store.end() && !it->second.empty()) { BVal vals = BVal::List(); int n = 0; for (auto& pa : it->second) { if (pa.first.is6 != from.is6) continue; if (n++ >= 50) break; vals.l.push_back(BVal::Str(pa.first.compact())); } if (n) r["values"] = vals; }
            ReplyNodes(r, ih, a, from); Reply(tid, from, r);
        } else if (q == "announce_peer") {
            bytes ih = a->str("info_hash"), tok = a->str("token"); if (ih.size() != 20) return;
            if (tok != MakeToken(from, g_secret) && tok != MakeToken(from, g_oldSecret)) return;
            Addr pa = from; if (a->num("implied_port") == 0) pa.port = (uint16_t)a->num("port");
            if (g_store.size() < 2000 || g_store.count(ih)) {
                auto& v = g_store[ih]; bool f = false; for (auto& e : v) if (e.first == pa) { e.second = NowMs(); f = true; }
                if (!f && v.size() < 100) v.push_back({pa, NowMs()});
            }
            Reply(tid, from, r);
        } else { // unknown method: answer with an error so the querier doesn't time out on us
            BVal e = BVal::Dict(); e["t"] = BVal::Str(tid); e["y"] = BVal::Str("e"); BVal el = BVal::List(); el.l.push_back(BVal::Int(204)); el.l.push_back(BVal::Str("Method Unknown")); e["e"] = el;
            UdpSend(BEncode(e), from);
        }
        return;
    }
    if (tid.size() != 2) return;
    uint16_t t = RdU16(tid.data()); auto pit = g_pendingQ.find(t); if (pit == g_pendingQ.end()) return;
    Pending pq = pit->second; g_pendingQ.erase(pit);
    if (!(pq.a == from)) return;
    int li = pq.lookup - 1;
    if (y == "e") { if (li >= 0 && li < (int)g_lookups.size()) g_lookups[li].inflight = std::max(0, g_lookups[li].inflight - 1); return; }
    if (y != "r") return;
    g_dhtRecv++;
    const BVal* r = m.get("r"); if (!r) return;
    bytes id = r->str("id"); AddNode(id, from, true);
    { bytes ip = m.str("ip"); if (ip.size() == 6) Vote(ip.substr(0, 4), from.ip); else if (ip.size() == 18) Vote(ip.substr(0, 16), from.ip); } // BEP 42 vote: the address this node saw us at
    std::vector<std::pair<bytes, Addr>> got;
    bytes nodes = r->str("nodes");
    for (size_t i = 0; i + 26 <= nodes.size(); i += 26) { Addr a = Addr::Compact(nodes.data() + i + 20); bytes nid = nodes.substr(i, 20); if (a.valid()) { got.push_back({nid, a}); AddNode(nid, a, false); } }
    bytes nodes6 = r->str("nodes6"); // BEP 32: 38 bytes per contact (20 id + 16 address + 2 port); a truncated tail is ignored
    for (size_t i = 0; i + 38 <= nodes6.size(); i += 38) { Addr a = Addr::Compact6(nodes6.data() + i + 20); bytes nid = nodes6.substr(i, 20); if (a.valid() && g_have6) { got.push_back({nid, a}); AddNode(nid, a, false); } }
    if (li >= 0 && li < (int)g_lookups.size()) {
        Lookup& L = g_lookups[li]; L.inflight = std::max(0, L.inflight - 1);
        for (auto& n : L.nodes) if (n.a == from) { n.responded = true; n.id = id.size() == 20 ? id : n.id; n.token = r->str("token"); }
        for (auto& g : got) { if (L.fam >= 0 && (int)g.second.is6 != L.fam) continue; bool dup = false; for (auto& n : L.nodes) if (n.a == g.second) { dup = true; break; } if (!dup) { LNode ln; ln.id = g.first; ln.a = g.second; L.nodes.push_back(ln); } }
        SortLookup(L);
        if (L.scrape) { bytes sd = r->str("BFsd"), pe = r->str("BFpe"); if (sd.size() == 256 && pe.size() == 256) { for (int i = 0; i < 256; i++) { L.bfSd[i] |= (uint8_t)sd[i]; L.bfPe[i] |= (uint8_t)pe[i]; } L.bfReplies++; } } // BEP 33: OR the filters of different nodes
        if (const BVal* vals = r->get("values")) {
            std::vector<Addr> peers;
            for (auto& v : vals->l) if (v.t == BVal::STR && v.s.size() == 6) peers.push_back(Addr::Compact(v.s.data())); else if (v.t == BVal::STR && v.s.size() == 18) peers.push_back(Addr::Compact6(v.s.data()));
            if (!L.findNode) if (Torrent* tt = FindTorrent(L.tid)) { if (!L.scrape) { if (L.target != tt->ih && IhIs(tt, L.target)) AddPeersAlt(tt, peers, 2); else AddPeersToTorrent(tt, peers, 2); g_diag.dhtPeers += (int)peers.size(); } L.peersFound += (int)peers.size(); g_dhtPeersFound += (int64_t)peers.size(); }
        }
        StepLookup(li);
    }
}

void DhtTick() {
    u64 now = NowMs();
    // expire pending queries
    for (auto it = g_pendingQ.begin(); it != g_pendingQ.end();) {
        if (now - it->second.sent > (it->second.lookup ? 2500u : 8000u)) { // lookups move on quickly
            int li = it->second.lookup - 1; if (li >= 0 && li < (int)g_lookups.size()) g_lookups[li].inflight = std::max(0, g_lookups[li].inflight - 1);
            auto n = g_nodes.find(it->second.a); if (n != g_nodes.end()) { n->second.fails++; if (n->second.fails > 3) { int f = n->first.is6; g_bucketCnt[f][Bucket(n->second.id, f)]--; g_famCnt[f]--; g_nodes.erase(n); } }
            it = g_pendingQ.erase(it);
        } else ++it;
    }
    for (int i = 0; i < (int)g_lookups.size(); i++) StepLookup(i);
    // drop finished lookups (keep indices stable while pending queries reference them)
    bool anyActive = false; for (auto& l : g_lookups) if (!l.done) anyActive = true;
    if (!anyActive && g_pendingQ.empty()) g_lookups.clear();
    // bootstrap and refresh
    g_have6 = ComputeHave6();
    int verified = 0, verified6 = 0; for (auto& kv : g_nodes) if (kv.second.verified) { if (kv.first.is6) verified6++; else verified++; }
    if (verified < 20 && !g_resolving && now - g_lastResolve > (g_dnsBootOk ? 300000u : 30000u)) StartResolve(); // routers may have changed address / DNS was not ready yet: resolve again (quickly while DNS has never worked)
    if (g_bootResolved && verified < 30 && now - g_lastBoot > (verified < 3 ? 8000u : 15000u)) { g_lastBoot = now; StartLookup(g_nid[0], 0, true, g_have6 ? -1 : 0); } // with IPv6 the answers also carry v6 contacts (want n4+n6)
    if (g_have6 && verified6 < 30 && now - g_lastBoot6 > (verified6 < 3 ? 10000u : 20000u) && !g_nodes.empty()) { g_lastBoot6 = now; StartLookup(g_nid[1], 0, true, 1); }
    if (verified > 8 && now - g_lastSaveDht > 120000) { g_lastSaveDht = now; WriteWholeFileAtomic(g_dataDir + L"\\dht.dat", DhtSave()); } // Android may kill the daemon at any time: do not wait for a clean exit
    if (now - g_lastRefresh > 300000 && verified > 0) { g_lastRefresh = now; StartLookup(RandBytes(20), 0, true, 0); if (g_have6 && verified6 > 0) StartLookup(RandBytes(20), 0, true, 1); }
    if (now - g_lastSecret > 600000) { g_lastSecret = now; g_oldSecret = g_secret; g_secret = RandBytes(16); }
    // age out stored peers (30 min)
    for (auto it = g_store.begin(); it != g_store.end();) {
        auto& v = it->second; v.erase(std::remove_if(v.begin(), v.end(), [&](const std::pair<Addr, u64>& e) { return now - e.second > 1800000; }), v.end());
        if (v.empty()) it = g_store.erase(it); else ++it;
    }
}
