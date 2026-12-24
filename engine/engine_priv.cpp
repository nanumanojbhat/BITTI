// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// engine_priv.cpp - privacy layer: SOCKS5 / HTTP proxy, adapter ("VPN") binding, kill switch, leak test,
// and a self-contained HTTP(S) client used whenever a proxy or an adapter binding must be honoured.
#include "internal.h"
#include "brand.h"
#ifdef _WIN32
#include <iphlpapi.h>
#include <wincrypt.h>
#define SECURITY_WIN32
#include <security.h>
#include <schannel.h>
#else
#include <ifaddrs.h>
#include <net/if.h>
#endif

// ------------------------------------------------------------------ secrets at rest
std::string ProtectStr(const std::string& in) {
    if (in.empty()) return "";
#ifdef _WIN32
    DATA_BLOB a = { (DWORD)in.size(), (BYTE*)in.data() }, b = {};
    if (CryptProtectData(&a, L"BITTI", nullptr, nullptr, nullptr, 0, &b)) { std::string o = "dp:" + ToHex(bytes((char*)b.pbData, b.cbData)); LocalFree(b.pbData); return o; }
#endif
    return "pl:" + ToHex(in);
}
std::string UnprotectStr(const std::string& in) {
    if (in.size() < 3) return "";
    bytes raw; if (!FromHex(in.substr(3), raw)) return "";
    if (in.compare(0, 3, "pl:") == 0) return raw;
#ifdef _WIN32
    if (in.compare(0, 3, "dp:") == 0) { DATA_BLOB a = { (DWORD)raw.size(), (BYTE*)raw.data() }, b = {}; if (CryptUnprotectData(&a, nullptr, nullptr, nullptr, nullptr, 0, &b)) { std::string o((char*)b.pbData, b.cbData); LocalFree(b.pbData); return o; } }
#endif
    return "";
}

// ------------------------------------------------------------------ adapters
std::vector<NetAdapter> NetListAdapters() {
    std::vector<NetAdapter> out;
#ifdef _WIN32
    ULONG sz = 32768; std::vector<uint8_t> buf(sz);
    ULONG rc = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, (IP_ADAPTER_ADDRESSES*)buf.data(), &sz);
    if (rc == ERROR_BUFFER_OVERFLOW) { buf.resize(sz); rc = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, (IP_ADAPTER_ADDRESSES*)buf.data(), &sz); }
    if (rc != NO_ERROR) return out;
    for (IP_ADAPTER_ADDRESSES* a = (IP_ADAPTER_ADDRESSES*)buf.data(); a; a = a->Next) {
        if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        NetAdapter n; n.name = a->FriendlyName ? a->FriendlyName : L""; n.desc = a->Description ? a->Description : L""; n.guid = FromUtf8(a->AdapterName ? a->AdapterName : "");
        n.up = a->OperStatus == IfOperStatusUp; n.tunnel = a->IfType == IF_TYPE_TUNNEL || a->IfType == 53 /*virtual*/ || n.desc.find(L"TAP") != std::wstring::npos || n.desc.find(L"WireGuard") != std::wstring::npos || n.desc.find(L"VPN") != std::wstring::npos || n.name.find(L"VPN") != std::wstring::npos;
        for (IP_ADAPTER_UNICAST_ADDRESS* u = a->FirstUnicastAddress; u; u = u->Next) {
            if (u->Address.lpSockaddr->sa_family == AF_INET) { sockaddr_in sa = *(sockaddr_in*)u->Address.lpSockaddr; uint32_t ip = ntohl(sa.sin_addr.s_addr); if ((ip >> 16) == 0xA9FE) continue; if (!n.has4) { n.a4 = sa; n.has4 = true; } }
            else if (u->Address.lpSockaddr->sa_family == AF_INET6) { sockaddr_in6 s6 = *(sockaddr_in6*)u->Address.lpSockaddr; const uint8_t* b = (const uint8_t*)&s6.sin6_addr; if (b[0] == 0xFE && (b[1] & 0xC0) == 0x80) continue; if (!n.has6) { n.a6 = s6; n.has6 = true; } }
        }
        out.push_back(n);
    }
#else
    ifaddrs* ifa = nullptr; if (getifaddrs(&ifa) != 0) return out;
    for (ifaddrs* p = ifa; p; p = p->ifa_next) {
        if (!p->ifa_addr || !p->ifa_name) continue;
        std::wstring nm = FromUtf8(p->ifa_name); NetAdapter* n = nullptr;
        for (auto& e : out) if (e.name == nm) n = &e;
        if (!n) { out.push_back(NetAdapter()); n = &out.back(); n->name = nm; n->desc = nm; n->guid = nm; n->up = (p->ifa_flags & IFF_UP) != 0; }
        if (p->ifa_addr->sa_family == AF_INET && !n->has4) { n->a4 = *(sockaddr_in*)p->ifa_addr; n->has4 = true; }
        else if (p->ifa_addr->sa_family == AF_INET6 && !n->has6) { sockaddr_in6 s6 = *(sockaddr_in6*)p->ifa_addr; const uint8_t* b = (const uint8_t*)&s6.sin6_addr; if (!(b[0] == 0xFE && (b[1] & 0xC0) == 0x80)) { n->a6 = s6; n->has6 = true; } }
    }
    freeifaddrs(ifa);
#endif
    return out;
}

// ------------------------------------------------------------------ state
static CRITICAL_SECTION g_ncs; static bool g_ncsInit = false;
static struct NetState {
    int proxyType = 0; std::string pxHost; int pxPort = 0; std::string user, pass; bool peers = true, trackers = true, strict = true;
    sockaddr_storage pxAddr = {}; int pxLen = 0; bool pxResolved = false; bool pxIs6 = false;
    std::wstring bindName; bool kill = true; bool adapterOk = true; bool haveAdapter = false; NetAdapter ad; std::wstring status;
    bool blocked = false, hold = false; // hold: Android start-up, nothing may leave before the app has sent its VPN / proxy settings
    bool pxBusy = false, pxFresh = false; u64 pxNext = 0;
    // SOCKS5 UDP ASSOCIATE: one control TCP connection per association; its BND endpoint relays every datagram (DHT, uTP, UDP trackers).
    bool udpOn = true, udpReady = false, udpBusy = false; SOCKET udpCtl = INVALID_SOCKET; sockaddr_storage relay = {}; int relayLen = 0; u64 udpNext = 0; bool udpDirty = false; // association state changed: reopen/close the UDP socket on the next poll
} N;
static void NLock() { if (!g_ncsInit) { InitializeCriticalSection(&g_ncs); g_ncsInit = true; } EnterCriticalSection(&g_ncs); }
static void NUnlock() { LeaveCriticalSection(&g_ncs); }
struct NGuard { NGuard() { NLock(); } ~NGuard() { NUnlock(); } };
static void UdpTeardown(); // SOCKS5 UDP association (defined below)
static bool g_dohOk = false; // DoH-by-IP fallback permitted (same gate as DnsSetFallback: on, online, not bound, not proxied)
bool NetDohFallbackOn() { return g_dohOk; }

static bool CIFind(const std::wstring& hay, const std::wstring& needle) {
    if (needle.empty()) return false;
    std::wstring a = hay, b = needle; for (auto& c : a) c = (wchar_t)towlower(c); for (auto& c : b) c = (wchar_t)towlower(c); return a.find(b) != std::wstring::npos;
}
// Android names the VPN with the addresses it was given: "tun0#<connection>=10.8.0.2,fd00::2". An app may not list interfaces there, so each address is
// tested by binding to it, which the kernel refuses the moment the VPN is gone. A new connection has a new number, so a reconnect always re-binds.
static bool PickGiven(const std::wstring& want, NetAdapter& out) {
    size_t eq = want.find(L'='); std::wstring nm = want.substr(0, eq), l = want.substr(eq + 1) + L","; out = NetAdapter(); out.guid = want; out.name = nm.substr(0, nm.find(L'#')); out.desc = out.name; out.up = out.tunnel = true;
    for (size_t p = 0, q; (q = l.find(L',', p)) != std::wstring::npos; p = q + 1) {
        std::string a = ToUtf8(l.substr(p, q - p)); if (a.empty()) continue; sockaddr_in s4 = {}; sockaddr_in6 s6 = {}; bool v6 = a.find(':') != std::string::npos;
        if (v6 ? out.has6 || inet_pton(AF_INET6, a.c_str(), &s6.sin6_addr) != 1 : out.has4 || inet_pton(AF_INET, a.c_str(), &s4.sin_addr) != 1) continue;
        SOCKET s = socket(v6 ? AF_INET6 : AF_INET, SOCK_DGRAM, IPPROTO_UDP); if (s == INVALID_SOCKET) continue; s4.sin_family = AF_INET; s6.sin6_family = AF_INET6;
        bool ok = v6 ? bind(s, (sockaddr*)&s6, sizeof s6) == 0 : bind(s, (sockaddr*)&s4, sizeof s4) == 0; closesocket(s); if (!ok) continue;
        if (v6) { out.a6 = s6; out.has6 = true; } else { out.a4 = s4; out.has4 = true; }
    }
    return out.has4 || out.has6;
}
static bool PickAdapter(const std::wstring& want, NetAdapter& out) {
    if (want.find(L'=') != std::wstring::npos) return PickGiven(want, out);
    auto all = NetListAdapters();
    for (auto& a : all) if (_wcsicmp(a.name.c_str(), want.c_str()) == 0 || _wcsicmp(a.guid.c_str(), want.c_str()) == 0) { if (a.up && (a.has4 || a.has6)) { out = a; return true; } }
    for (auto& a : all) if ((CIFind(a.name, want) || CIFind(a.desc, want)) && a.up && (a.has4 || a.has6)) { out = a; return true; }
    return false;
}
// an address is taken at once; a name is looked up on its own thread, because this runs while the engine lock is held and a lookup can take many seconds
struct PxJob { std::string host; int port; };
static bool LookupProxy(const std::string& host, int port, int flags, sockaddr_storage& sa, int& len, bool& is6) {
    addrinfo hints = {}, *res = nullptr; hints.ai_socktype = SOCK_STREAM; hints.ai_family = AF_UNSPEC; hints.ai_flags = flags;
    if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) return false;
    memset(&sa, 0, sizeof sa); memcpy(&sa, res->ai_addr, res->ai_addrlen); len = (int)res->ai_addrlen; is6 = res->ai_family == AF_INET6; freeaddrinfo(res); return true;
}
static DWORD WINAPI ProxyThread(LPVOID arg) {
    PxJob* j = (PxJob*)arg; sockaddr_storage sa; int len = 0; bool is6 = false, ok = LookupProxy(j->host, j->port, 0, sa, len, is6);
    { NGuard g; N.pxBusy = false; N.pxNext = NowMs() + 10000; if (ok && N.pxHost == j->host && N.pxPort == j->port) { N.pxAddr = sa; N.pxLen = len; N.pxIs6 = is6; N.pxResolved = N.pxFresh = true; } }
    delete j; return 0;
}
static void ResolveProxy() {
    N.pxResolved = false; if (N.proxyType == 0 || N.pxHost.empty()) return;
    unsigned char lit[16]; bool num = inet_pton(AF_INET, N.pxHost.c_str(), lit) == 1 || inet_pton(AF_INET6, N.pxHost.c_str(), lit) == 1;
    if (num) { N.pxResolved = LookupProxy(N.pxHost, N.pxPort, AI_NUMERICHOST, N.pxAddr, N.pxLen, N.pxIs6); return; }
    if (N.pxBusy || NowMs() < N.pxNext) return; N.pxBusy = true;
    HANDLE h = CreateThread(nullptr, 256 * 1024, ProxyThread, new PxJob{ N.pxHost, N.pxPort }, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr); if (h) CloseHandle(h); else N.pxBusy = false;
}

// returns true when the visible network configuration changed (caller re-opens sockets)
bool NetApply(const Settings& s) {
    NGuard g;
    std::string h = ToUtf8(s.proxyHost); bool pxChanged = N.proxyType != s.proxyType || N.pxHost != h || N.pxPort != s.proxyPort;
    N.proxyType = s.proxyType; N.pxHost = h; N.pxPort = s.proxyPort; N.user = ToUtf8(s.proxyUser); N.pass = ToUtf8(s.proxyPass);
    N.peers = s.proxyPeers; N.trackers = s.proxyTrackers; N.strict = s.proxyStrict; N.kill = s.killSwitch; N.udpOn = s.XBool("proxyUdp", true);
    if (pxChanged) { UdpTeardown(); N.udpNext = 0; } // a changed proxy invalidates any live association
    bool bindChanged = N.bindName != s.bindAdapter; N.bindName = s.bindAdapter;
    if (pxChanged) N.pxNext = 0; if (pxChanged || (N.proxyType && !N.pxResolved)) ResolveProxy(); bool fresh = N.pxFresh; N.pxFresh = false; bool wasBlocked = N.blocked;
    NetAdapter old = N.ad; bool had = N.haveAdapter;
    if (!N.bindName.empty()) { N.haveAdapter = PickAdapter(N.bindName, N.ad); } else { N.haveAdapter = false; N.ad = NetAdapter(); }
    N.adapterOk = N.bindName.empty() || N.haveAdapter;
    N.blocked = N.hold || !N.bindName.empty() && !N.haveAdapter && N.kill || (N.proxyType && N.peers && !N.pxResolved && N.kill);
    N.status = N.bindName.empty() ? (N.proxyType ? L"Proxy active" : L"Direct (no binding)") : N.haveAdapter ? L"Bound to " + N.ad.name : (N.kill ? L"Kill switch: adapter \"" + N.bindName.substr(0, N.bindName.find_first_of(L"#=")) + L"\" is not available - all transfers stopped" : L"Adapter missing - sending unbound");
    bool addrChanged = had != N.haveAdapter || (N.haveAdapter && (memcmp(&old.a4, &N.ad.a4, sizeof old.a4) != 0 || memcmp(&old.a6, &N.ad.a6, sizeof old.a6) != 0));
    if (addrChanged || bindChanged) { UdpTeardown(); N.udpNext = 0; } // the association belongs to the old route
    if (N.proxyType && !N.pxResolved && N.bindName.empty()) N.status = L"Looking for the proxy \x2014 " + std::wstring(N.kill ? L"transfers wait until it is found" : L"no answer yet");
    bool dohOk = s.XBool("dns_fallback", true) && !s.XBool("offline", false) && N.bindName.empty() && !(N.proxyType && !N.pxHost.empty());
    DnsSetFallback(dohOk); g_dohOk = dohOk; // public DNS would go around a VPN binding or a proxy
    return pxChanged || bindChanged || addrChanged || fresh || wasBlocked != N.blocked;
}
void NetHold(bool on) { NGuard g; N.hold = on; if (on) N.blocked = true; }
bool NetPoll() { // once a second; true when the adapter address changed or appeared/vanished, or the SOCKS5 UDP association came up or dropped
    Settings s; bool dirty; { NGuard g; dirty = N.udpDirty; N.udpDirty = false; if (!dirty && N.bindName.empty() && !N.pxFresh && !(N.proxyType && !N.pxResolved)) return false; }
    { Lock l; s = g_set; } bool r = NetApply(s); return r || dirty;
}
bool NetBlocked() { NGuard g; return N.blocked; }
std::wstring NetStatusText() { NGuard g; return N.status; }
bool NetProxyActive() { NGuard g; return N.proxyType != 0 && !N.pxHost.empty(); }
bool NetProxyPeers() { NGuard g; return N.proxyType != 0 && N.peers && !N.pxHost.empty(); }
bool NetProxyTrackers() { NGuard g; return N.proxyType != 0 && N.trackers && !N.pxHost.empty(); }
bool NetUdpAllowed() { NGuard g; return !(N.proxyType != 0 && N.strict && !N.pxHost.empty()); } // UDP on the DIRECT route; a live SOCKS5 association is a separate question (NetProxyUdpReady)
bool NetHostile() { NGuard g; return !N.bindName.empty() || (N.proxyType != 0 && !N.pxHost.empty()); } // the user set up a VPN binding or proxy: treat the path as watched, lead with encryption
bool NetIncomingAllowed() { return NetUdpAllowed(); }
bool NetBound() { NGuard g; return !N.bindName.empty(); }
bool NetOwnHttpNeeded() { NGuard g; return !N.bindName.empty() || (N.proxyType != 0 && N.trackers && !N.pxHost.empty()); }

bool NetBindLocal(SOCKET s, bool v6) {
    NGuard g; if (N.bindName.empty()) return true;
    if (!N.haveAdapter) return !N.kill; // kill switch off: fall back to the normal route
    if (v6) { if (!N.ad.has6) return false; sockaddr_in6 a = N.ad.a6; a.sin6_port = 0; return bind(s, (sockaddr*)&a, sizeof a) == 0; }
    if (!N.ad.has4) return false; sockaddr_in a = N.ad.a4; a.sin_port = 0; return bind(s, (sockaddr*)&a, sizeof a) == 0;
}
// listen / udp socket address: the adapter's own address when bound, INADDR_ANY otherwise
void NetListenAddr4(sockaddr_in& sa) { NGuard g; if (!N.bindName.empty() && N.haveAdapter && N.ad.has4) { u_short p = sa.sin_port; sa = N.ad.a4; sa.sin_port = p; } }
bool NetListenAddr6(sockaddr_in6& sa) { NGuard g; if (N.bindName.empty()) return true; if (!N.haveAdapter || !N.ad.has6) return false; u_short p = sa.sin6_port; sa = N.ad.a6; sa.sin6_port = p; return true; }
bool NetBoundHas6() { NGuard g; return N.bindName.empty() || (N.haveAdapter && N.ad.has6); }

// proxy endpoint for non-blocking peer connects
bool NetProxyEndpoint(sockaddr_storage& sa, int& len, bool& is6) { NGuard g; if (!N.pxResolved) return false; sa = N.pxAddr; len = N.pxLen; is6 = N.pxIs6; return true; }

// ------------------------------------------------------------------ SOCKS5 / HTTP CONNECT: non-blocking state machine for peers
// p->px: 1 = SOCKS5 greeting sent, 2 = auth sent, 3 = request sent, 4 = HTTP CONNECT sent. Output is queued into p->outbuf.
static void BuildSocksRequest(const Addr& a, bytes& o) {
    o.append("\x05\x01\x00", 3); if (a.is6) { o += '\x04'; o.append((const char*)a.ip6, 16); } else { o += '\x01'; PutU32(o, a.ip); } PutU16(o, a.port);
}
static std::string B64(const std::string& s) { static const char* T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"; std::string o; size_t i = 0; for (; i + 2 < s.size(); i += 3) { uint32_t v = (uint8_t)s[i] << 16 | (uint8_t)s[i+1] << 8 | (uint8_t)s[i+2]; o += T[v >> 18]; o += T[(v >> 12) & 63]; o += T[(v >> 6) & 63]; o += T[v & 63]; } if (i + 1 == s.size()) { uint32_t v = (uint8_t)s[i] << 16; o += T[v >> 18]; o += T[(v >> 12) & 63]; o += "=="; } else if (i + 2 == s.size()) { uint32_t v = (uint8_t)s[i] << 16 | (uint8_t)s[i+1] << 8; o += T[v >> 18]; o += T[(v >> 12) & 63]; o += T[(v >> 6) & 63]; o += '='; } return o; }
static std::string HostPort(const Addr& a) { char b[64] = {}; if (a.is6) { inet_ntop(AF_INET6, (void*)a.ip6, b, sizeof b); return std::string("[") + b + "]:" + std::to_string(a.port); } snprintf(b, sizeof b, "%u.%u.%u.%u:%u", a.ip >> 24, (a.ip >> 16) & 255, (a.ip >> 8) & 255, a.ip & 255, a.port); return b; }

void ProxyBegin(Peer* p) {
    NGuard g; if (getenv("TDEBUG")) fprintf(stderr, "proxy begin type=%d\n", N.proxyType);
    if (N.proxyType == 1) { bool au = !N.user.empty(); p->outbuf += '\x05'; p->outbuf += '\x01'; p->outbuf += au ? '\x02' : '\x00'; p->px = 1; }
    else { std::string hp = HostPort(p->addr); std::string r = "CONNECT " + hp + " HTTP/1.1\r\nHost: " + hp + "\r\n"; if (!N.user.empty()) r += "Proxy-Authorization: Basic " + B64(N.user + ":" + N.pass) + "\r\n"; r += "\r\n"; p->outbuf += r; p->px = 4; }
    p->pxIn.clear();
}
// returns 1 = tunnel ready, 0 = need more data, -1 = failure
int ProxyFeed(Peer* p, const char* d, int n) {
    NGuard g; p->pxIn.append(d, n); bytes& b = p->pxIn;
    if (p->px == 1) {
        if (b.size() < 2) return 0; if ((uint8_t)b[0] != 5) return -1; uint8_t m = (uint8_t)b[1]; b.erase(0, 2);
        if (m == 0xFF) return -1;
        if (m == 2) { if (N.user.size() > 255 || N.pass.size() > 255) return -1; p->outbuf += '\x01'; p->outbuf += (char)N.user.size(); p->outbuf += N.user; p->outbuf += (char)N.pass.size(); p->outbuf += N.pass; p->px = 2; }
        else if (m == 0) { BuildSocksRequest(p->addr, p->outbuf); p->px = 3; }
        else return -1;
        return b.empty() ? 0 : ProxyFeedRest(p);
    }
    return ProxyFeedRest(p);
}
int ProxyFeedRest(Peer* p) { // internal continuation (state machine on already-buffered bytes)
    bytes& b = p->pxIn;
    for (;;) {
        if (p->px == 2) { if (b.size() < 2) return 0; if (b[1] != 0) return -1; b.erase(0, 2); BuildSocksRequest(p->addr, p->outbuf); p->px = 3; continue; }
        if (p->px == 3) {
            if (b.size() < 5) return 0; if ((uint8_t)b[0] != 5 || b[1] != 0) return -1;
            size_t need = 4 + (b[3] == 1 ? 4 : b[3] == 4 ? 16 : b[3] == 3 ? 1 + (uint8_t)b[4] : 0) + 2; if (b[3] != 1 && b[3] != 4 && b[3] != 3) return -1;
            if (b.size() < need) return 0; b.erase(0, need); p->px = 0; return 1;
        }
        if (p->px == 4) {
            size_t e = b.find("\r\n\r\n"); if (e == std::string::npos) return b.size() > 8192 ? -1 : 0;
            bool ok = b.compare(0, 9, "HTTP/1.1 ") == 0 || b.compare(0, 9, "HTTP/1.0 ") == 0; ok = ok && b.size() > 12 && b[9] == '2'; b.erase(0, e + 4); if (!ok) return -1; p->px = 0; return 1;
        }
        return -1;
    }
}

// ------------------------------------------------------------------ blocking connect (threads): bound + proxied
static bool SendAll(SOCKET s, const void* d, size_t n) { const char* c = (const char*)d; while (n) { int k = send(s, c, (int)n, 0); if (k <= 0) return false; c += k; n -= k; } return true; }
static bool RecvN(SOCKET s, void* d, size_t n) { char* c = (char*)d; while (n) { int k = recv(s, c, (int)n, 0); if (k <= 0) return false; c += k; n -= k; } return true; }
static bool WaitConnect(SOCKET s, int ms) {
#ifdef _WIN32 // WSAPoll keeps quiet about refused connections before Windows 10 2004
    fd_set w, e; FD_ZERO(&w); FD_ZERO(&e); FD_SET(s, &w); FD_SET(s, &e); timeval tv = { ms / 1000, (ms % 1000) * 1000 }; return select(0, nullptr, &w, &e, &tv) > 0;
#else
    return WaitSocket(s, true, ms);
#endif
}
static SOCKET RawConnect(const sockaddr* sa, int len, int timeoutMs, bool bindLocal, std::wstring& err) {
    SOCKET s = socket(sa->sa_family, SOCK_STREAM, IPPROTO_TCP); if (s == INVALID_SOCKET) { err = L"Socket failed"; return INVALID_SOCKET; }
    if (bindLocal && !NetBindLocal(s, sa->sa_family == AF_INET6)) { closesocket(s); err = L"Bound adapter has no address for this IP family"; return INVALID_SOCKET; }
    SetRcvTimeout(s, timeoutMs);
#ifdef _WIN32
    DWORD t = timeoutMs; setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (char*)&t, sizeof t);
#endif
    u_long nb = 1; ioctlsocket(s, FIONBIO, &nb);
    int r = connect(s, sa, len);
    if (r != 0) {
        if (!WaitConnect(s, timeoutMs)) { closesocket(s); err = L"Connection timed out"; return INVALID_SOCKET; }
        int so = 0; socklen_t sl = sizeof so; getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&so, &sl); if (so) { closesocket(s); err = L"Connection refused"; return INVALID_SOCKET; }
    }
    nb = 0; ioctlsocket(s, FIONBIO, &nb); return s;
}
// host may be a name: with a proxy the proxy resolves it (no DNS leak); without, we resolve locally
SOCKET NetConnectHost(const std::string& host, int port, int timeoutMs, std::wstring& err, bool viaProxy) {
    if (NetBlocked()) { err = L"Blocked: bound network adapter is down"; return INVALID_SOCKET; }
    bool px; sockaddr_storage pa; int pl = 0; bool p6 = false;
    { NGuard g; px = viaProxy && N.proxyType != 0 && !N.pxHost.empty(); if (px) { if (!N.pxResolved) { err = L"Proxy not reachable"; return INVALID_SOCKET; } pa = N.pxAddr; pl = N.pxLen; p6 = N.pxIs6; } }
    if (!px) {
        addrinfo hints = {}, *res = nullptr; hints.ai_socktype = SOCK_STREAM; hints.ai_family = NetBoundHas6() ? AF_UNSPEC : AF_INET;
        { NGuard g; if (!N.bindName.empty()) hints.ai_family = N.ad.has4 && !N.ad.has6 ? AF_INET : (N.ad.has6 && !N.ad.has4 ? AF_INET6 : AF_UNSPEC); }
        if (NetLookup(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) { err = L"Host not found"; return INVALID_SOCKET; }
        SOCKET s = INVALID_SOCKET; std::wstring e2;
        for (addrinfo* a = res; a && s == INVALID_SOCKET; a = a->ai_next) s = RawConnect(a->ai_addr, (int)a->ai_addrlen, timeoutMs, true, e2);
        freeaddrinfo(res); if (s == INVALID_SOCKET) err = e2.empty() ? L"Connection failed" : e2; return s;
    }
    SOCKET s = RawConnect((sockaddr*)&pa, pl, timeoutMs, true, err); (void)p6; if (s == INVALID_SOCKET) return s;
    int type; std::string user, pass; { NGuard g; type = N.proxyType; user = N.user; pass = N.pass; }
    if (type == 1) {
        bytes o; o += '\x05'; o += '\x01'; o += user.empty() ? '\x00' : '\x02'; char rep[2];
        if (!SendAll(s, o.data(), o.size()) || !RecvN(s, rep, 2) || rep[0] != 5) { closesocket(s); err = L"SOCKS5 handshake failed"; return INVALID_SOCKET; }
        if ((uint8_t)rep[1] == 2) { bytes a; a += '\x01'; a += (char)user.size(); a += user; a += (char)pass.size(); a += pass; char ar[2]; if (!SendAll(s, a.data(), a.size()) || !RecvN(s, ar, 2) || ar[1] != 0) { closesocket(s); err = L"SOCKS5 login refused"; return INVALID_SOCKET; } }
        else if (rep[1] != 0) { closesocket(s); err = L"SOCKS5 method refused"; return INVALID_SOCKET; }
        bytes q; q.append("\x05\x01\x00\x03", 4); q += (char)std::min<size_t>(host.size(), 255); q += host.substr(0, 255); PutU16(q, (uint16_t)port);
        char hd[4]; if (!SendAll(s, q.data(), q.size()) || !RecvN(s, hd, 4) || hd[0] != 5 || hd[1] != 0) { closesocket(s); err = L"SOCKS5 connect refused"; return INVALID_SOCKET; }
        size_t rest = hd[3] == 1 ? 6 : hd[3] == 4 ? 18 : 0; if (hd[3] == 3) { char l; if (!RecvN(s, &l, 1)) { closesocket(s); err = L"SOCKS5 error"; return INVALID_SOCKET; } rest = (uint8_t)l + 2; }
        char junk[300]; if (rest > sizeof junk || !RecvN(s, junk, rest)) { closesocket(s); err = L"SOCKS5 error"; return INVALID_SOCKET; }
    } else {
        std::string hp = host + ":" + std::to_string(port), r = "CONNECT " + hp + " HTTP/1.1\r\nHost: " + hp + "\r\n"; if (!user.empty()) r += "Proxy-Authorization: Basic " + B64(user + ":" + pass) + "\r\n"; r += "\r\n";
        std::string resp; if (!SendAll(s, r.data(), r.size())) { closesocket(s); err = L"Proxy error"; return INVALID_SOCKET; }
        char c; while (resp.size() < 8192 && resp.find("\r\n\r\n") == std::string::npos) { if (recv(s, &c, 1, 0) <= 0) break; resp += c; }
        if (resp.size() < 12 || resp[9] != '2') { closesocket(s); err = L"Proxy refused the tunnel"; return INVALID_SOCKET; }
    }
    return s;
}

// ------------------------------------------------------------------ SOCKS5 UDP ASSOCIATE
// A SOCKS5 proxy relays UDP only through a live association: open a TCP control connection, send CMD=3, and the reply's BND.ADDR:BND.PORT is the
// relay endpoint. Every datagram is wrapped (RSV RSV FRAG ATYP DST.ADDR DST.PORT DATA) and sent to it; replies arrive wrapped the same way. The
// association lasts exactly as long as the control socket stays open, so we hold it and tear the relay down the moment it drops. It carries the DHT. Peers
// still go through CONNECT (no uTP behind a proxy) and UDP trackers are still skipped: many proxies accept only one client port per association.
// one blocking SOCKS5 greeting + auth + UDP ASSOCIATE on a worker thread; stores the relay endpoint and keeps the control socket open
static DWORD WINAPI UdpAssocThread(LPVOID) {
    sockaddr_storage pa; int pl; std::string user, pass;
    { NGuard g; pa = N.pxAddr; pl = N.pxLen; user = N.user; pass = N.pass; }
    std::wstring err; SOCKET s = RawConnect((sockaddr*)&pa, pl, 10000, true, err);
    bool ok = false; sockaddr_storage relay = {}; int rlen = 0;
    if (s != INVALID_SOCKET) {
        bytes o; o += '\x05'; o += '\x01'; o += user.empty() ? '\x00' : '\x02'; char rep[2];
        if (SendAll(s, o.data(), o.size()) && RecvN(s, rep, 2) && rep[0] == 5) {
            bool authOk = true;
            if ((uint8_t)rep[1] == 2) { bytes a; a += '\x01'; a += (char)user.size(); a += user; a += (char)pass.size(); a += pass; char ar[2]; authOk = SendAll(s, a.data(), a.size()) && RecvN(s, ar, 2) && ar[1] == 0; }
            else if (rep[1] != 0) authOk = false;
            if (authOk) {
                // UDP ASSOCIATE with DST 0.0.0.0:0 (we do not announce a specific source)
                bytes q; q.append("\x05\x03\x00\x01\x00\x00\x00\x00\x00\x00", 10); char hd[4];
                if (SendAll(s, q.data(), q.size()) && RecvN(s, hd, 4) && hd[0] == 5 && hd[1] == 0) {
                    if (hd[3] == 1) { char b[6]; if (RecvN(s, b, 6)) { sockaddr_in* r = (sockaddr_in*)&relay; r->sin_family = AF_INET; memcpy(&r->sin_addr, b, 4); memcpy(&r->sin_port, b + 4, 2); rlen = sizeof(sockaddr_in); ok = true; } }
                    else if (hd[3] == 4) { char b[18]; if (RecvN(s, b, 18)) { sockaddr_in6* r = (sockaddr_in6*)&relay; r->sin6_family = AF_INET6; memcpy(&r->sin6_addr, b, 16); memcpy(&r->sin6_port, b + 16, 2); rlen = sizeof(sockaddr_in6); ok = true; } }
                    else if (hd[3] == 3) { char l; if (RecvN(s, &l, 1)) { char dn[256]; if (RecvN(s, dn, (uint8_t)l + 2)) ok = false; } } // named relay: unsupported
                    // a relay bound to 0.0.0.0 means "same host as the proxy": use the proxy's own address
                    bool any = relay.ss_family == AF_INET ? ((sockaddr_in*)&relay)->sin_addr.s_addr == 0 : !memcmp(&((sockaddr_in6*)&relay)->sin6_addr, &in6addr_any, 16);
                    if (ok && any) { uint16_t p = relay.ss_family == AF_INET ? ((sockaddr_in*)&relay)->sin_port : ((sockaddr_in6*)&relay)->sin6_port; memcpy(&relay, &pa, pl); rlen = pl; if (pa.ss_family == AF_INET) ((sockaddr_in*)&relay)->sin_port = p; else ((sockaddr_in6*)&relay)->sin6_port = p; }
                }
            }
        }
        if (ok) { u_long nb = 1; ioctlsocket(s, FIONBIO, &nb); } // the engine loop peeks at it once a second and must never wait
        else { closesocket(s); s = INVALID_SOCKET; }
    }
    { NGuard g; N.udpBusy = false;
      if (ok && !(N.proxyType == 1 && N.udpOn && N.pxResolved && N.pxLen == pl && !memcmp(&N.pxAddr, &pa, pl) && N.user == user && N.pass == pass)) { closesocket(s); N.udpNext = 0; return 0; } // the proxy was changed meanwhile
      if (ok) { if (N.udpCtl != INVALID_SOCKET) closesocket(N.udpCtl); N.udpCtl = s; N.relay = relay; N.relayLen = rlen; N.udpReady = true; N.udpDirty = true; } else { N.udpReady = false; N.udpNext = NowMs() + 30000; } }
    return 0;
}
static void UdpTeardown() { if (N.udpCtl != INVALID_SOCKET) { closesocket(N.udpCtl); N.udpCtl = INVALID_SOCKET; } if (N.udpReady) N.udpDirty = true; N.udpReady = false; }

// once a second from the engine: bring the association up when wanted, notice when it drops
void NetProxyUdpTick() {
    NGuard g;
    bool want = N.proxyType == 1 && N.peers && !N.pxHost.empty() && N.pxResolved && N.udpOn && !N.blocked;
    if (!want) { if (N.udpReady || N.udpCtl != INVALID_SOCKET) UdpTeardown(); return; }
    if (N.udpReady) { // the control socket carries no data; any readable event is a close or an error
        char c; int r = recv(N.udpCtl, &c, 1, MSG_PEEK
#ifndef _WIN32
            | MSG_DONTWAIT
#endif
        );
        if (r == 0 || (r < 0 &&
#ifdef _WIN32
            WSAGetLastError() != WSAEWOULDBLOCK
#else
            errno != EWOULDBLOCK && errno != EAGAIN
#endif
        )) { UdpTeardown(); N.udpNext = NowMs() + 2000; }
        return;
    }
    if (N.udpBusy || NowMs() < N.udpNext) return;
    N.udpBusy = true; HANDLE h = CreateThread(nullptr, 256 * 1024, UdpAssocThread, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr); if (h) CloseHandle(h); else N.udpBusy = false;
}
bool NetProxyUdpReady(sockaddr_storage& relay, int& len) { NGuard g; if (!N.udpReady) return false; relay = N.relay; len = N.relayLen; return true; }

// prepend the SOCKS5 UDP request header for datagram destined to `dst`
void NetProxyUdpWrap(const Addr& dst, const char* d, int n, bytes& out) {
    out.clear(); out.append("\x00\x00\x00", 3);
    if (dst.is6) { out += '\x04'; out.append((const char*)dst.ip6, 16); } else { out += '\x01'; PutU32(out, dst.ip); }
    PutU16(out, dst.port); out.append(d, n);
}
// strip the SOCKS5 UDP reply header; sets `from` to the real source and returns the payload length, or -1 if malformed / fragmented
int NetProxyUdpParse(char* buf, int n, Addr& from) {
    if (n < 10 || buf[0] != 0 || buf[1] != 0 || buf[2] != 0) return -1; // RSV must be 0; FRAG 0 (no reassembly)
    int at = buf[3], hp;
    if (at == 1) { if (n < 10) return -1; from = Addr(); from.ip = RdU32(buf + 4); from.port = RdU16(buf + 8); hp = 10; }
    else if (at == 4) { if (n < 22) return -1; from = Addr(); from.is6 = true; memcpy(from.ip6, buf + 4, 16); from.port = RdU16(buf + 20); from.hash6(); hp = 22; }
    else return -1;
    int plen = n - hp; if (plen < 0) return -1; memmove(buf, buf + hp, plen); return plen;
}

// ------------------------------------------------------------------ TLS (SChannel). Windows only; the Linux harness speaks plain http.
#ifdef _WIN32
struct Tls { SOCKET s = INVALID_SOCKET; CredHandle cred = {}; CtxtHandle ctx = {}; bool haveCred = false, haveCtx = false; SecPkgContext_StreamSizes sz = {}; bytes enc, plain; };
static void TlsClose(Tls& t) { if (t.haveCtx) { DeleteSecurityContext(&t.ctx); t.haveCtx = false; } if (t.haveCred) { FreeCredentialsHandle(&t.cred); t.haveCred = false; } }
static bool TlsHandshake(Tls& t, const std::string& host, std::wstring& err) {
    SCHANNEL_CRED sc = {}; sc.dwVersion = SCHANNEL_CRED_VERSION; sc.dwFlags = SCH_CRED_NO_DEFAULT_CREDS | SCH_USE_STRONG_CRYPTO;
    if (AcquireCredentialsHandleW(nullptr, (LPWSTR)UNISP_NAME_W, SECPKG_CRED_OUTBOUND, nullptr, &sc, nullptr, nullptr, &t.cred, nullptr) != SEC_E_OK) { err = L"TLS init failed"; return false; }
    t.haveCred = true; std::wstring whost = FromUtf8(host);
    DWORD flags = ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT | ISC_REQ_CONFIDENTIALITY | ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_STREAM | ISC_REQ_USE_SUPPLIED_CREDS; (void)flags;
    flags = ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT | ISC_REQ_CONFIDENTIALITY | ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_STREAM;
    SecBuffer out[1]; SecBufferDesc od = { SECBUFFER_VERSION, 1, out }; DWORD attrs = 0; bytes in; bool first = true;
    for (;;) {
        out[0].pvBuffer = nullptr; out[0].cbBuffer = 0; out[0].BufferType = SECBUFFER_TOKEN;
        SecBuffer ib[2]; SecBufferDesc id = { SECBUFFER_VERSION, 2, ib };
        ib[0].pvBuffer = (void*)in.data(); ib[0].cbBuffer = (ULONG)in.size(); ib[0].BufferType = SECBUFFER_TOKEN; ib[1].pvBuffer = nullptr; ib[1].cbBuffer = 0; ib[1].BufferType = SECBUFFER_EMPTY;
        SECURITY_STATUS ss = InitializeSecurityContextW(&t.cred, first ? nullptr : &t.ctx, (SEC_WCHAR*)whost.c_str(), flags, 0, 0, first ? nullptr : &id, 0, &t.ctx, &od, &attrs, nullptr);
        first = false; t.haveCtx = true;
        if (out[0].cbBuffer && out[0].pvBuffer) { bool ok = SendAll(t.s, out[0].pvBuffer, out[0].cbBuffer); FreeContextBuffer(out[0].pvBuffer); if (!ok) { err = L"TLS send failed"; return false; } }
        if (ss == SEC_E_OK) { if (ib[1].BufferType == SECBUFFER_EXTRA && ib[1].cbBuffer) t.enc.assign(in.data() + in.size() - ib[1].cbBuffer, ib[1].cbBuffer); QueryContextAttributes(&t.ctx, SECPKG_ATTR_STREAM_SIZES, &t.sz); return true; }
        if (ss == SEC_I_CONTINUE_NEEDED) { if (ib[1].BufferType == SECBUFFER_EXTRA && ib[1].cbBuffer) in.erase(0, in.size() - ib[1].cbBuffer); else in.clear(); }
        else if (ss == SEC_E_INCOMPLETE_MESSAGE) { }
        else { err = ss == (SECURITY_STATUS)0x80090325 ? L"Certificate not trusted" : ss == (SECURITY_STATUS)0x80090322 ? L"Certificate name mismatch" : L"TLS handshake failed"; return false; }
        char buf[16384]; int k = recv(t.s, buf, sizeof buf, 0); if (k <= 0) { err = L"TLS: connection closed"; return false; } in.append(buf, k);
    }
}
static bool TlsWrite(Tls& t, const char* d, size_t n) {
    while (n) {
        size_t k = std::min<size_t>(n, t.sz.cbMaximumMessage); bytes m(t.sz.cbHeader + k + t.sz.cbTrailer, 0); memcpy(&m[t.sz.cbHeader], d, k);
        SecBuffer b[4] = {}; b[0].pvBuffer = &m[0]; b[0].cbBuffer = t.sz.cbHeader; b[0].BufferType = SECBUFFER_STREAM_HEADER; b[1].pvBuffer = &m[t.sz.cbHeader]; b[1].cbBuffer = (ULONG)k; b[1].BufferType = SECBUFFER_DATA;
        b[2].pvBuffer = &m[t.sz.cbHeader + k]; b[2].cbBuffer = t.sz.cbTrailer; b[2].BufferType = SECBUFFER_STREAM_TRAILER; b[3].BufferType = SECBUFFER_EMPTY; SecBufferDesc bd = { SECBUFFER_VERSION, 4, b };
        if (EncryptMessage(&t.ctx, 0, &bd, 0) != SEC_E_OK) return false;
        if (!SendAll(t.s, m.data(), b[0].cbBuffer + b[1].cbBuffer + b[2].cbBuffer)) return false; d += k; n -= k;
    }
    return true;
}
// returns >0 bytes appended to out, 0 = clean close, -1 = error/timeout
static int TlsRead(Tls& t, bytes& out) {
    for (;;) {
        if (!t.enc.empty()) {
            SecBuffer b[4] = {}; b[0].pvBuffer = (void*)t.enc.data(); b[0].cbBuffer = (ULONG)t.enc.size(); b[0].BufferType = SECBUFFER_DATA; b[1].BufferType = b[2].BufferType = b[3].BufferType = SECBUFFER_EMPTY; SecBufferDesc bd = { SECBUFFER_VERSION, 4, b };
            SECURITY_STATUS ss = DecryptMessage(&t.ctx, &bd, 0, nullptr);
            if (ss == SEC_E_OK) {
                int got = 0; bytes extra; for (int i = 0; i < 4; i++) { if (b[i].BufferType == SECBUFFER_DATA && b[i].cbBuffer) { out.append((char*)b[i].pvBuffer, b[i].cbBuffer); got += b[i].cbBuffer; } if (b[i].BufferType == SECBUFFER_EXTRA && b[i].cbBuffer) extra.assign((char*)b[i].pvBuffer, b[i].cbBuffer); }
                t.enc = extra; if (got) return got; continue;
            }
            if (ss == SEC_I_CONTEXT_EXPIRED) return 0;
            if (ss != SEC_E_INCOMPLETE_MESSAGE) return -1;
        }
        char buf[16384]; int k = recv(t.s, buf, sizeof buf, 0); if (k == 0) return 0; if (k < 0) return -1; t.enc.append(buf, k);
    }
}
#endif

#ifdef BITTI_MBEDTLS
#include "tls_mbed.inc"
#endif

// ------------------------------------------------------------------ own HTTP(S) client
struct NetConn { SOCKET s = INVALID_SOCKET; bool tls = false;
#if defined(_WIN32) || defined(BITTI_MBEDTLS)
    Tls t;
#endif
};
static bool ConnWrite(NetConn& c, const char* d, size_t n) {
#if defined(_WIN32) || defined(BITTI_MBEDTLS)
    if (c.tls) return TlsWrite(c.t, d, n);
#endif
    return SendAll(c.s, d, n);
}
static int ConnRead(NetConn& c, bytes& out) {
#if defined(_WIN32) || defined(BITTI_MBEDTLS)
    if (c.tls) return TlsRead(c.t, out);
#endif
    char buf[16384]; int k = recv(c.s, buf, sizeof buf, 0); if (k > 0) out.append(buf, k); return k;
}
static void ConnClose(NetConn& c) {
#if defined(_WIN32) || defined(BITTI_MBEDTLS)
    if (c.tls) TlsClose(c.t);
#endif
    if (c.s != INVALID_SOCKET) closesocket(c.s); c.s = INVALID_SOCKET;
}
struct UrlParts { std::string scheme, host, path; int port = 80; bool tls = false; };
static bool ParseUrl(const std::string& u, UrlParts& o) {
    size_t p = u.find("://"); if (p == std::string::npos) return false; o.scheme = u.substr(0, p); o.tls = o.scheme == "https"; if (!o.tls && o.scheme != "http") return false;
    std::string rest = u.substr(p + 3); size_t sl = rest.find_first_of("/?#"); std::string hp = sl == std::string::npos ? rest : rest.substr(0, sl);
    o.path = sl == std::string::npos ? "/" : rest.substr(sl); if (o.path[0] != '/') o.path = "/" + o.path; size_t h = o.path.find('#'); if (h != std::string::npos) o.path.erase(h);
    size_t at = hp.rfind('@'); if (at != std::string::npos) hp.erase(0, at + 1);
    o.port = o.tls ? 443 : 80; if (!hp.empty() && hp[0] == '[') { size_t e = hp.find(']'); if (e == std::string::npos) return false; o.host = hp.substr(1, e - 1); if (e + 1 < hp.size() && hp[e + 1] == ':') o.port = atoi(hp.c_str() + e + 2); }
    else { size_t c = hp.rfind(':'); if (c != std::string::npos) { o.host = hp.substr(0, c); o.port = atoi(hp.c_str() + c + 1); } else o.host = hp; }
    return !o.host.empty() && o.port > 0;
}
// ------------------------------------------------------------------ generic client stream (IRC announce etc.): honours proxy / adapter binding / kill switch like every other connection
struct NetStream { NetConn c; };
NetStream* NetStreamOpen(const std::string& host, int port, bool tls, int timeoutMs, std::wstring& err) {
    if (NetBlocked()) { err = L"Network blocked (kill switch)"; return nullptr; }
    std::wstring e2; bool viaPx = NetProxyActive() && NetProxyTrackers();
    SOCKET s = NetConnectHost(host, port, timeoutMs, e2, viaPx); if (s == INVALID_SOCKET) { err = e2; return nullptr; }
    NetStream* ns = new NetStream; ns->c.s = s; SetRcvTimeout(s, timeoutMs);
#if defined(_WIN32) || defined(BITTI_MBEDTLS)
    if (tls) { ns->c.t.s = s; ns->c.tls = true; if (!TlsHandshake(ns->c.t, host, e2)) { err = e2; ConnClose(ns->c); delete ns; return nullptr; } }
#else
    if (tls) { err = L"TLS is not available in the Linux test harness"; closesocket(s); delete ns; return nullptr; }
#endif
    return ns;
}
bool NetStreamWrite(NetStream* s, const char* d, size_t n) { return s && ConnWrite(s->c, d, n); }
int NetStreamRead(NetStream* s, bytes& out, int timeoutMs) { if (!s) return -1; SetRcvTimeout(s->c.s, timeoutMs); return ConnRead(s->c, out); } // >0 bytes, 0 closed, <0 timeout/error
void NetStreamClose(NetStream* s) { if (!s) return; ConnClose(s->c); delete s; }

bool NetHttpGet(const std::string& urlIn, bytes& body, std::wstring& err, int timeoutMs, const std::string& method, const std::string& post, const std::string& hdrs, size_t maxBody, int* status) {
    std::string url = urlIn;
    for (int hop = 0; hop < 6; hop++) {
        UrlParts u; if (!ParseUrl(url, u)) { err = L"Bad URL"; return false; }
#if !defined(_WIN32) && !defined(BITTI_MBEDTLS)
        if (u.tls) { err = L"https unsupported in harness"; return false; }
#endif
        NetConn c; std::wstring e2;
        bool viaPx = NetProxyTrackers();
        c.s = NetConnectHost(u.host, u.port, timeoutMs, e2, viaPx); if (c.s == INVALID_SOCKET) { err = e2; return false; }
        SetRcvTimeout(c.s, timeoutMs);
#if defined(_WIN32) || defined(BITTI_MBEDTLS)
        if (u.tls) { c.t.s = c.s; c.tls = true; if (!TlsHandshake(c.t, u.host, e2)) { err = e2; ConnClose(c); return false; } }
#endif
        std::string req = method + " " + u.path + " HTTP/1.1\r\nHost: " + u.host + ((u.tls ? u.port != 443 : u.port != 80) ? ":" + std::to_string(u.port) : "") + "\r\nUser-Agent: " APP_NAME_A "/" APP_VERSION_A "\r\nAccept: */*\r\nConnection: close\r\n" + hdrs;
        if (!post.empty() || method == "POST") req += "Content-Length: " + std::to_string(post.size()) + "\r\n";
        req += "\r\n" + post;
        if (!ConnWrite(c, req.data(), req.size())) { err = L"Send failed"; ConnClose(c); return false; }
        bytes raw; size_t he = std::string::npos; bool bad = false;
        while (he == std::string::npos) { int k = ConnRead(c, raw); if (k <= 0) { bad = true; break; } he = raw.find("\r\n\r\n"); if (raw.size() > 65536 && he == std::string::npos) { bad = true; break; } }
        if (bad) { err = L"No response"; ConnClose(c); return false; }
        std::string head = raw.substr(0, he); bytes rest = raw.substr(he + 4);
        int code = head.size() > 12 ? atoi(head.c_str() + 9) : 0;
        auto hget = [&](const char* name) { std::string lh = head; for (auto& ch : lh) ch = (char)tolower((uint8_t)ch); std::string key = std::string("\r\n") + name + ":"; size_t p = lh.find(key); if (p == std::string::npos) return std::string(); p += key.size(); size_t e = lh.find("\r\n", p); std::string v = head.substr(p, e == std::string::npos ? std::string::npos : e - p); while (!v.empty() && v[0] == ' ') v.erase(0, 1); return v; };
        if (code >= 300 && code < 400 && !hget("location").empty()) {
            std::string loc = hget("location"); ConnClose(c);
            if (loc.compare(0, 4, "http") == 0) url = loc; else if (loc[0] == '/') url = u.scheme + "://" + u.host + ":" + std::to_string(u.port) + loc; else url = u.scheme + "://" + u.host + ":" + std::to_string(u.port) + "/" + loc;
            continue;
        }
        bool chunked = false; { std::string te = hget("transfer-encoding"); for (auto& ch : te) ch = (char)tolower((uint8_t)ch); chunked = te.find("chunked") != std::string::npos; }
        std::string cl = hget("content-length"); int64_t want = cl.empty() ? -1 : atoll(cl.c_str());
        bytes data;
        if (!chunked) { data = rest; while ((want < 0 || (int64_t)data.size() < want) && data.size() <= maxBody) { if (ConnRead(c, data) <= 0) break; } if (want >= 0 && (int64_t)data.size() > want) data.resize((size_t)want); }
        else {
            bytes buf = rest; size_t pos = 0;
            for (;;) {
                size_t le; while ((le = buf.find("\r\n", pos)) == std::string::npos) { if (ConnRead(c, buf) <= 0) { le = std::string::npos; break; } }
                if (le == std::string::npos) break; size_t csz = (size_t)strtoull(buf.c_str() + pos, nullptr, 16); pos = le + 2; if (csz == 0) break;
                while (buf.size() < pos + csz + 2) { if (ConnRead(c, buf) <= 0) break; } if (buf.size() < pos + csz) break;
                data.append(buf, pos, csz); pos += csz + 2; if (data.size() > maxBody) break;
            }
        }
        ConnClose(c); if (status) *status = code; body = data;
        if (code >= 200 && code < 300) return true;
        wchar_t m[64]; swprintf(m, 64, L"HTTP %d", code); err = m; return false;
    }
    err = L"Too many redirects"; return false;
}

// ------------------------------------------------------------------ keep-alive Range client for web seeds (BEP 19, WP2)
// One idle-connection pool per scheme://host:port (max 4 idle, dropped after 25 s idle), redirects remembered (a seed that 302s to a CDN is resolved once),
// every 206 verified (Content-Range start, exact length), 200 accepted only when the range starts at 0 (server ignored Range), 416 / 429 / 503 reported with Retry-After.
// TLS sessions are reused with the connection (the handshake is what made one-request-per-connection so slow on a phone).
struct PoolConn { std::string key; NetConn c; u64 last = 0; };
static std::atomic_flag g_poolLock = ATOMIC_FLAG_INIT;
struct PoolGuard { PoolGuard() { while (g_poolLock.test_and_set(std::memory_order_acquire)) Sleep(0); } ~PoolGuard() { g_poolLock.clear(std::memory_order_release); } };
static std::vector<PoolConn*> g_pool; static std::map<std::string, std::string> g_redirects; static std::atomic<int> g_poolOpened{0}, g_poolReused{0};
static const int POOL_MAX_IDLE_PER_HOST = 4; static const u64 POOL_IDLE_MS = 25000;
void NetHttpPoolStats(int& opened, int& reused) { opened = g_poolOpened; reused = g_poolReused; }
static PoolConn* PoolTake(const std::string& key) {
    PoolGuard g; u64 now = NowMs(); PoolConn* got = nullptr;
    for (size_t i = 0; i < g_pool.size();) {
        PoolConn* pc = g_pool[i];
        if (now - pc->last > POOL_IDLE_MS) { ConnClose(pc->c); delete pc; g_pool.erase(g_pool.begin() + i); continue; }
        if (!got && pc->key == key) { got = pc; g_pool.erase(g_pool.begin() + i); continue; }
        i++;
    }
    return got;
}
static void PoolPut(PoolConn* pc) {
    PoolGuard g; int n = 0; for (auto q : g_pool) if (q->key == pc->key) n++;
    if (n >= POOL_MAX_IDLE_PER_HOST || g_pool.size() >= 32) { ConnClose(pc->c); delete pc; return; }
    pc->last = NowMs(); g_pool.push_back(pc);
}
static std::string LowerHdr(const std::string& head, const char* name) {
    std::string lh = head; for (auto& ch : lh) ch = (char)tolower((uint8_t)ch); std::string key = std::string("\r\n") + name + ":"; size_t p = lh.find(key); if (p == std::string::npos) return std::string();
    p += key.size(); size_t e = lh.find("\r\n", p); std::string v = head.substr(p, e == std::string::npos ? std::string::npos : e - p); while (!v.empty() && v[0] == ' ') v.erase(0, 1); return v;
}
bool NetHttpRange(const std::string& urlIn, int64_t from, int64_t len, bytes& out, std::wstring& err, int timeoutMs) {
    out.clear(); if (len <= 0) { err = L"Empty range"; return false; }
    if (NetBlocked()) { err = L"Blocked: bound network adapter is down"; return false; }
    std::string url = urlIn; { PoolGuard g; auto it = g_redirects.find(url); if (it != g_redirects.end()) url = it->second; }
    int redirects = 0;
    for (int attempt = 0; attempt < 10; attempt++) {
        UrlParts u; if (!ParseUrl(url, u)) { err = L"Bad URL"; return false; }
#if !defined(_WIN32) && !defined(BITTI_MBEDTLS)
        if (u.tls) { err = L"https unsupported in harness"; return false; }
#endif
        std::string key = u.scheme + "://" + u.host + ":" + std::to_string(u.port);
        PoolConn* pc = PoolTake(key); bool reused = pc != nullptr;
        if (!pc) {
            pc = new PoolConn; pc->key = key; std::wstring e2;
            pc->c.s = NetConnectHost(u.host, u.port, timeoutMs, e2, NetProxyTrackers()); if (pc->c.s == INVALID_SOCKET) { err = e2; delete pc; return false; }
#if defined(_WIN32) || defined(BITTI_MBEDTLS)
            if (u.tls) { pc->c.t.s = pc->c.s; pc->c.tls = true; if (!TlsHandshake(pc->c.t, u.host, e2)) { err = e2; ConnClose(pc->c); delete pc; return false; } }
#endif
            g_poolOpened++;
        } else g_poolReused++;
        SetRcvTimeout(pc->c.s, timeoutMs);
        std::string hostHdr = u.host.find(':') != std::string::npos ? "[" + u.host + "]" : u.host; if (u.tls ? u.port != 443 : u.port != 80) hostHdr += ":" + std::to_string(u.port);
        std::string req = "GET " + u.path + " HTTP/1.1\r\nHost: " + hostHdr + "\r\nUser-Agent: " APP_NAME_A "/" APP_VERSION_A "\r\nAccept: */*\r\nAccept-Encoding: identity\r\nConnection: keep-alive\r\nRange: bytes=" + std::to_string(from) + "-" + std::to_string(from + len - 1) + "\r\n\r\n";
        bytes raw; size_t he = std::string::npos; bool bad = !ConnWrite(pc->c, req.data(), req.size());
        while (!bad && he == std::string::npos) { int k = ConnRead(pc->c, raw); if (k <= 0) { bad = true; break; } he = raw.find("\r\n\r\n"); if (raw.size() > 65536 && he == std::string::npos) bad = true; }
        if (bad) { ConnClose(pc->c); delete pc; if (reused) continue; err = L"No response"; return false; } // a pooled connection the server had closed: retry once on a fresh one
        std::string head = raw.substr(0, he + 2); bytes body = raw.substr(he + 4);
        int code = head.size() > 12 ? atoi(head.c_str() + 9) : 0; bool http10 = head.compare(0, 8, "HTTP/1.0") == 0;
        std::string conn = LowerHdr(head, "connection"); for (auto& ch : conn) ch = (char)tolower((uint8_t)ch);
        bool keep = !http10 && conn.find("close") == std::string::npos;
        if (code >= 300 && code < 400 && !LowerHdr(head, "location").empty()) {
            std::string loc = LowerHdr(head, "location"); ConnClose(pc->c); delete pc; if (++redirects > 5) { err = L"Too many redirects"; return false; }
            std::string next = loc.compare(0, 4, "http") == 0 ? loc : loc[0] == '/' ? u.scheme + "://" + hostHdr + loc : u.scheme + "://" + hostHdr + "/" + loc;
            { PoolGuard g; if (g_redirects.size() > 256) g_redirects.clear(); g_redirects[urlIn] = next; } url = next; continue;
        }
        if (code != 200 && code != 206) {
            std::string ra = LowerHdr(head, "retry-after"); ConnClose(pc->c); delete pc; wchar_t m[96];
            if (code == 416) swprintf(m, 96, L"HTTP 416 (range not satisfiable)"); else if (!ra.empty()) swprintf(m, 96, L"HTTP %d (retry after %hss)", code, ra.substr(0, 8).c_str()); else swprintf(m, 96, L"HTTP %d", code);
            err = m; return false;
        }
        bool chunked = LowerHdr(head, "transfer-encoding").find("chunked") != std::string::npos;
        std::string cl = LowerHdr(head, "content-length"); int64_t want = cl.empty() ? -1 : atoll(cl.c_str());
        if (code == 200 && from != 0) { ConnClose(pc->c); delete pc; err = L"Server does not support byte ranges"; return false; }
        if (code == 206) { // Content-Range: bytes a-b/total
            std::string cr = LowerHdr(head, "content-range"); long long a = -1, b = -1; if (cr.compare(0, 6, "bytes ") == 0) sscanf(cr.c_str() + 6, "%lld-%lld", &a, &b);
            if (a != from || b < a || (!chunked && want >= 0 && want != b - a + 1)) { ConnClose(pc->c); delete pc; err = L"Unexpected Content-Range"; return false; }
            if (b - a + 1 < len) len = b - a + 1; // the file ends inside the range: the caller verifies the length
        }
        bytes data; bool okBody = true;
        if (chunked) {
            bytes buf = body; size_t pos = 0;
            for (;;) {
                size_t le; while ((le = buf.find("\r\n", pos)) == std::string::npos) { if (ConnRead(pc->c, buf) <= 0) { okBody = false; break; } }
                if (!okBody) break; size_t csz = (size_t)strtoull(buf.c_str() + pos, nullptr, 16); pos = le + 2; if (csz == 0) break;
                while (buf.size() < pos + csz + 2) { if (ConnRead(pc->c, buf) <= 0) { okBody = false; break; } } if (!okBody) break;
                data.append(buf, pos, csz); pos += csz + 2; if ((int64_t)data.size() > len + 1024) { okBody = false; break; }
            }
            keep = keep && okBody;
        } else {
            int64_t need = want >= 0 ? want : len; if (need > len) need = len; data = body;
            while ((int64_t)data.size() < need) { if (ConnRead(pc->c, data) <= 0) { okBody = false; break; } }
            if ((int64_t)data.size() > need) { data.resize((size_t)need); keep = false; } // unexpected extra bytes: do not reuse this stream
            if (code == 200 && want >= 0 && want > len) keep = false; // whole-file response to a range from 0: the rest of the body is still in flight
        }
        if (!okBody || (int64_t)data.size() < len) { ConnClose(pc->c); delete pc; err = L"Short HTTP response"; return false; }
        if (keep) PoolPut(pc); else { ConnClose(pc->c); delete pc; }
        if ((int64_t)data.size() > len) data.resize((size_t)len);
        out.swap(data); return true;
    }
    err = L"No response"; return false;
}

// ------------------------------------------------------------------ DNS-over-HTTPS by IP (Android: last resort when UDP/53 is filtered or the phone's resolver is broken)
// Connects straight to 1.1.1.1 / 8.8.8.8 (no name lookup needed); the TLS server name is the provider's host name so the certificate verifies.
bool NetDohResolve(const std::string& name, bool want6, std::vector<std::string>& v4, std::vector<std::string>& v6, uint32_t& ttl, int timeoutMs) {
    (void)ttl;
#if defined(_WIN32) || defined(BITTI_MBEDTLS)
    if (name.empty() || name.size() > 253 || NetBlocked()) return false;
    for (char ch : name) if (!(isalnum((unsigned char)ch) || ch == '-' || ch == '.' || ch == '_')) return false;
    struct Ep { const char* ip; const char* host; } eps[] = { { "1.1.1.1", "cloudflare-dns.com" }, { "8.8.8.8", "dns.google" } };
    for (auto& ep : eps) {
        bool any = false;
        for (int ty = 0; ty < (want6 ? 2 : 1); ty++) {
            sockaddr_in sa = {}; sa.sin_family = AF_INET; sa.sin_port = htons(443); inet_pton(AF_INET, ep.ip, &sa.sin_addr);
            std::wstring e; SOCKET sk = RawConnect((sockaddr*)&sa, sizeof sa, timeoutMs, true, e); if (sk == INVALID_SOCKET) break;
            SetRcvTimeout(sk, timeoutMs);
            NetConn c; c.s = sk; c.t.s = sk; c.tls = true;
            if (!TlsHandshake(c.t, ep.host, e)) { ConnClose(c); break; }
            std::string req = std::string("GET /dns-query?name=") + name + "&type=" + (ty ? "AAAA" : "A") + " HTTP/1.1\r\nHost: " + ep.host + "\r\nAccept: application/dns-json\r\nUser-Agent: " APP_NAME_A "\r\nConnection: close\r\n\r\n";
            bytes raw; if (ConnWrite(c, req.data(), req.size())) { int k; while (raw.size() < 32768 && (k = ConnRead(c, raw)) > 0) {} }
            ConnClose(c);
            if (raw.compare(0, 12, "HTTP/1.1 200") != 0 && raw.compare(0, 12, "HTTP/1.0 200") != 0) break;
            size_t pos = 0; const std::string key = "\"data\":\"";
            while ((pos = raw.find(key, pos)) != std::string::npos) {
                size_t vs = pos + key.size(), ve = raw.find('"', vs); if (ve == std::string::npos) break; std::string val = raw.substr(vs, ve - vs);
                size_t tb = pos > 160 ? pos - 160 : 0; size_t tp = raw.rfind("\"type\":", pos); int type = (tp != std::string::npos && tp >= tb) ? atoi(raw.c_str() + tp + 7) : 0;
                in_addr a4; in6_addr a6;
                if (type == 1 && inet_pton(AF_INET, val.c_str(), &a4) == 1) { v4.push_back(val); any = true; }
                else if (type == 28 && inet_pton(AF_INET6, val.c_str(), &a6) == 1) { v6.push_back(val); any = true; }
                pos = ve;
            }
        }
        if (any) return true;
    }
    return false;
#else
    (void)name; (void)want6; (void)v4; (void)v6; (void)timeoutMs; return false;
#endif
}

// getaddrinfo with a second try over DNS-over-HTTPS (Windows; the Android build does this inside its own resolver). Free the result with freeaddrinfo.
// IPv4 only, public names only, and a name that failed there too is not asked again for ten minutes: tracker lists are full of dead names.
int NetLookup(const char* host, const char* port, const addrinfo* hints, addrinfo** res) {
    int e = getaddrinfo(host, port, hints, res);
#if defined(_WIN32) && !defined(BITTI_ANDROID)
    if (e == 0 && *res) return 0;
    if (!NetDohFallbackOn() || (hints && hints->ai_family == AF_INET6)) return e ? e : EAI_NONAME;
    std::string n = host; for (auto& c : n) c = (char)tolower((uint8_t)c); while (!n.empty() && n.back() == '.') n.pop_back();
    size_t dot = n.rfind('.'); std::string tld = dot == std::string::npos ? "" : n.substr(dot + 1);
    if (tld.empty() || n.find(':') != std::string::npos || isdigit((uint8_t)tld[0]) || tld == "local" || tld == "lan" || tld == "home" || tld == "internal" || tld == "localhost" || tld == "test" || tld == "invalid" || tld == "onion" || tld == "i2p" || n.find(".home.arpa") != std::string::npos) return e ? e : EAI_NONAME;
    static std::map<std::string, u64> bad;
    { NGuard g; auto it = bad.find(n); if (it != bad.end() && NowMs() - it->second < 600000) return e ? e : EAI_NONAME; }
    std::vector<std::string> v4, v6; uint32_t ttl = 0; NetDohResolve(n, false, v4, v6, ttl, 4000);
    addrinfo h = {}; if (hints) h = *hints; h.ai_family = AF_INET; h.ai_flags |= AI_NUMERICHOST;
    for (auto& ip : v4) if (getaddrinfo(ip.c_str(), port, &h, res) == 0 && *res) return 0;
    { NGuard g; if (bad.size() > 4000) bad.clear(); bad[n] = NowMs(); }
    return e ? e : EAI_NONAME;
#else
    return e;
#endif
}

// ------------------------------------------------------------------ leak test
std::wstring NetLeakTest() {
    std::wstring r; Settings s; { Lock l; s = g_set; }
    r += L"Binding: " + NetStatusText() + L"\r\n";
    { NGuard g; if (!N.bindName.empty() && N.haveAdapter) { char b4[64] = "-", b6[64] = "-"; if (N.ad.has4) inet_ntop(AF_INET, &N.ad.a4.sin_addr, b4, sizeof b4); if (N.ad.has6) inet_ntop(AF_INET6, &N.ad.a6.sin6_addr, b6, sizeof b6); r += L"Adapter addresses: " + FromUtf8(b4) + L"  " + FromUtf8(b6) + L"\r\nPeer, tracker and listen sockets are bound to this address; the OS cannot route them through any other adapter.\r\n"; } }
    bool px = NetProxyActive();
    r += px ? L"Proxy: " + std::wstring(s.proxyType == 1 ? L"SOCKS5 " : L"HTTP ") + s.proxyHost + L":" + std::to_wstring(s.proxyPort) + (s.proxyStrict ? L" (strict: nothing uses the direct route; the DHT works only if the proxy relays UDP)" : L" (non-strict: without UDP support in the proxy, the DHT uses the direct route; incoming connections do too)") + L"\r\n" : L"Proxy: none\r\n";
    // the three paths a torrent client can leave your PC by
    bytes direct, via; std::wstring e1, e2; const char* url = "http://api.ipify.org/";
    bool okD = false;
#ifdef _WIN32
    { extern bool NetDirectGet(const std::string&, bytes&, std::wstring&); okD = NetDirectGet(url, direct, e1); }
#endif
    bool okV = NetHttpGet(url, via, e2, 12000, "GET", "", "", 256, nullptr);
    while (!direct.empty() && (direct.back() == '\n' || direct.back() == '\r')) direct.pop_back(); while (!via.empty() && (via.back() == '\n' || via.back() == '\r')) via.pop_back();
    r += L"Public address on the normal Windows route: " + (okD ? FromUtf8(direct) : L"(unavailable)") + L"\r\n";
    r += L"Public address seen through BITTI's route: " + (okV ? FromUtf8(via) : L"(" + e2 + L")") + L"\r\n";
    if (okD && okV) {
        if (direct == via) r += (NetBound() || px) ? L"RESULT: BITTI's traffic exits from the SAME address as normal Windows traffic. If you expected a VPN/proxy address, the VPN is not the active route for this adapter.\r\n" : L"RESULT: no VPN or proxy configured; peers see your normal address.\r\n";
        else r += L"RESULT: BITTI's traffic exits from a DIFFERENT address than Windows' default route - the VPN/proxy path is working and peers do not see the address above.\r\n";
    }
    r += L"Test used a third-party echo service (api.ipify.org) once, only because you pressed the button.";
    return r;
}

// ------------------------------------------------------------------ public API
void eng::GetAdapters(std::vector<AdapterInfo>& out) {
    out.clear();
    for (auto& a : NetListAdapters()) {
        AdapterInfo i; i.name = a.name; i.desc = a.desc; i.up = a.up; i.tunnel = a.tunnel; char b[64] = {};
        if (a.has4) { inet_ntop(AF_INET, &a.a4.sin_addr, b, sizeof b); i.address = FromUtf8(b); } else if (a.has6) { inet_ntop(AF_INET6, &a.a6.sin6_addr, b, sizeof b); i.address = FromUtf8(b); }
        out.push_back(i);
    }
}
std::wstring eng::NetworkStatus() { return NetStatusText(); }
bool eng::NetworkBlocked() { return NetBlocked(); }
std::wstring eng::LeakTest() { return NetLeakTest(); }
