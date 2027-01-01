// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// engine_utp.cpp - µTP (BEP 29): reliable, delay-based (LEDBAT) stream transport over the shared UDP port.
// This is the transport uTorrent / BitTorrent (and libtorrent, Transmission, qBittorrent, Deluge...) use by default,
// so supporting it makes us reachable by (and able to reach) peers that never speak TCP to us.
// All entry points are called with the engine lock held, from the engine thread.
#include "internal.h"
#include <map>
#include <tuple>

#ifndef _WIN32
#include <time.h>
#endif

enum { UT_DATA = 0, UT_FIN = 1, UT_STATE = 2, UT_RESET = 3, UT_SYN = 4 };
static const int UHDR = 20;
static const int UMTU = 1400;                       // largest UDP payload we emit (IPv4)
static const int UMSS = UMTU - UHDR;                // data bytes per packet on IPv4 (see Mss(): IPv6 uses a smaller one)
// WP6: the path MTU is unknown; 1400 can exceed it on IPv6 / 464XLAT / tunnelled mobile paths (fragments are dropped silently and the connection stalls).
// IPv6 default 1200 (the IPv6 minimum MTU is 1280 = 1200 + 40 IPv6 + 8 UDP + slack). Tunables utpMtu4 / utpMtu6 (UDP payload bytes).
static int g_mtu4 = 1400, g_mtu6 = 1200; static int64_t g_ackImmediate = 0; static uint32_t g_arrivalAgeUs = 0;
static const uint32_t UTARGET = 100000;             // LEDBAT target queuing delay (µs)
static const size_t URBUF = 1024 * 1024;            // receive buffer (advertised window)
static const size_t USENDQ = 384 * 1024;            // app bytes we accept ahead of the congestion window

static uint64_t NowUs64() {
#ifdef _WIN32
    static LARGE_INTEGER f; LARGE_INTEGER q; if (!f.QuadPart) QueryPerformanceFrequency(&f); QueryPerformanceCounter(&q);
    return (uint64_t)(q.QuadPart / f.QuadPart) * 1000000ULL + (uint64_t)(q.QuadPart % f.QuadPart) * 1000000ULL / (uint64_t)f.QuadPart;
#else
    timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (uint64_t)ts.tv_sec * 1000000ULL + ts.tv_nsec / 1000;
#endif
}
static inline bool SeqLE(uint16_t a, uint16_t b) { return (int16_t)(a - b) <= 0; }
static inline bool WLess(uint32_t a, uint32_t b) { return (int32_t)(a - b) < 0; }

struct UPkt { uint16_t seq = 0; uint8_t type = UT_DATA; bool acked = false, resent = false; int xmit = 1; uint64_t sentUs = 0; bytes data; };

struct UtpConn {
    Addr remote; uint16_t idRecv = 0, idSend = 0, seq = 0, ack = 0;
    enum { SYN_SENT, CONNECTED } state = SYN_SENT;
    bool incoming = false, err = false, gotFin = false, finKnown = false; uint16_t finSeq = 0;
    std::deque<UPkt> fl;                 // unacked packets, oldest first
    bytes sendq;                         // application bytes waiting for window
    uint32_t curWin = 0, maxWin = UMSS * 4, peerWin = 1 << 20; bool slowStart = true; uint32_t ssthresh = 0x7fffffff;
    bytes rbuf; std::map<uint16_t, bytes> ooo; size_t oooBytes = 0; bool ackPending = false;
    uint32_t replyMicro = 0; uint32_t bucket[12]; int curBucket = 0; uint64_t bucketAt = 0; bool haveDelay = false; uint32_t recent[3] = {0, 0, 0}; int recentN = 0;
    double rtt = 0, rttVar = 0; uint64_t rtoUs = 1000000; int timeouts = 0; int dup = 0; uint16_t lastAck = 0; bool inRecovery = false; uint16_t recoverySeq = 0; uint64_t lastLossUs = 0;
    uint64_t lastSendMs = 0, lastRecvMs = 0; int mss = UMSS;
};

typedef std::tuple<uint64_t, uint64_t, uint16_t, uint16_t> UKey;
static std::map<UKey, UtpConn*> g_uconns;
static UKey KeyOf(const Addr& a, uint16_t id) {
    if (!a.is6) return UKey(0x100000000ull | a.ip, 0, a.port, id);
    uint64_t h = 0, l = 0; for (int i = 0; i < 8; i++) { h = (h << 8) | a.ip6[i]; l = (l << 8) | a.ip6[8 + i]; }
    return UKey(h, l, a.port, id);
}

static inline void W16(char* b, uint16_t v) { b[0] = (char)(v >> 8); b[1] = (char)v; }
static inline void W32(char* b, uint32_t v) { b[0] = (char)(v >> 24); b[1] = (char)(v >> 16); b[2] = (char)(v >> 8); b[3] = (char)v; }

static uint32_t RecvWindow(const UtpConn* c) { size_t used = c->rbuf.size() + c->oooBytes; return used >= URBUF ? 0 : (uint32_t)(URBUF - used); }

static void RawSend(UtpConn* c, uint8_t type, uint16_t seq, const char* data, int dlen, const uint8_t* sack, int sackLen) {
    if ((c->remote.is6 ? g_udp6 : g_udp) == INVALID_SOCKET) return;
    char buf[UMTU + 64]; int o = UHDR; uint8_t ext = 0;
    if (sack && sackLen > 0) { ext = 1; buf[o++] = 0; buf[o++] = (char)sackLen; memcpy(buf + o, sack, sackLen); o += sackLen; }
    if (dlen > 0) { memcpy(buf + o, data, dlen); o += dlen; }
    buf[0] = (char)((type << 4) | 1); buf[1] = (char)ext;
    W16(buf + 2, type == UT_SYN ? c->idRecv : c->idSend);
    W32(buf + 4, (uint32_t)NowUs64()); W32(buf + 8, c->replyMicro); W32(buf + 12, RecvWindow(c));
    W16(buf + 16, seq); W16(buf + 18, c->ack);
    SendDgram(buf, o, c->remote);
    c->lastSendMs = NowMs();
}

// selective-ack bitmap: bit i (LSB first within each byte) = packet ack+2+i has arrived
static int BuildSack(const UtpConn* c, uint8_t* out) {
    if (c->ooo.empty()) return 0;
    int maxBit = 0;
    for (auto& kv : c->ooo) { int d = (int)(uint16_t)(kv.first - (uint16_t)(c->ack + 2)); if (d >= 0 && d < 256 && d + 1 > maxBit) maxBit = d + 1; }
    if (maxBit == 0) return 0;
    int len = ((maxBit + 31) / 32) * 4; memset(out, 0, len);
    for (auto& kv : c->ooo) { int d = (int)(uint16_t)(kv.first - (uint16_t)(c->ack + 2)); if (d >= 0 && d < len * 8) out[d / 8] |= (uint8_t)(1 << (d % 8)); }
    return len;
}
static void SendState(UtpConn* c) {
    uint8_t sk[32]; int sl = BuildSack(c, sk);
    RawSend(c, UT_STATE, c->seq, nullptr, 0, sl ? sk : nullptr, sl);
    c->ackPending = false;
}

static void Transmit(UtpConn* c, UPkt& p) {
    RawSend(c, p.type, p.seq, p.data.data(), (int)p.data.size(), nullptr, 0);
    p.sentUs = NowUs64();
    if (c->ooo.empty()) c->ackPending = false; // data packets carry the ack
}
static inline uint32_t PktSize(const UPkt& p) { return (uint32_t)p.data.size() + UHDR; }

static void PumpSend(UtpConn* c) {
    if (c->err || c->state != UtpConn::CONNECTED) return;
    uint32_t wnd = std::min(c->maxWin, c->peerWin);
    while (!c->sendq.empty()) {
        int n = (int)std::min<size_t>(c->mss, c->sendq.size());
        uint32_t sz = (uint32_t)n + UHDR;
        if (c->curWin + sz > wnd && c->curWin != 0) break;          // window full (one packet is always allowed: zero-window probe)
        if (n < c->mss && c->curWin > 0) break;                        // Nagle: a partial packet only when nothing is in flight
        UPkt p; p.seq = c->seq++; p.type = UT_DATA; p.data.assign(c->sendq, 0, n); c->sendq.erase(0, n);
        c->fl.push_back(std::move(p)); c->curWin += sz; Transmit(c, c->fl.back());
    }
}

// ---- delay tracking (LEDBAT)
static uint32_t BaseDelay(UtpConn* c) { uint32_t b = c->bucket[0]; for (int i = 1; i < 12; i++) if (WLess(c->bucket[i], b)) b = c->bucket[i]; return b; }
static void AddDelaySample(UtpConn* c, uint32_t s, uint64_t nowMs) {
    if (!c->haveDelay) { for (int i = 0; i < 12; i++) c->bucket[i] = s; c->haveDelay = true; c->bucketAt = nowMs; c->curBucket = 0; }
    if (nowMs - c->bucketAt >= 10000) { c->curBucket = (c->curBucket + 1) % 12; c->bucket[c->curBucket] = s; c->bucketAt = nowMs; }
    if (WLess(s, c->bucket[c->curBucket])) c->bucket[c->curBucket] = s;
    c->recent[c->recentN++ % 3] = s;
}
static uint32_t OurDelay(UtpConn* c) {
    int n = std::min(c->recentN, 3); if (n == 0) return 0; uint32_t m = c->recent[0];
    for (int i = 1; i < n; i++) if (WLess(c->recent[i], m)) m = c->recent[i];
    return m - BaseDelay(c);
}

static void ResendFront(UtpConn* c, UPkt& p) { p.xmit++; p.resent = true; Transmit(c, p); }
static void OnLoss(UtpConn* c, uint64_t nowUs) {
    uint64_t rttUs = (uint64_t)std::max(c->rtt * 1000.0, 50000.0);
    if (c->lastLossUs && nowUs - c->lastLossUs < rttUs) return; // one reaction per RTT
    c->lastLossUs = nowUs; c->slowStart = false;
    c->maxWin = std::max<uint32_t>(c->maxWin / 2, c->mss * 2);
}

// returns true if the ack field acknowledged something new
static void ProcessAck(UtpConn* c, uint16_t ackNr, const uint8_t* sack, int sackLen, uint32_t theirDelay, bool isState, uint64_t nowUs) {
    uint32_t winBefore = c->curWin, bytesAcked = 0; bool progress = false; uint64_t nowMs = nowUs / 1000;
    auto rttSample = [&](UPkt& p) {
        if (p.xmit != 1 || p.sentUs == 0) return; double s = (double)(nowUs - p.sentUs) / 1000.0; // ms
        if (c->rtt == 0) { c->rtt = s; c->rttVar = s / 2; } else { double d = c->rtt - s; c->rttVar += (std::abs(d) - c->rttVar) / 4; c->rtt += (s - c->rtt) / 8; }
        c->rtoUs = (uint64_t)std::max(c->rtt + c->rttVar * 4, 500.0) * 1000ULL;
    };
    while (!c->fl.empty() && SeqLE(c->fl.front().seq, ackNr)) {
        UPkt& p = c->fl.front();
        if (!p.acked) { uint32_t sz = PktSize(p); c->curWin -= std::min(c->curWin, sz); bytesAcked += sz; rttSample(p); }
        c->fl.pop_front(); progress = true;
    }
    int sackedAfter = 0;
    if (sack && sackLen > 0 && !c->fl.empty()) {
        uint16_t base = c->fl.front().seq; // fl.front() is ackNr+1 when anything is outstanding
        for (int i = 0; i < sackLen * 8; i++) {
            if (!(sack[i / 8] & (1 << (i % 8)))) continue;
            uint16_t s = (uint16_t)(ackNr + 2 + i); int idx = (int)(uint16_t)(s - base);
            if (idx < 0 || idx >= (int)c->fl.size()) continue;
            UPkt& p = c->fl[idx]; if (p.acked) continue;
            p.acked = true; uint32_t sz = PktSize(p); c->curWin -= std::min(c->curWin, sz); bytesAcked += sz; rttSample(p);
        }
    }
    bool lost = false;
    // fast retransmit: >= 3 later packets selectively acked, or three duplicate acks
    for (int i = (int)c->fl.size() - 1; i >= 0; i--) {
        UPkt& p = c->fl[i];
        if (p.acked) { sackedAfter++; continue; }
        if (sackedAfter >= 3 && !p.resent) { ResendFront(c, p); lost = true; }
    }
    if (isState && !progress && bytesAcked == 0 && ackNr == c->lastAck && !c->fl.empty()) {
        if (++c->dup == 3 && !c->fl.front().resent && !c->fl.front().acked) { ResendFront(c, c->fl.front()); lost = true; }
    } else if (progress) c->dup = 0;
    c->lastAck = ackNr;
    if (lost) OnLoss(c, nowUs);
    if (progress) {
        c->timeouts = 0;
        if (c->inRecovery) { // after an RTO: keep pushing the remaining outstanding packets instead of waiting one RTO each
            if (SeqLE(c->recoverySeq, ackNr)) c->inRecovery = false;
            else for (auto& p : c->fl) { if (!p.acked && (p.xmit == 1 || nowUs - p.sentUs > (uint64_t)(std::max(c->rtt, 20.0) * 1000))) { ResendFront(c, p); break; } }
        }
    }
    if (theirDelay) AddDelaySample(c, theirDelay, nowMs);
    if (bytesAcked > 0) {
        uint32_t od = theirDelay ? OurDelay(c) : 0;
        if (winBefore + c->mss >= c->maxWin / 2) { // only grow while the window is actually the limit
            if (c->slowStart) {
                if (od > UTARGET * 9 / 10 || c->maxWin + bytesAcked > c->ssthresh) c->slowStart = false;
                else c->maxWin += bytesAcked;
            }
            if (!c->slowStart) {
                double off = ((double)UTARGET - (double)od) / (double)UTARGET; if (off > 1.0) off = 1.0; if (off < -1.0) off = -1.0;
                double wf = (double)std::min(bytesAcked, winBefore ? winBefore : bytesAcked) / (double)std::max<uint32_t>(c->maxWin, bytesAcked);
                double gain = 3000.0 * off * wf;
                double nw = (double)c->maxWin + gain; if (nw < c->mss * 2) nw = c->mss * 2; if (nw > 8.0 * 1024 * 1024) nw = 8.0 * 1024 * 1024;
                c->maxWin = (uint32_t)nw;
            }
        }
    }
}

static void Deliver(UtpConn* c) {
    for (;;) {
        uint16_t next = (uint16_t)(c->ack + 1);
        auto it = c->ooo.find(next);
        if (it != c->ooo.end()) { c->rbuf += it->second; c->oooBytes -= it->second.size(); c->ooo.erase(it); c->ack = next; continue; }
        if (c->finKnown && c->finSeq == next) { c->ack = next; c->gotFin = true; c->finKnown = false; }
        break;
    }
}

static UtpConn* NewConn(const Addr& a) {
    UtpConn* c = new UtpConn; c->remote = a; c->lastRecvMs = c->lastSendMs = NowMs();
    g_mtu4 = TuneInt("utpMtu4", 1400, 576, 1400); g_mtu6 = TuneInt("utpMtu6", 1200, 576, 1400); c->mss = std::max(256, std::min(UMTU, a.is6 ? g_mtu6 : g_mtu4) - UHDR); c->maxWin = (uint32_t)c->mss * 4; return c;
}

UtpConn* UtpConnect(const Addr& to) {
    if ((to.is6 ? g_udp6 : g_udp) == INVALID_SOCKET || !to.valid()) return nullptr;
    UtpConn* c = nullptr;
    for (int tries = 0; tries < 8; tries++) { // pick a free connection id pair
        uint16_t id = (uint16_t)(Rand32() & 0xFFFF);
        if (g_uconns.count(KeyOf(to, id))) continue;
        c = NewConn(to); c->idRecv = id; c->idSend = (uint16_t)(id + 1); break;
    }
    if (!c) return nullptr;
    c->seq = 1; c->ack = 0; c->incoming = false; g_uconns[KeyOf(to, c->idRecv)] = c;
    UPkt p; p.seq = c->seq++; p.type = UT_SYN; c->fl.push_back(std::move(p)); c->curWin = UHDR; Transmit(c, c->fl.back());
    return c;
}

void UtpRelease(UtpConn* c) {
    if (!c) return;
    if (!c->err && (c->state == UtpConn::CONNECTED || !c->incoming)) RawSend(c, UT_RESET, c->seq, nullptr, 0, nullptr, 0);
    for (auto it = g_uconns.begin(); it != g_uconns.end(); ++it) if (it->second == c) { g_uconns.erase(it); break; }
    delete c;
}
void UtpAccept(UtpConn* c) { if (c) SendState(c); }

static void OnPacketForConn(UtpConn* c, uint8_t type, const char* d, int n) {
    uint64_t nowUs = NowUs64(), nowMs = nowUs / 1000;
    uint32_t ts = RdU32(d + 4), tsd = RdU32(d + 8), wnd = RdU32(d + 12); uint16_t seq = RdU16(d + 16), ackNr = RdU16(d + 18);
    c->lastRecvMs = nowMs; c->replyMicro = (uint32_t)(nowUs - g_arrivalAgeUs) - ts; c->peerWin = wnd; // g_arrivalAgeUs: how long the datagram waited in the socket buffer (kernel timestamp), so our own scheduling delay is not echoed as network delay
    // extensions
    const uint8_t* sack = nullptr; int sackLen = 0; int off = UHDR; uint8_t ext = (uint8_t)d[1];
    while (ext != 0) {
        if (off + 2 > n) return; uint8_t nx = (uint8_t)d[off], len = (uint8_t)d[off + 1]; if (off + 2 + len > n) return;
        if (ext == 1 && len >= 4 && len % 4 == 0 && !sack) { sack = (const uint8_t*)d + off + 2; sackLen = len; }
        off += 2 + len; ext = nx;
    }
    if (type == UT_RESET) { c->err = true; return; }
    if (c->state == UtpConn::SYN_SENT) {
        if (type != UT_STATE && type != UT_DATA) return;
        if (ackNr != 1) return; // must acknowledge our SYN
        c->state = UtpConn::CONNECTED; c->ack = (uint16_t)(seq - 1);
    }
    ProcessAck(c, ackNr, sack, sackLen, tsd, type == UT_STATE, nowUs);
    if (type == UT_DATA || type == UT_FIN) {
        const char* pl = d + off; int plen = n - off;
        int dist = (int)(uint16_t)(seq - (uint16_t)(c->ack + 1));
        if (dist == 0) {
            if (type == UT_DATA) { if (c->rbuf.size() > URBUF + URBUF / 4) return; /* sends on although the window is shut: not taken, not acknowledged */ c->rbuf.append(pl, plen); c->ack = seq; } else { c->ack = seq; c->gotFin = true; }
            Deliver(c); c->ackPending = true;
        } else if (dist > 0 && dist < 1024) {
            if (type == UT_DATA) { if (!c->ooo.count(seq) && c->oooBytes + plen < URBUF) { c->ooo[seq] = bytes(pl, plen); c->oooBytes += plen; } }
            else { c->finKnown = true; c->finSeq = seq; }
            c->ackPending = true;
        } else c->ackPending = true; // duplicate / old: re-ack so the sender stops retransmitting
    }
    PumpSend(c);
}

UtpConn* UtpOnPacket(const char* d, int n, const Addr& a) {
    if (n < UHDR) return nullptr;
    uint8_t type = (uint8_t)d[0] >> 4, ver = (uint8_t)d[0] & 15; if (ver != 1 || type > UT_SYN) return nullptr;
    uint16_t id = RdU16(d + 2);
    if (type == UT_SYN) {
        auto it = g_uconns.find(KeyOf(a, (uint16_t)(id + 1)));
        if (it != g_uconns.end()) { UtpConn* c = it->second; if (c->incoming) c->ackPending = true; return nullptr; } // duplicate SYN
        UtpConn* c = NewConn(a); c->incoming = true; c->idRecv = (uint16_t)(id + 1); c->idSend = id;
        c->seq = (uint16_t)(Rand32() & 0xFFFF); c->ack = RdU16(d + 16); c->state = UtpConn::CONNECTED;
        c->peerWin = RdU32(d + 12); c->replyMicro = (uint32_t)(NowUs64() - g_arrivalAgeUs) - RdU32(d + 4);
        g_uconns[KeyOf(a, c->idRecv)] = c;
        return c;
    }
    auto it = g_uconns.find(KeyOf(a, id));
    if (it == g_uconns.end()) {
        if (type != UT_RESET) { UtpConn tmp; tmp.remote = a; tmp.idSend = id; tmp.seq = RdU16(d + 18); RawSend(&tmp, UT_RESET, tmp.seq, nullptr, 0, nullptr, 0); }
        return nullptr;
    }
    OnPacketForConn(it->second, type, d, n);
    return nullptr;
}

void UtpTick() {
    uint64_t nowUs = NowUs64(), nowMs = nowUs / 1000;
    for (auto& kv : g_uconns) {
        UtpConn* c = kv.second; if (c->err) continue;
        if (c->state == UtpConn::SYN_SENT) {
            if (!c->fl.empty() && nowUs - c->fl.front().sentUs > c->rtoUs) {
                if (++c->timeouts > 2) { c->err = true; continue; } // WP5: SYN at 0 s, 1 s, 2 s, give up at 3 s (was 1/2/4 s = 7 s)
                ResendFront(c, c->fl.front());
            }
            continue;
        }
        if (!c->fl.empty()) {
            UPkt* first = nullptr; for (auto& p : c->fl) if (!p.acked) { first = &p; break; }
            if (first && nowUs - first->sentUs > c->rtoUs) {
                if (++c->timeouts > 6) { c->err = true; continue; }
                c->rtoUs = std::min<uint64_t>(c->rtoUs * 2, 30000000ULL);
                c->ssthresh = std::max<uint32_t>(c->maxWin / 2, c->mss * 2); c->maxWin = c->mss; c->slowStart = true;
                c->inRecovery = true; c->recoverySeq = (uint16_t)(c->seq - 1); c->dup = 0;
                ResendFront(c, *first);
            }
        }
        PumpSend(c);
        if (c->ackPending) SendState(c);
        else if (nowMs - c->lastSendMs > 10000) SendState(c); // keep-alive
    }
}

bool UtpConnected(const UtpConn* c) { return c && c->state == UtpConn::CONNECTED && !c->err; }
bool UtpFailed(const UtpConn* c) { return !c || c->err; }
bool UtpReadable(const UtpConn* c) { return c && (!c->rbuf.empty() || c->gotFin); }
size_t UtpQueued(const UtpConn* c) { return c ? c->sendq.size() : 0; }
// >0 bytes, 0 = orderly EOF, -1 = would block, -2 = error
int UtpRecv(UtpConn* c, char* buf, int n) {
    if (!c) return -2;
    if (!c->rbuf.empty()) {
        uint32_t before = RecvWindow(c);
        int k = (int)std::min<size_t>((size_t)n, c->rbuf.size()); memcpy(buf, c->rbuf.data(), k); c->rbuf.erase(0, k);
        if (before < (uint32_t)(UMSS * 4) && RecvWindow(c) >= (uint32_t)(UMSS * 4)) c->ackPending = true; // window re-opened: tell the sender
        return k;
    }
    if (c->gotFin) return 0;
    return c->err ? -2 : -1;
}
// >=0 bytes accepted, -2 = error
int UtpSend(UtpConn* c, const char* d, int n) {
    if (!c || c->err) return -2;
    if (c->state != UtpConn::CONNECTED) return 0;
    size_t room = c->sendq.size() >= USENDQ ? 0 : USENDQ - c->sendq.size();
    int k = (int)std::min<size_t>((size_t)n, room); if (k > 0) c->sendq.append(d, k);
    PumpSend(c); return k;
}
int UtpCount() { return (int)g_uconns.size(); }
bool UtpLooksLike(const char* d, int n) { if (n < UHDR) return false; uint8_t b = (uint8_t)d[0]; return (b & 15) == 1 && (b >> 4) <= UT_SYN; }

// ---- WP6 hooks used by the UDP receive loop (engine_core.cpp)
void UtpSetArrivalAge(uint32_t ageUs) { g_arrivalAgeUs = ageUs; }
// Called right after a batch of datagrams was processed: answer every connection that owes an ACK now (a received data packet would otherwise wait for the next UtpTick,
// up to a whole loop pass later; a late ACK inflates the sender's RTT and our echoed delay).
void UtpFlushAcks() {
    for (auto& kv : g_uconns) { UtpConn* c = kv.second; if (c->ackPending && !c->err && c->state == UtpConn::CONNECTED) { SendState(c); g_ackImmediate++; } }
}
void UtpStats(int& mtu4, int& mtu6, int64_t& acks) { mtu4 = g_mtu4; mtu6 = g_mtu6; acks = g_ackImmediate; }
