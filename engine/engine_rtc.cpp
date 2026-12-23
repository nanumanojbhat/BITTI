// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// engine_rtc.cpp - WebTorrent: peers inside web browsers. A ws/wss tracker introduces both sides (offer and answer), a WebRTC data channel
// carries the normal peer protocol. Each open channel is bridged to a local socket pair, so the engine treats a browser like any other peer:
// same hashing, blame, limits and finish line. WebRTC itself (ICE, DTLS, SCTP) and WebSocket come from libdatachannel.
//
// Threads: libdatachannel calls back on its own threads; those only touch Conn queues and the event list under g_mx. The engine thread
// (RtcTick / RtcPump, g_cs held) owns all decisions. One bridge thread moves bytes. g_mx is never held while calling into libdatachannel.
#include "internal.h"
#include "brand.h"
static const std::vector<std::string> kWsTrackers = { "wss://tracker.openwebtorrent.com", "wss://tracker.webtorrent.dev", "wss://tracker.btorrent.xyz" };
const std::vector<std::string>& RtcDefaultTrackers() { return kWsTrackers; }
#undef send   // winshim.h wraps the socket call; the WebRTC classes have methods of the same name
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#ifndef BITTI_RTC
bool RtcAvailable() { return false; }
void RtcTick(u64) {} void RtcPump() {} void RtcStop() {}
#else
#include <fstream>
#include <sstream>
#include <random>
#include <rtc/rtc.hpp>
#include <atomic>
#include <deque>
#include <mutex>
#include <thread>
#ifdef _WIN32
#include <wincrypt.h>
#define poll WSAPoll
#else
#include <poll.h>
#include <dirent.h>
#include <fcntl.h>
#endif
bool RtcAvailable() { return true; }
#if defined(BITTI_ANDROID) && defined(__aarch64__)
// The WebRTC library must resolve names the way the rest of the Android engine does (see dnsshim.h); numeric addresses go to the C library.
#undef getaddrinfo
#undef freeaddrinfo
extern "C" int __real_getaddrinfo(const char*, const char*, const addrinfo*, addrinfo**); extern "C" void __real_freeaddrinfo(addrinfo*);
static std::mutex g_aiMx; static std::set<addrinfo*> g_aiOurs;
extern "C" int __wrap_getaddrinfo(const char* n, const char* s, const addrinfo* h, addrinfo** r) {
    unsigned char b[16]; if (!n || inet_pton(AF_INET, n, b) == 1 || strchr(n, ':')) return __real_getaddrinfo(n, s, h, r);
    int e = bitti_getaddrinfo(n, s, h, r); if (!e && *r) { std::lock_guard<std::mutex> l(g_aiMx); g_aiOurs.insert(*r); } return e;
}
extern "C" void __wrap_freeaddrinfo(addrinfo* a) { bool o; { std::lock_guard<std::mutex> l(g_aiMx); o = g_aiOurs.erase(a) > 0; } if (o) bitti_freeaddrinfo(a); else __real_freeaddrinfo(a); }
#endif
#ifdef TDEBUG_RTC
#define RLOG(...) do { fprintf(stderr, "[rtc %llu] ", (unsigned long long)NowMs()); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } while (0)
#else
#define RLOG(...) do { static const bool on = getenv("BITTI_RTC_LOG") != nullptr; if (on) { fprintf(stderr, "[rtc %llu] ", (unsigned long long)NowMs()); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)
#endif

namespace {
struct Conn {
    std::string offerId, url, toPeer; bytes ih; bool initiator = false; u64 born = 0;
    std::shared_ptr<rtc::PeerConnection> pc; std::shared_ptr<rtc::DataChannel> dc; // set on one thread each, read under mu
    std::mutex mu; std::deque<bytes> in; size_t inOff = 0, inBytes = 0;
    std::atomic<bool> gathered{false}, open{false}, dead{false}; bool sent = false, attached = false;
    SOCKET br = INVALID_SOCKET; bytes out;                                          // bridge thread only (br is set before attached)
};
typedef std::shared_ptr<Conn> ConnP;
struct Event { std::string url; int kind; std::string text; };                     // 0 open, 1 message, 2 closed
struct WsT { std::shared_ptr<rtc::WebSocket> ws; bool up = false; u64 nextTry = 0, since = 0; int fails = 0; std::map<bytes, u64> next; std::set<bytes> joined; };
std::mutex g_mx; std::vector<ConnP> g_conns; std::vector<Event> g_events; std::atomic<bool> g_haveEvents{false};
std::map<std::string, WsT> g_ws; std::thread g_bridge; std::atomic<bool> g_bridgeRun{false}; SOCKET g_wake[2] = { INVALID_SOCKET, INVALID_SOCKET }; std::string g_caFile; bool g_init = false;

void NoBlock(SOCKET s) {
#ifdef _WIN32
    u_long on = 1; ioctlsocket(s, FIONBIO, &on);
#else
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
#endif
}
bool Pair(SOCKET p[2]) {
#ifndef _WIN32
    int f[2]; if (socketpair(AF_UNIX, SOCK_STREAM, 0, f)) return false; p[0] = f[0]; p[1] = f[1];
    if (p[0] >= FD_SETSIZE - 8 && p[1] < p[0]) std::swap(p[0], p[1]); // p[0] is watched with select()
    if (p[0] >= FD_SETSIZE - 8) { closesocket(p[0]); closesocket(p[1]); return false; }
#else // a private loopback connection; the accepted side is checked, so another program cannot slip in
    SOCKET l = socket(AF_INET, SOCK_STREAM, 0); if (l == INVALID_SOCKET) return false; sockaddr_in a = {}, c = {}; a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); int n = sizeof a; BOOL ex = 1;
    setsockopt(l, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (char*)&ex, sizeof ex); p[0] = p[1] = INVALID_SOCKET;
    if (!bind(l, (sockaddr*)&a, sizeof a) && !getsockname(l, (sockaddr*)&a, &n) && !listen(l, 4)) {
        p[1] = socket(AF_INET, SOCK_STREAM, 0); int k = sizeof c, m = sizeof c;
        if (p[1] != INVALID_SOCKET && !connect(p[1], (sockaddr*)&a, sizeof a) && !getsockname(p[1], (sockaddr*)&c, &k)) for (int i = 0; i < 8; i++) {
            sockaddr_in f = {}; m = sizeof f; SOCKET s = accept(l, (sockaddr*)&f, &m); if (s == INVALID_SOCKET) break; if (f.sin_port == c.sin_port && f.sin_addr.s_addr == c.sin_addr.s_addr) { p[0] = s; break; } closesocket(s); }
    }
    closesocket(l); if (p[0] == INVALID_SOCKET) { if (p[1] != INVALID_SOCKET) closesocket(p[1]); return false; }
    BOOL nd = 1; for (int i = 0; i < 2; i++) setsockopt(p[i], IPPROTO_TCP, TCP_NODELAY, (char*)&nd, sizeof nd);
#endif
    NoBlock(p[0]); NoBlock(p[1]); return true;
}
void Wake() { if (g_wake[1] != INVALID_SOCKET) ::send(g_wake[1], "w", 1, MSG_NOSIGNAL); }
bool WouldBlock() {
#ifdef _WIN32
    return WSAGetLastError() == WSAEWOULDBLOCK;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
#endif
}
std::string Bin(const bytes& b) { std::string r; char t[8]; for (unsigned char c : b) { if (c < 0x20 || c >= 0x7f || c == '"' || c == '\\') { snprintf(t, sizeof t, "\\u%04x", c); r += t; } else r += (char)c; } return r; }
std::string Esc(const std::string& s) { std::string r; for (char c : s) { if (c == '\r') r += "\\r"; else if (c == '\n') r += "\\n"; else if (c == '"' || c == '\\') { r += '\\'; r += c; } else if ((unsigned char)c >= 0x20) r += c; } return r; }
bytes Latin(const std::string& u) { bytes r; for (size_t i = 0; i < u.size(); i++) { unsigned char c = u[i]; if (c < 0x80) r += (char)c; else if ((c == 0xC2 || c == 0xC3) && i + 1 < u.size()) r += (char)((c & 3) << 6 | (u[++i] & 0x3F)); else return bytes(); } return r; }
bytes Rand(int n) { static std::random_device rd; bytes b; for (int i = 0; i < n; i++) b += (char)(rd() & 255); return b; }

// Browsers hide their LAN address behind a random "….local" name. Looking it up can block for many seconds and never helps: the browser reaches us and its real address shows then.
std::string NoLocalNames(const std::string& sdp) { std::string r, l; std::istringstream f(sdp); while (std::getline(f, l)) if (!(l.compare(0, 12, "a=candidate:") == 0 && l.find(".local ") != l.npos)) r += l + "\n"; return r; }
// Browsers send a DTLS ClientHello that spans several packets, which Mbed TLS cannot read as a server. So our offer asks to be the DTLS client; as the answering side we are the client anyway.
std::string OfferSdp(std::string s) { size_t k = s.find("a=setup:actpass"); if (k != s.npos) s.replace(k, 15, "a=setup:active"); return s; }
void Drop(const ConnP& c) { c->dead = true; std::shared_ptr<rtc::DataChannel> d; { std::lock_guard<std::mutex> l(c->mu); d = c->dc; } try { if (d) d->close(); if (c->pc) c->pc->close(); } catch (...) {} }

// ---- bridge: data channel <-> socket pair
void BridgeMain() {
    std::vector<char> buf(16384);
    while (g_bridgeRun) {
        std::vector<ConnP> cs; { std::lock_guard<std::mutex> l(g_mx); for (auto& c : g_conns) if (c->attached && c->br != INVALID_SOCKET) cs.push_back(c); }
        std::vector<pollfd> pf(1 + cs.size()); pf[0].fd = g_wake[0]; pf[0].events = POLLIN;
        for (size_t i = 0; i < cs.size(); i++) {
            auto& c = cs[i]; short ev = 0; bool queued; { std::lock_guard<std::mutex> l(c->mu); queued = !c->in.empty(); } if (queued) ev |= POLLOUT;
            size_t room = 0; try { room = c->dc && c->dc->isOpen() ? c->dc->bufferedAmount() : SIZE_MAX; } catch (...) { room = SIZE_MAX; }
            if (room < 768 * 1024) ev |= POLLIN; pf[1 + i].fd = c->br; pf[1 + i].events = ev; pf[1 + i].revents = 0;
        }
        if (poll(pf.data(), (unsigned)pf.size(), cs.empty() ? 500 : 50) < 0) Sleep(5);
        if (pf[0].revents & POLLIN) while (recv(g_wake[0], buf.data(), (int)buf.size(), 0) > 0) {}
        for (size_t i = 0; i < cs.size(); i++) {
            auto& c = cs[i]; bool gone = false;
            if (pf[1 + i].events & POLLOUT) for (;;) { // browser -> engine
                bytes m; size_t off; { std::lock_guard<std::mutex> l(c->mu); if (c->in.empty()) break; m.swap(c->in.front()); off = c->inOff; }
                int k = (int)::send(c->br, m.data() + off, (int)(m.size() - off), MSG_NOSIGNAL); bool block = k < 0 && WouldBlock(); if (k < 0 && !block) { gone = true; break; }
                std::lock_guard<std::mutex> l(c->mu); if (k > 0) { off += k; c->inBytes -= k; } if (off >= m.size()) { c->in.pop_front(); c->inOff = 0; } else { c->in.front().swap(m); c->inOff = off; break; }
            }
            if (!gone && (pf[1 + i].events & POLLIN) && (pf[1 + i].revents & (POLLIN | POLLHUP | POLLERR))) for (int n = 0; n < 32; n++) { // engine -> browser
                int k = (int)recv(c->br, buf.data(), (int)buf.size(), 0); if (k < 0) { if (!WouldBlock()) gone = true; break; } if (k == 0) { gone = true; break; }
                try { c->dc->send(reinterpret_cast<const rtc::byte*>(buf.data()), (size_t)k); if (c->dc->bufferedAmount() >= 768 * 1024) break; } catch (...) { gone = true; break; }
            }
            bool empty; { std::lock_guard<std::mutex> l(c->mu); empty = c->in.empty(); }
            if (gone || (c->dead && empty)) { closesocket(c->br); c->br = INVALID_SOCKET; Drop(c); }
        }
    }
}
void WireChannel(const ConnP& c, std::shared_ptr<rtc::DataChannel> d) {
    { std::lock_guard<std::mutex> l(c->mu); c->dc = d; } std::weak_ptr<Conn> w = c;
    d->onOpen([w] { if (auto c = w.lock()) { c->open = true; g_haveEvents = true; } });
    d->onClosed([w] { if (auto c = w.lock()) { c->dead = true; Wake(); } });
    d->onError([w](std::string) { if (auto c = w.lock()) { c->dead = true; Wake(); } });
    d->onMessage([w](rtc::message_variant m) { auto c = w.lock(); if (!c || c->dead) return; bytes b;
        if (auto* x = std::get_if<rtc::binary>(&m)) b.assign((const char*)x->data(), x->size()); else return; if (b.empty()) return;
        { std::lock_guard<std::mutex> l(c->mu); c->inBytes += b.size(); c->in.push_back(std::move(b)); if (c->inBytes > 24u << 20) c->dead = true; } Wake(); }); // far more than we ever ask for: not a sane peer
    if (d->isOpen()) { c->open = true; g_haveEvents = true; }
}
ConnP NewConn(const std::string& url, const bytes& ih, bool initiator) {
    rtc::Configuration cf; if (!getenv("BITTI_RTC_NOSTUN")) { cf.iceServers.emplace_back("stun:stun.cloudflare.com:3478"); cf.iceServers.emplace_back("stun:stun.l.google.com:19302"); }
    cf.disableAutoNegotiation = true; auto c = std::make_shared<Conn>(); c->url = url; c->ih = ih; c->initiator = initiator; c->born = NowMs(); c->pc = std::make_shared<rtc::PeerConnection>(cf); std::weak_ptr<Conn> w = c;
    c->pc->onGatheringStateChange([w](rtc::PeerConnection::GatheringState s) { if (s == rtc::PeerConnection::GatheringState::Complete) if (auto c = w.lock()) { c->gathered = true; g_haveEvents = true; } });
    c->pc->onStateChange([w](rtc::PeerConnection::State s) { if (s == rtc::PeerConnection::State::Failed || s == rtc::PeerConnection::State::Closed || s == rtc::PeerConnection::State::Disconnected) if (auto c = w.lock()) { c->dead = true; Wake(); } });
    if (!initiator) c->pc->onDataChannel([w](std::shared_ptr<rtc::DataChannel> d) { if (auto c = w.lock()) if (!c->dc) WireChannel(c, d); });
    return c;
}
std::string CaFile() { // certificates that vouch for wss trackers, written once per start
    std::string pem;
#ifdef _WIN32
    if (HCERTSTORE st = CertOpenSystemStoreW(0, L"ROOT")) { PCCERT_CONTEXT x = nullptr; while ((x = CertEnumCertificatesInStore(st, x))) { DWORD n = 0; if (CryptBinaryToStringA(x->pbCertEncoded, x->cbCertEncoded, CRYPT_STRING_BASE64HEADER, nullptr, &n)) { std::string s(n, 0); if (CryptBinaryToStringA(x->pbCertEncoded, x->cbCertEncoded, CRYPT_STRING_BASE64HEADER, &s[0], &n)) pem += s.c_str(); } } CertCloseStore(st, 0); }
#include "roots.inc"
#else
    for (const char* dir : { "/apex/com.android.conscrypt/cacerts", "/system/etc/security/cacerts" }) { if (DIR* d = opendir(dir)) { while (dirent* e = readdir(d)) if (e->d_name[0] != '.') { std::ifstream f(std::string(dir) + "/" + e->d_name); std::stringstream s; s << f.rdbuf(); std::string t = s.str(); size_t a = t.find("-----BEGIN CERTIFICATE-----"), b = t.find("-----END CERTIFICATE-----"); if (a != t.npos && b != t.npos && b > a) pem += t.substr(a, b - a + 25) + "\n"; } closedir(d); } if (!pem.empty()) break; }
    if (pem.empty()) { std::ifstream f("/etc/ssl/certs/ca-certificates.crt"); std::stringstream s; s << f.rdbuf(); pem = s.str(); }
#endif
    std::wstring p = g_dataDir + L"\\ws-roots.pem"; HANDLE f = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); if (f == INVALID_HANDLE_VALUE) return ""; DWORD wr = 0; WriteFile(f, pem.data(), (DWORD)pem.size(), &wr, nullptr); CloseHandle(f);
#ifdef _WIN32
    wchar_t sh[MAX_PATH]; if (GetShortPathNameW(p.c_str(), sh, MAX_PATH)) p = sh; // the TLS library opens the file with an 8-bit path
    return ToUtf8(p);
#else
    std::string u = ToUtf8(p); for (auto& c : u) if (c == '\\') c = '/'; return u;
#endif
}
void Init() {
    if (g_init) return; g_init = true; rtc::InitLogger(getenv("BITTI_RTC_LOG") ? (getenv("BITTI_RTC_LOG")[0] == (char)50 ? rtc::LogLevel::Debug : rtc::LogLevel::Warning) : rtc::LogLevel::None); g_caFile = CaFile();
    if (Pair(g_wake)) { g_bridgeRun = true; g_bridge = std::thread(BridgeMain); }
}
void OpenWs(const std::string& url, WsT& w, u64 now) {
    w.since = now; w.up = false; w.nextTry = now + std::min<u64>(30 * 60000, 20000ULL << std::min(w.fails, 7));
    try {
        rtc::WebSocket::Configuration c; c.connectionTimeout = std::chrono::milliseconds(15000); c.pingInterval = std::chrono::milliseconds(30000); if (!g_caFile.empty()) c.caCertificatePemFile = g_caFile;
        auto s = std::make_shared<rtc::WebSocket>(c); auto ev = [url](int k, std::string t) { std::lock_guard<std::mutex> l(g_mx); if (g_events.size() < 2000) g_events.push_back({ url, k, std::move(t) }); g_haveEvents = true; };
        s->onOpen([ev] { ev(0, ""); }); s->onClosed([ev] { ev(2, ""); }); s->onError([ev](std::string e) { ev(2, e); });
        s->onMessage([ev](rtc::message_variant m) { if (auto* t = std::get_if<std::string>(&m)) ev(1, *t); else { auto& b = std::get<rtc::binary>(m); ev(1, std::string((const char*)b.data(), b.size())); } });
        w.ws = s; s->open(url);
    } catch (const std::exception& e) { RLOG("ws %s: %s", url.c_str(), e.what()); w.ws.reset(); w.fails++; }
}
bool Allowed() { return g_set.XBool("webrtc", true) && !NetProxyActive() && !NetBound() && !NetBlocked(); } // WebRTC would talk around a proxy or a chosen adapter, so it is off with them
Torrent* ByHash(const bytes& ih) { for (auto t : g_torrents) if (t->ih == ih && (t->state == TS_DOWNLOADING || t->state == TS_SEEDING || t->state == TS_METADATA)) return t; return nullptr; }
Tracker* TrackerOf(Torrent* t, const std::string& url) { for (auto& r : t->trackers) if (r.ws && r.url == url) return &r; return nullptr; }
void SendWs(WsT& w, const std::string& s) { try { if (w.ws && w.up) w.ws->send(s); } catch (...) {} }
std::string Head(Torrent* t) { return "{\"action\":\"announce\",\"info_hash\":\"" + Bin(t->ih) + "\",\"peer_id\":\"" + Bin(g_peerId) + "\""; }
void CloseAll() {
    std::vector<ConnP> cs; { std::lock_guard<std::mutex> l(g_mx); cs = g_conns; } for (auto& c : cs) Drop(c); Wake();
    for (auto& kv : g_ws) try { if (kv.second.ws) kv.second.ws->close(); } catch (...) {} g_ws.clear();
}
Addr RemoteOf(const ConnP& c) {
    Addr a; std::string s; try { if (auto r = c->pc->remoteAddress()) s = *r; } catch (...) {} size_t k = s.rfind(':'); if (k == s.npos) return a; std::string h = s.substr(0, k); if (h.size() > 2 && h[0] == '[') h = h.substr(1, h.size() - 2);
    sockaddr_in v4 = {}; sockaddr_in6 v6 = {}; uint16_t port = (uint16_t)atoi(s.c_str() + k + 1); if (inet_pton(AF_INET, h.c_str(), &v4.sin_addr) == 1) { v4.sin_port = htons(port); return Addr::From(v4); }
    if (inet_pton(AF_INET6, h.c_str(), &v6.sin6_addr) == 1) { v6.sin6_port = htons(port); return Addr::From6(v6); } return a;
}
void OnMessage(const std::string& url, WsT& w, const std::string& text) {
    std::map<std::string, std::string> m; if (!WsMessageFields(text, m)) return; bytes ih = Latin(m["info_hash"]); Torrent* t = ih.size() == 20 ? ByHash(ih) : nullptr;
    if (!m["failure reason"].empty()) { if (t) if (Tracker* r = TrackerOf(t, url)) { r->working = false; r->status = FromUtf8(m["failure reason"].substr(0, 120)); r->fails++; } return; }
    if (!t) return; Tracker* r = TrackerOf(t, url); if (!r) return;
    if (!m["offer"].empty()) {
        bytes pid = Latin(m["peer_id"]); if (pid == g_peerId || pid.size() != 20 || (t->state == TS_DOWNLOADING && t->peers.size() >= (size_t)g_set.maxPeersPerTorrent)) return;
        { std::lock_guard<std::mutex> l(g_mx); if (g_conns.size() >= 120) return; int same = 0; for (auto& c : g_conns) if (c->toPeer == pid && c->ih == ih && !c->dead) same++; if (same) return; } // the same browser often knocks through several trackers
        try { auto c = NewConn(url, ih, false); c->offerId = Latin(m["offer_id"]); c->toPeer = pid; { std::lock_guard<std::mutex> l(g_mx); g_conns.push_back(c); }
            c->pc->setRemoteDescription(rtc::Description(NoLocalNames(m["offer"]), "offer")); c->pc->setLocalDescription(rtc::Description::Type::Answer); r->peersGot++; RLOG("offer in, answering"); } catch (const std::exception& e) { RLOG("bad offer: %s", e.what()); }
    } else if (!m["answer"].empty()) {
        bytes id = Latin(m["offer_id"]); ConnP c; { std::lock_guard<std::mutex> l(g_mx); for (auto& x : g_conns) if (x->initiator && x->offerId == id && x->ih == ih && x->toPeer.empty() && !x->dead) c = x; } if (!c) return;
        c->toPeer = Latin(m["peer_id"]); try { c->pc->setRemoteDescription(rtc::Description(NoLocalNames(m["answer"]), "answer")); c->born = NowMs(); r->peersGot++; RLOG("answer in"); } catch (const std::exception& e) { RLOG("bad answer: %s", e.what()); Drop(c); }
    } else if (m.count("complete") || m.count("interval")) {
        if (m.count("complete")) r->seeds = atoi(m["complete"].c_str()); if (m.count("incomplete")) r->leechers = atoi(m["incomplete"].c_str()); r->working = true; r->fails = 0; r->lastOk = NowMs(); r->status = L"Working";
        if (m.count("interval")) { r->interval = std::min(1800, std::max(30, atoi(m["interval"].c_str()))); }
    }
}
}

// called on every engine pass: cheap unless something happened
void RtcPump() {
    if (!g_init || !g_haveEvents.exchange(false)) return;
    std::vector<Event> ev; { std::lock_guard<std::mutex> l(g_mx); ev.swap(g_events); }
    for (auto& e : ev) { auto it = g_ws.find(e.url); if (it == g_ws.end()) continue; WsT& w = it->second;
        if (e.kind == 0) { w.up = true; w.fails = 0; w.next.clear(); w.joined.clear(); RLOG("ws up %s", e.url.c_str()); }
        else if (e.kind == 1) OnMessage(e.url, w, e.text);
        else if (w.ws) { RLOG("ws down %s %s", e.url.c_str(), e.text.c_str()); if (!w.up) w.fails++; w.up = false; w.ws.reset(); for (auto t : g_torrents) if (Tracker* r = TrackerOf(t, e.url)) { r->working = false; r->fails++; r->status = L"Not reachable"; } }
    }
    std::vector<ConnP> cs; { std::lock_guard<std::mutex> l(g_mx); cs = g_conns; }
    for (auto& c : cs) {
        if (c->dead) continue;
        if (!c->initiator && c->gathered && !c->sent) { // our answer is ready
            c->sent = true; auto it = g_ws.find(c->url); Torrent* t = ByHash(c->ih); auto d = c->pc->localDescription(); if (it == g_ws.end() || !t || !d) { Drop(c); continue; }
            SendWs(it->second, Head(t) + ",\"to_peer_id\":\"" + Bin(c->toPeer) + "\",\"offer_id\":\"" + Bin(c->offerId) + "\",\"answer\":{\"type\":\"answer\",\"sdp\":\"" + Esc(std::string(*d)) + "\"}}");
        }
        if (c->open && !c->attached) { // hand the channel to the engine as a connected peer
            Torrent* t = ByHash(c->ih); SOCKET p[2]; Addr a = RemoteOf(c); if (!t || !Pair(p)) { Drop(c); continue; }
            if (!RtcAttachPeer(t, p[0], a)) { closesocket(p[0]); closesocket(p[1]); Drop(c); continue; }
            { std::lock_guard<std::mutex> l(g_mx); c->br = p[1]; c->attached = true; } Wake(); RLOG("peer connected %s", ToUtf8(a.str()).c_str());
        }
    }
}

// once per second
void RtcTick(u64 now) {
    bool on = Allowed(); static bool was = false; if (!on) { if (was) CloseAll(); was = false; if (g_init) RtcPump(); return; } was = true;
    // which trackers are needed: a few torrents at a time, downloads first
    std::vector<Torrent*> ts; for (auto t : g_torrents) if (ByHash(t->ih) == t && !t->v2) ts.push_back(t);
    std::stable_sort(ts.begin(), ts.end(), [](Torrent* a, Torrent* b) { return (a->state != TS_SEEDING) > (b->state != TS_SEEDING); }); if (ts.size() > 12) ts.resize(12);
    std::set<std::string> need; static const char* only = getenv("BITTI_WS_TRACKER");
    for (auto t : ts) {
        if (only && !TrackerOf(t, only)) { Tracker r; r.url = only; r.ws = r.manual = true; t->trackers.push_back(r); }
        if (!only && g_set.addPublicTrackers && !t->isPrivate) for (auto& u : kWsTrackers) if (!TrackerOf(t, u)) { Tracker r; r.url = u; r.ws = r.isDefault = true; t->trackers.push_back(r); }
        int n = 0; for (auto& r : t->trackers) if (r.ws && n < 5) { need.insert(r.url); n++; }
    }
    if (need.empty() && g_ws.empty() && !g_init) return; Init(); static bool psa = false; (void)psa;
    for (auto it = g_ws.begin(); it != g_ws.end();) if (!need.count(it->first)) { try { if (it->second.ws) it->second.ws->close(); } catch (...) {} it = g_ws.erase(it); } else ++it;
    for (auto& u : need) { WsT& w = g_ws[u]; if (!w.ws && now >= w.nextTry) OpenWs(u, w, now); else if (w.ws && !w.up && now - w.since > 25000) { try { w.ws->close(); } catch (...) {} w.ws.reset(); w.fails++; } }
    // forget finished connections; free offers nobody took
    std::vector<ConnP> gone; int pending = 0; { std::lock_guard<std::mutex> l(g_mx); for (auto it = g_conns.begin(); it != g_conns.end();) { auto& c = *it; bool late = !c->attached && now - c->born > (c->initiator && c->toPeer.empty() ? 50000u : 40000u); if (late || (c->dead && (!c->attached || c->br == INVALID_SOCKET))) { gone.push_back(c); it = g_conns.erase(it); } else { if (!c->attached) pending++; ++it; } } }
    for (auto& c : gone) Drop(c);
    for (auto t : ts) {
        int rtcPeers = 0; for (auto p : t->peers) if (p->rtc && !p->dead) rtcPeers++; int n = 0;
        for (auto& r : t->trackers) {
            if (!r.ws || n++ >= 5) continue; auto it = g_ws.find(r.url); if (it == g_ws.end()) continue; WsT& w = it->second; if (!w.up) { if (w.ws && !r.fails) r.status = L"Connecting\x2026"; continue; }
            // offers prepared for this announce
            std::vector<ConnP> mine; { std::lock_guard<std::mutex> l(g_mx); for (auto& c : g_conns) if (c->initiator && !c->sent && !c->dead && c->url == r.url && c->ih == t->ih) mine.push_back(c); }
            u64& nx = w.next[t->ih]; if (r.next == 0) { nx = 0; r.next = now + 120000; }
            if (mine.empty() && now >= nx) {
                int want = t->state == TS_SEEDING ? 2 : 4; if (rtcPeers >= 20 || pending >= 60) want = 0; nx = now + 15000;
                for (int i = 0; i < want; i++) try { auto c = NewConn(r.url, t->ih, true); c->offerId = Rand(20); { std::lock_guard<std::mutex> l(g_mx); g_conns.push_back(c); } WireChannel(c, c->pc->createDataChannel(ToHex(Rand(20)))); c->pc->setLocalDescription(rtc::Description::Type::Offer); pending++; mine.push_back(c); } catch (const std::exception& e) { RLOG("offer: %s", e.what()); }
                if (!mine.empty()) continue;
            }
            bool ready = !mine.empty(); for (auto& c : mine) if (!c->gathered && now - c->born < 4000) ready = false;
            if (!ready && !(mine.empty() && nx == now + 15000)) continue;
            std::string of; int cnt = 0; for (auto& c : mine) { c->sent = true; auto d = c->pc->localDescription(); if (!d) { Drop(c); continue; } if (cnt++) of += ','; of += "{\"offer_id\":\"" + Bin(c->offerId) + "\",\"offer\":{\"type\":\"offer\",\"sdp\":\"" + Esc(OfferSdp(std::string(*d))) + "\"}}"; }
            int64_t left = t->hasMeta ? std::max<int64_t>(0, (int64_t)t->wantedMissing * t->pieceLen) : 1; bool first = w.joined.insert(t->ih).second;
            SendWs(w, Head(t) + ",\"uploaded\":" + std::to_string((long long)t->sessUp) + ",\"downloaded\":" + std::to_string((long long)t->sessDown) + ",\"left\":" + std::to_string((long long)(t->state == TS_SEEDING ? 0 : left)) + (first ? ",\"event\":\"started\"" : "") + ",\"numwant\":" + std::to_string(cnt) + ",\"offers\":[" + of + "]}");
            RLOG("announce %s offers=%d", r.url.c_str(), cnt); nx = now + (u64)std::max(60, std::min(r.interval, rtcPeers ? 600 : 120)) * 1000; r.next = nx;
        }
    }
    // leave swarms that were paused or removed
    for (auto& kv : g_ws) for (auto it = kv.second.joined.begin(); it != kv.second.joined.end();) if (!ByHash(*it)) { SendWs(kv.second, "{\"action\":\"announce\",\"event\":\"stopped\",\"info_hash\":\"" + Bin(*it) + "\",\"peer_id\":\"" + Bin(g_peerId) + "\",\"numwant\":0,\"offers\":[]}"); kv.second.next.erase(*it); it = kv.second.joined.erase(it); } else ++it;
    RtcPump();
}
void RtcStop() {
    if (!g_init) return; CloseAll(); g_bridgeRun = false; Wake(); if (g_bridge.joinable()) g_bridge.join(); { std::lock_guard<std::mutex> l(g_mx); g_conns.clear(); }
    try { rtc::Cleanup().wait_for(std::chrono::seconds(3)); } catch (...) {} for (auto& s : g_wake) if (s != INVALID_SOCKET) { closesocket(s); s = INVALID_SOCKET; } g_init = false;
}
#endif
