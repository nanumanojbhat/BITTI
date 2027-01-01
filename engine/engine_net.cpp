// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// engine_net.cpp - HTTP(S)/UDP tracker announces and UPnP port mapping (worker threads)
#include "internal.h"
#include "brand.h"
#ifdef _WIN32
#include <winhttp.h>
#endif

struct AnnounceJob { int tid; std::string url; bytes ih; int port; int64_t down, up, left; std::string event; bool alt = false; };

static thread_local bool t_lan = false; // LAN traffic (UPnP): never proxied or bound
struct LanScope { bool old; LanScope() : old(t_lan) { t_lan = true; } ~LanScope() { t_lan = old; } };
static bool OwnHttp(const std::wstring& url, bytes& body, std::wstring& err, int timeoutMs, const wchar_t* method, const std::string& postData, const std::wstring& extraHeaders, size_t maxBody, int* status) {
    return NetHttpGet(ToUtf8(url), body, err, timeoutMs, ToUtf8(method), postData, ToUtf8(extraHeaders), maxBody, status);
}
#ifdef _WIN32
static bool HttpGet(const std::wstring& url, bytes& body, std::wstring& err, int timeoutMs = 20000, const wchar_t* method = L"GET", const std::string& postData = "", const std::wstring& extraHeaders = L"", size_t maxBody = 4 * 1024 * 1024, int* status = nullptr);
static bool HttpGetWin(const std::wstring& url, bytes& body, std::wstring& err, int timeoutMs, const wchar_t* method, const std::string& postData, const std::wstring& extraHeaders, size_t maxBody, int* status, bool direct) {
    URL_COMPONENTS uc = {}; uc.dwStructSize = sizeof uc;
    wchar_t host[256] = {}, path[4096] = {};
    uc.lpszHostName = host; uc.dwHostNameLength = 255; uc.lpszUrlPath = path; uc.dwUrlPathLength = 4095;
    wchar_t extra[4096] = {}; uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = 4095;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) { err = L"Bad URL"; return false; }
    HINTERNET s = nullptr;
    if (direct) s = WinHttpOpen(APP_NAME_W L"/" APP_VERSION_W, WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    else if (NetProxyTrackers()) { // HTTP proxy (SOCKS5 goes through the own client)
        Settings st; { Lock l; st = g_set; } std::wstring pn = L"http://" + st.proxyHost + L":" + std::to_wstring(st.proxyPort);
        s = WinHttpOpen(APP_NAME_W L"/" APP_VERSION_W, WINHTTP_ACCESS_TYPE_NAMED_PROXY, pn.c_str(), L"<local>", 0);
    }
    if (!s) s = WinHttpOpen(APP_NAME_W L"/" APP_VERSION_W, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) s = WinHttpOpen(APP_NAME_W L"/" APP_VERSION_W, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) { err = L"HTTP init failed"; return false; }
    WinHttpSetTimeouts(s, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
    HINTERNET c = WinHttpConnect(s, host, uc.nPort, 0);
    bool ok = false;
    if (c) {
        std::wstring full = std::wstring(path) + extra;
        HINTERNET r = WinHttpOpenRequest(c, method, full.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
        if (r) {
            DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS; WinHttpSetOption(r, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof redir);
            BOOL sent = WinHttpSendRequest(r, extraHeaders.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : extraHeaders.c_str(), extraHeaders.empty() ? 0 : (DWORD)-1,
                                           postData.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)postData.data(), (DWORD)postData.size(), (DWORD)postData.size(), 0);
            if (sent && WinHttpReceiveResponse(r, nullptr)) {
                DWORD code = 0, sz = sizeof code;
                WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &sz, nullptr);
                DWORD avail = 0;
                while (WinHttpQueryDataAvailable(r, &avail) && avail) {
                    size_t o = body.size(); body.resize(o + avail); DWORD rd = 0;
                    if (!WinHttpReadData(r, &body[o], avail, &rd)) break; body.resize(o + rd);
                    if (body.size() > maxBody) break;
                }
                if (status) *status = (int)code;
                if (code >= 200 && code < 300) ok = true; else { wchar_t m[64]; swprintf(m, 64, L"HTTP %lu", code); err = m; if (code >= 400 && !body.empty()) ok = false; }
                if (!ok && code == 0) err = L"No response";
            } else {
                DWORD e = GetLastError();
                err = e == ERROR_WINHTTP_TIMEOUT ? L"Timed out" : e == ERROR_WINHTTP_NAME_NOT_RESOLVED ? L"Host not found" : e == ERROR_WINHTTP_CANNOT_CONNECT ? L"Connection refused" : e == ERROR_WINHTTP_SECURE_FAILURE ? L"TLS error" : L"Connection failed";
            }
            WinHttpCloseHandle(r);
        }
        WinHttpCloseHandle(c);
    } else err = L"Connect failed";
    WinHttpCloseHandle(s);
    return ok;
}
bool NetDirectGet(const std::string& url, bytes& body, std::wstring& err) { return HttpGetWin(FromUtf8(url), body, err, 12000, L"GET", "", L"", 256, nullptr, true); }
static bool HttpGet(const std::wstring& url, bytes& body, std::wstring& err, int timeoutMs, const wchar_t* method, const std::string& postData, const std::wstring& extraHeaders, size_t maxBody, int* status) {
    if (!t_lan) {
        if (NetBlocked()) { err = L"Blocked: bound network adapter is down"; return false; }
        if (NetOwnHttpNeeded()) return OwnHttp(url, body, err, timeoutMs, method, postData, extraHeaders, maxBody, status);
    }
    if (HttpGetWin(url, body, err, timeoutMs, method, postData, extraHeaders, maxBody, status, false)) return true;
    if (t_lan || err.compare(0, 5, L"HTTP ") == 0 || !NetDohFallbackOn()) return false; // an HTTP status means the name was found
    std::string h = ToUtf8(url); size_t b = h.find("://"); if (b == std::string::npos) return false; h = h.substr(b + 3); h = h.substr(0, h.find_first_of("/?#")); if (h.empty() || h[0] == '[' || h.find('@') != std::string::npos) return false; h = h.substr(0, h.find(':'));
    addrinfo hn = {}, *r = nullptr; hn.ai_socktype = SOCK_STREAM; if (getaddrinfo(h.c_str(), "80", &hn, &r) == 0) { freeaddrinfo(r); return false; } // the name is fine, the server is not
    body.clear(); err.clear(); return OwnHttp(url, body, err, timeoutMs, method, postData, extraHeaders, maxBody, status); // the name did not resolve: our own client can ask over HTTPS (NetLookup)
}

#else
// test-harness only: plain HTTP/1.0 GET/POST
static bool HttpGet(const std::wstring& urlW, bytes& body, std::wstring& err, int timeoutMs = 20000, const wchar_t* method = L"GET", const std::string& postData = "", const std::wstring& extraHeaders = L"", size_t maxBody = 4 * 1024 * 1024, int* status = nullptr) {
    if (!t_lan) { if (NetBlocked()) { err = L"Blocked: bound network adapter is down"; return false; } return OwnHttp(urlW, body, err, timeoutMs, method, postData, extraHeaders, maxBody, status); }
    std::string url = ToUtf8(urlW); if (url.compare(0, 7, "http://")) { err = L"https unsupported in harness"; return false; }
    std::string rest = url.substr(7); size_t sl = rest.find('/'); std::string hp = rest.substr(0, sl), path = sl == std::string::npos ? "/" : rest.substr(sl);
    size_t c = hp.find(':'); std::string host = hp.substr(0, c), port = c == std::string::npos ? "80" : hp.substr(c + 1);
    addrinfo hints = {}, *res = nullptr; hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host.c_str(), port.c_str(), &hints, &res)) { err = L"DNS lookup failed"; return false; }
    SOCKET s = socket(AF_INET, SOCK_STREAM, 0); SetRcvTimeout(s, timeoutMs);
    if (connect(s, res->ai_addr, res->ai_addrlen)) { freeaddrinfo(res); close(s); err = L"Connection refused"; return false; }
    freeaddrinfo(res);
    std::string req = ToUtf8(method) + " " + path + " HTTP/1.0\r\nHost: " + hp + "\r\n" + ToUtf8(extraHeaders) + "Content-Length: " + std::to_string(postData.size()) + "\r\n\r\n" + postData;
    send(s, req.data(), (int)req.size(), 0);
    std::string all; char buf[65536]; int n; while ((n = recv(s, buf, sizeof buf, 0)) > 0) { all.append(buf, n); if (all.size() > maxBody + 65536) break; } close(s);
    size_t he = all.find("\r\n\r\n"); if (he == std::string::npos) { err = L"No response"; return false; }
    int code = atoi(all.c_str() + 9); body = all.substr(he + 4); if (status) *status = code;
    if (code < 200 || code >= 300) { err = L"HTTP error"; return false; } return true;
}
#endif

static void ParsePeers(const BVal* pv, std::vector<Addr>& out) {
    if (!pv) return;
    if (pv->t == BVal::STR) { for (size_t i = 0; i + 6 <= pv->s.size(); i += 6) out.push_back(Addr::Compact(pv->s.data() + i)); }
    else if (pv->t == BVal::LIST) {
        for (auto& e : pv->l) {
            bytes ip = e.str("ip"); int64_t port = e.num("port"); in_addr a; in6_addr a6;
            if (port <= 0 || port > 65535) continue;
            if (inet_pton(AF_INET, ip.c_str(), &a) == 1) { Addr ad; ad.ip = ntohl(a.s_addr); ad.port = (uint16_t)port; out.push_back(ad); }
            else if (inet_pton(AF_INET6, ip.c_str(), &a6) == 1) { sockaddr_in6 s6 = {}; s6.sin6_family = AF_INET6; s6.sin6_addr = a6; s6.sin6_port = htons((uint16_t)port); out.push_back(Addr::From6(s6)); }
        }
    }
}

// Decode a tracker's bencoded announce response (compact or dictionary peers, BEP 7 peers6, failure / warning text, complete / incomplete counts)
bool ParseHttpAnnounceBody(const bytes& body, AnnounceResult& r) {
    BVal d;
    if (!body.empty() && BDecode(body, d) && d.t == BVal::DICT) {
        bytes fail = d.str("failure reason");
        if (!fail.empty()) { r.ok = false; r.msg = L"Tracker: " + FromUtf8(fail.substr(0, 200)); return false; }
        r.ok = true; r.interval = (int)d.num("interval", 1800); r.minInterval = (int)d.num("min interval", 0); r.seeds = (int)d.num("complete", -1); r.leechers = (int)d.num("incomplete", -1);
        ParsePeers(d.get("peers"), r.peers);
        bytes p6 = d.str("peers6"); for (size_t i = 0; i + 18 <= p6.size(); i += 18) r.peers.push_back(Addr::Compact6(p6.data() + i)); // BEP 7
        bytes warn = d.str("warning message"); if (!warn.empty()) r.msg = L"Warning: " + FromUtf8(warn.substr(0, 200));
        return true;
    }
    r.ok = false; r.msg = L"Invalid tracker response"; return false;
}
static void HttpAnnounce(const AnnounceJob& j, AnnounceResult& r) {
    std::string u = j.url; u += (u.find('?') == std::string::npos) ? '?' : '&';
    char tmp[512];
    snprintf(tmp, sizeof tmp, "info_hash=%s&peer_id=%s&port=%d&uploaded=%lld&downloaded=%lld&left=%lld&compact=1&no_peer_id=1&supportcrypto=1&numwant=%d&key=%08x",
             UrlEncode(j.ih).c_str(), UrlEncode(g_peerId).c_str(), j.port, (long long)j.up, (long long)j.down, (long long)j.left, j.event == "stopped" ? 0 : 200, (unsigned)(Rand32()));
    u += tmp; if (!j.event.empty()) u += "&event=" + j.event;
    bytes body; std::wstring err;
    bool ok = HttpGet(FromUtf8(u), body, err, 12000);
    if (ParseHttpAnnounceBody(body, r)) return;
    if (!ok && r.msg == L"Invalid tracker response") r.msg = err.empty() ? L"No response" : err;
}

static bool UdpRoundTrip(SOCKET s, const sockaddr* to, int tolen, const bytes& req, char* resp, int& n, uint32_t tid, int attempt) {
    for (int a = 0; a < 2; a++) {
        sendto(s, req.data(), (int)req.size(), 0, to, tolen);
        DWORD tmo = (DWORD)(3000 << (attempt + a)); SetRcvTimeout(s, tmo);
        u64 until = NowMs() + tmo;
        while (NowMs() < until) {
            n = recv(s, resp, 2048, 0);
            if (n >= 8 && RdU32(resp + 4) == tid) return true;
            if (n < 0) break;
        }
    }
    return false;
}

// One BEP 15 announce over one address family (fam 4 or 6). IPv6 (WP4): same packets, the response carries 18-byte peers (BEP 15 / BEP 7 convention: the socket's family decides).
// Returns false and sets r.msg on failure; dnsFail tells the caller that the name had no address of this family at all.
static bool UdpAnnounceFam(const AnnounceJob& j, AnnounceResult& r, int fam, const std::string& host, const std::string& port, bool& dnsFail) {
    dnsFail = false;
    addrinfo hints = {}, *res = nullptr; hints.ai_family = fam == 6 ? AF_INET6 : AF_INET; hints.ai_socktype = SOCK_DGRAM;
    if (NetLookup(host.c_str(), port.c_str(), &hints, &res) != 0 || !res) { dnsFail = true; r.msg = L"DNS lookup failed"; return false; }
    if (fam == 6) { // 64:ff9b::/96 (NAT64): an IPv4-only tracker behind the carrier's translator would answer with 6-byte peers on this socket; the plain IPv4 announce already covers it
        static const uint8_t nat64[12] = { 0, 0x64, 0xff, 0x9b, 0, 0, 0, 0, 0, 0, 0, 0 }; const uint8_t* b = (const uint8_t*)&((sockaddr_in6*)res->ai_addr)->sin6_addr;
        if (b[0] == 0x00 && b[1] == 0x64 && b[2] == 0xff && b[3] == 0x9b && !memcmp(b + 4, nat64 + 4, 8)) { freeaddrinfo(res); dnsFail = true; r.msg = L"NAT64 address"; return false; }
    }
    SOCKET s = socket(fam == 6 ? AF_INET6 : AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) { freeaddrinfo(res); r.msg = L"Socket error"; return false; }
    if (NetBound() && !NetBindLocal(s, fam == 6)) { closesocket(s); freeaddrinfo(res); dnsFail = fam == 6; r.msg = fam == 6 ? L"Bound adapter has no IPv6 address" : L"Bound adapter has no IPv4 address"; return false; }
    char resp[2048]; int n = 0; bool ok = false;
    uint32_t tid = Rand32();
    bytes req; PutU64(req, 0x41727101980ULL); PutU32(req, 0); PutU32(req, tid);
    if (UdpRoundTrip(s, res->ai_addr, (int)res->ai_addrlen, req, resp, n, tid, 0) && n >= 16 && RdU32(resp) == 0) {
        bytes conn(resp + 8, 8);
        tid = Rand32();
        bytes a = conn; PutU32(a, 1); PutU32(a, tid); a += j.ih; a += g_peerId;
        PutU64(a, (uint64_t)j.down); PutU64(a, (uint64_t)j.left); PutU64(a, (uint64_t)j.up);
        int ev = j.event == "completed" ? 1 : j.event == "started" ? 2 : j.event == "stopped" ? 3 : 0; PutU32(a, ev);
        PutU32(a, 0); PutU32(a, Rand32()); PutU32(a, j.event == "stopped" ? 0 : 200); PutU16(a, (uint16_t)j.port);
        if (UdpRoundTrip(s, res->ai_addr, (int)res->ai_addrlen, a, resp, n, tid, 0)) {
            uint32_t action = RdU32(resp);
            if (action == 1 && n >= 20) {
                ok = true; r.interval = (int)RdU32(resp + 8); r.leechers = (int)RdU32(resp + 12); r.seeds = (int)RdU32(resp + 16);
                if (fam == 6) for (int i = 20; i + 18 <= n; i += 18) r.peers.push_back(Addr::Compact6(resp + i));
                else for (int i = 20; i + 6 <= n; i += 6) r.peers.push_back(Addr::Compact(resp + i));
            } else if (action == 3) { r.msg = L"Tracker: " + FromUtf8(std::string(resp + 8, n - 8)); }
        } else r.msg = L"Timed out";
    } else r.msg = L"Timed out";
    closesocket(s); freeaddrinfo(res);
    r.ok = ok; return ok;
}

// IPv6 is tried only when this phone has a global IPv6 source address (HaveGlobalV6) and the setting trk6 (default on) allows it.
static bool WantV6Trackers() { return TuneInt("trk6", 1, 0, 1) && HaveGlobalV6() && (!NetBound() || NetBoundHas6()); }

// followV6: set when the IPv4 announce is finished and an IPv6 announce to the same host should follow (the caller posts the IPv4 result first, so a black-holed IPv6 path never delays it)
static void UdpAnnounce(const AnnounceJob& j, AnnounceResult& r, bool& followV6) {
    followV6 = false;
    if (NetBlocked()) { r.ok = false; r.msg = L"Blocked: bound network adapter is down"; return; }
    if (NetProxyActive() && NetProxyTrackers()) { r.ok = false; r.msg = L"UDP tracker skipped: a proxy is active"; return; }
    std::string rest = j.url.substr(6); size_t sl = rest.find('/'); std::string hostport = rest.substr(0, sl);
    size_t col = hostport.rfind(':'); if (col == std::string::npos || (hostport[0] == '[' && hostport.find(']') > col)) { r.ok = false; r.msg = L"No port in URL"; return; }
    std::string host = hostport.substr(0, col), port = hostport.substr(col + 1);
    bool lit6 = !host.empty() && host[0] == '[';
    if (lit6) { host = host.substr(1); if (!host.empty() && host.back() == ']') host.pop_back(); } // udp://[2001:db8::1]:6969/announce
    bool dnsFail = false;
    if (lit6) { // IPv6-only tracker address: this IS the announce
        if (!HaveGlobalV6()) { r.ok = false; r.msg = L"IPv6 tracker: no IPv6 connectivity"; return; }
        UdpAnnounceFam(j, r, 6, host, port, dnsFail); return;
    }
    bool v4 = UdpAnnounceFam(j, r, 4, host, port, dnsFail);
    bool want6 = j.event != "stopped" && WantV6Trackers();
    if (!v4 && dnsFail && want6) { AnnounceResult r6; r6.tid = r.tid; r6.url = r.url; bool d6; r6.alt = r.alt; if (UdpAnnounceFam(j, r6, 6, host, port, d6)) { r = r6; return; } } // name has only an AAAA record
    if (want6) followV6 = true;
}
// second step of a dual-stack UDP announce: peers go straight to the torrent (PostExtraPeers); never changes the tracker's status line
static void UdpAnnounceV6Follow(const AnnounceJob& j) {
    std::string rest = j.url.substr(6); size_t sl = rest.find('/'); std::string hostport = rest.substr(0, sl); size_t col = hostport.rfind(':'); if (col == std::string::npos) return;
    AnnounceResult r6; r6.tid = j.tid; r6.url = j.url; r6.ok = false; r6.interval = 0; r6.seeds = r6.leechers = -1; bool d6 = false;
    if (UdpAnnounceFam(j, r6, 6, hostport.substr(0, col), hostport.substr(col + 1), d6) && !r6.peers.empty() && g_running) { g_diag.trkPeers += (int)r6.peers.size(); g_diag.trk6Peers += (int)r6.peers.size(); PostExtraPeers(j.tid, r6.peers, 1); }
    if (!d6) { if (r6.ok) g_diag.trk6Ok++; else g_diag.trk6Fail++; }
}

// bounded worker pool: at most 96 announces run at once, the rest wait in a queue
static CRITICAL_SECTION g_acs; static bool g_acsInit = false; static std::deque<AnnounceJob*> g_aq; static int g_aWorkers = 0;
static const int MAX_ANNOUNCE_THREADS = 96;
int AnnounceLoad() { if (!g_acsInit) return 0; EnterCriticalSection(&g_acs); int n = g_aWorkers + (int)g_aq.size(); LeaveCriticalSection(&g_acs); return n; }
static DWORD WINAPI AnnounceThread(LPVOID) {
    for (;;) {
        EnterCriticalSection(&g_acs);
        if (g_aq.empty()) { g_aWorkers--; LeaveCriticalSection(&g_acs); return 0; }
        AnnounceJob* j = g_aq.front(); g_aq.pop_front();
        LeaveCriticalSection(&g_acs);
        AnnounceResult r; r.tid = j->tid; r.url = j->url; r.alt = j->alt; r.ok = false; r.interval = 0; r.seeds = r.leechers = -1; bool follow6 = false; u64 t0 = NowMs();
        if (j->url.compare(0, 6, "udp://") == 0) UdpAnnounce(*j, r, follow6); else HttpAnnounce(*j, r);
        if (j->event != "stopped") { if (r.ok) { g_diag.trkOk++; (j->url.compare(0, 6, "udp://") == 0 ? g_diag.trkUdpOk : g_diag.trkHttpOk)++; g_diag.trkPeers += (int)r.peers.size(); } else g_diag.trkFail++; if (!j->alt) TrackerHealthNote(j->url, r.ok, (int)(NowMs() - t0)); }
        if (j->event != "stopped" && g_running) PostAnnounceResult(r);
        if (follow6 && g_running && !j->alt) UdpAnnounceV6Follow(*j);
        delete j;
    }
}

void StartAnnounce(Torrent* t, int idx, const char* event) {
    AnnounceJob* j = new AnnounceJob; j->tid = t->id; j->url = t->trackers[idx].url; j->ih = t->ih; j->port = ExtPort();
    j->down = t->downloaded; j->up = t->uploaded; j->event = event ? event : "";
    int64_t left = 0;
    if (t->hasMeta) { for (int i = 0; i < t->numPieces; i++) if (t->pprio[i] && !t->have[i]) left += (i == t->numPieces - 1) ? t->total - (int64_t)i * t->pieceLen : t->pieceLen; }
    else left = 16384; // unknown size: report something non-zero so trackers treat us as a leecher
    j->left = left;
    if (!g_acsInit) { InitializeCriticalSection(&g_acs); g_acsInit = true; } // first call happens on the engine thread / under g_cs
    EnterCriticalSection(&g_acs);
    AnnounceJob* j2 = nullptr; if (t->hyb.size() == 32 && !t->isPrivate && !t->trackers[idx].tail) { j2 = new AnnounceJob(*j); j2->ih = t->hyb.substr(0, 20); j2->alt = true; } // hybrid: the same tracker, the v2 swarm
    if (j->event == "stopped") g_aq.push_front(j); else g_aq.push_back(j);
    if (j2) { if (j2->event == "stopped") g_aq.push_front(j2); else g_aq.push_back(j2); }
    bool spawn = g_aWorkers < MAX_ANNOUNCE_THREADS; if (spawn) g_aWorkers++;
    LeaveCriticalSection(&g_acs);
    if (spawn) {
        HANDLE h = CreateThread(nullptr, 256 * 1024, AnnounceThread, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
        if (h) CloseHandle(h); else { EnterCriticalSection(&g_acs); g_aWorkers--; LeaveCriticalSection(&g_acs); }
    }
}

// ================================================================ UPnP IGD
static std::wstring g_upnpControl, g_upnpService, g_upnpLocalIp; static int g_upnpPort = 0;

static std::string XmlTag(const std::string& x, const std::string& tag, size_t from = 0, size_t* at = nullptr) {
    size_t a = x.find("<" + tag + ">", from); if (a == std::string::npos) return "";
    a += tag.size() + 2; size_t b = x.find("</" + tag + ">", a); if (b == std::string::npos) return "";
    if (at) *at = b; return x.substr(a, b - a);
}

static bool UpnpSoap(const std::wstring& action, const std::string& args) {
    std::string svc = ToUtf8(g_upnpService);
    std::string body = "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:" + ToUtf8(action) + " xmlns:u=\"" + svc + "\">" + args + "</u:" + ToUtf8(action) + "></s:Body></s:Envelope>";
    std::wstring hdr = L"Content-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"" + g_upnpService + L"#" + action + L"\"\r\n";
    bytes resp; std::wstring err;
    LanScope ls; return HttpGet(g_upnpControl, resp, err, 5000, L"POST", body, hdr);
}

static std::string MapArgs(int port, const char* proto) {
    char b[1024];
    snprintf(b, sizeof b, "<NewRemoteHost></NewRemoteHost><NewExternalPort>%d</NewExternalPort><NewProtocol>%s</NewProtocol><NewInternalPort>%d</NewInternalPort><NewInternalClient>%s</NewInternalClient><NewEnabled>1</NewEnabled><NewPortMappingDescription>" APP_NAME_A " %s</NewPortMappingDescription><NewLeaseDuration>0</NewLeaseDuration>",
             port, proto, port, ToUtf8(g_upnpLocalIp).c_str(), proto);
    return b;
}

static DWORD WINAPI UpnpThread(LPVOID arg) {
    int port = (int)(intptr_t)arg;
    { Lock l; g_upnpStatus = L"UPnP: searching\x2026"; }
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in mc = {}; mc.sin_family = AF_INET; mc.sin_port = htons(1900); inet_pton(AF_INET, "239.255.255.250", &mc.sin_addr);
    const char* sts[] = { "urn:schemas-upnp-org:device:InternetGatewayDevice:1", "urn:schemas-upnp-org:service:WANIPConnection:1", "urn:schemas-upnp-org:device:InternetGatewayDevice:2" };
    for (auto st : sts) {
        char msg[512]; snprintf(msg, sizeof msg, "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\nST: %s\r\n\r\n", st);
        sendto(s, msg, (int)strlen(msg), 0, (sockaddr*)&mc, sizeof mc);
    }
    SetRcvTimeout(s, 3000);
    std::vector<std::string> locations; u64 until = NowMs() + 3500;
    while (NowMs() < until && g_running) {
        char buf[2048]; sockaddr_in from; socklen_t fl = sizeof from; int n = recvfrom(s, buf, sizeof buf - 1, 0, (sockaddr*)&from, &fl);
        if (n <= 0) break; buf[n] = 0; std::string r(buf);
        std::string low = r; for (auto& c : low) c = (char)tolower((unsigned char)c);
        size_t p = low.find("\nlocation:"); if (p == std::string::npos) continue;
        size_t e = r.find("\r", p + 10); std::string loc = r.substr(p + 10, e - p - 10); while (!loc.empty() && loc[0] == ' ') loc.erase(0, 1);
        if (std::find(locations.begin(), locations.end(), loc) == locations.end()) locations.push_back(loc);
    }
    closesocket(s);
    bool mapped = false;
    for (auto& loc : locations) {
        bytes xml; std::wstring err; LanScope ls; if (!HttpGet(FromUtf8(loc), xml, err, 5000)) continue;
        const char* types[] = { "urn:schemas-upnp-org:service:WANIPConnection:2", "urn:schemas-upnp-org:service:WANIPConnection:1", "urn:schemas-upnp-org:service:WANPPPConnection:1" };
        std::string ctrl, svc;
        for (auto ty : types) {
            size_t at = xml.find(std::string(">") + ty + "<"); if (at == std::string::npos) continue;
            size_t end = xml.find("</service>", at); std::string block = xml.substr(at, end == std::string::npos ? std::string::npos : end - at);
            ctrl = XmlTag(block, "controlURL"); svc = ty; if (!ctrl.empty()) break;
        }
        if (ctrl.empty()) continue;
        // resolve control URL against the description location
        std::string base = XmlTag(xml, "URLBase"); if (base.empty()) { size_t p = loc.find('/', 8); base = loc.substr(0, p); }
        while (!base.empty() && base.back() == '/') base.pop_back();
        std::string full = ctrl.compare(0, 4, "http") == 0 ? ctrl : base + (ctrl[0] == '/' ? "" : "/") + ctrl;
        // local IP facing the gateway
        std::string hostp = loc.substr(7); hostp = hostp.substr(0, hostp.find('/')); std::string gwHost = hostp.substr(0, hostp.find(':'));
        SOCKET t = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); sockaddr_in g = {}; g.sin_family = AF_INET; g.sin_port = htons(1900); inet_pton(AF_INET, gwHost.c_str(), &g.sin_addr);
        connect(t, (sockaddr*)&g, sizeof g); sockaddr_in me; socklen_t ml = sizeof me; getsockname(t, (sockaddr*)&me, &ml); closesocket(t);
        char ipb[32]; inet_ntop(AF_INET, &me.sin_addr, ipb, sizeof ipb);
        g_upnpControl = FromUtf8(full); g_upnpService = FromUtf8(svc); g_upnpLocalIp = FromUtf8(ipb);
        bool a = UpnpSoap(L"AddPortMapping", MapArgs(port, "TCP"));
        bool b = UpnpSoap(L"AddPortMapping", MapArgs(port, "UDP"));
        if (a || b) { mapped = true; g_upnpPort = port; break; }
    }
    { Lock l; g_upnpStatus = mapped ? L"UPnP: port mapped" : (locations.empty() ? L"UPnP: no router found" : L"UPnP: router refused"); }
    return 0;
}

static std::atomic<bool> g_upnpBusy{false};
static DWORD WINAPI UpnpThreadGuard(LPVOID arg) { DWORD r = UpnpThread(arg); g_upnpBusy = false; return r; }
void StartUpnp(int port) { // one discovery at a time (a network change can ask again while the last one is still waiting for the router)
    bool exp = false; if (!g_upnpBusy.compare_exchange_strong(exp, true)) return;
    HANDLE h = CreateThread(nullptr, 256 * 1024, UpnpThreadGuard, (LPVOID)(intptr_t)port, 0, nullptr); if (h) CloseHandle(h); else g_upnpBusy = false;
}
void StopUpnp() {
    if (!g_upnpPort || g_upnpControl.empty()) return;
    char b[512];
    for (const char* proto : { "TCP", "UDP" }) {
        snprintf(b, sizeof b, "<NewRemoteHost></NewRemoteHost><NewExternalPort>%d</NewExternalPort><NewProtocol>%s</NewProtocol>", g_upnpPort, proto);
        UpnpSoap(L"DeletePortMapping", b);
    }
}

// ================================================================ HTTP range fetch (web seeds, BEP 19) - worker threads
bool HttpFetchRange(const std::string& url, int64_t from, int64_t len, bytes& out, std::wstring& err) {
#ifdef BITTI_ANDROID
    return NetHttpRange(url, from, len, out, err, 30000); // keep-alive pool, multi-piece ranges (engine_priv.cpp)
#else
    wchar_t hdr[128]; swprintf(hdr, 128, L"Range: bytes=%lld-%lld\r\n", (long long)from, (long long)(from + len - 1));
    int code = 0; out.clear();
    bool ok = HttpGet(FromUtf8(url), out, err, 30000, L"GET", "", hdr, (size_t)len + 1024, &code);
    if (!ok) { if (err.empty()) err = L"HTTP error"; return false; }
    if (code == 200) { // server ignored Range: only usable when we asked from the start
        if (from != 0 || (int64_t)out.size() < len) { err = L"Server does not support byte ranges"; return false; }
        out.resize((size_t)len); return true;
    }
    if ((int64_t)out.size() != len) { err = L"Short HTTP response"; return false; }
    return true;
#endif
}
// plain GET (tracker lists, a magnet's own source)
bool HttpFetch(const std::string& url, bytes& out, std::wstring& err, size_t maxBody) {
    out.clear(); return HttpGet(FromUtf8(url), out, err, 20000, L"GET", "", L"", maxBody, nullptr);
}

// ================================================================ NAT-PMP (RFC 6886) port mapping
#ifdef _WIN32
#include <iphlpapi.h>
static uint32_t DefaultGateway() {
    MIB_IPFORWARDROW row = {}; DWORD dst = 0x08080808; // route towards a public address
    if (GetBestRoute(dst, 0, &row) != NO_ERROR) return 0;
    return ntohl(row.dwForwardNextHop);
}
#else
static uint32_t DefaultGateway() {
    FILE* f = fopen("/proc/net/route", "r"); if (!f) return 0;
    char line[256]; uint32_t gw = 0;
    while (fgets(line, sizeof line, f)) { char ifn[64]; unsigned d, g, fl; if (sscanf(line, "%63s %x %x %x", ifn, &d, &g, &fl) == 4 && d == 0 && g) { gw = ntohl(g); break; } }
    fclose(f); return gw;
}
// Android 10+ hides /proc/net/route from apps: guess the router as "<our /24>.1" from the address the default route uses (a wrong guess only costs a few seconds of NAT-PMP timeouts)
static uint32_t GuessGateway() {
    SOCKET t = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); if (t == INVALID_SOCKET) return 0;
    sockaddr_in g = {}; g.sin_family = AF_INET; g.sin_port = htons(53); inet_pton(AF_INET, "8.8.8.8", &g.sin_addr); uint32_t gw = 0;
    if (connect(t, (sockaddr*)&g, sizeof g) == 0) { sockaddr_in me = {}; socklen_t ml = sizeof me; if (getsockname(t, (sockaddr*)&me, &ml) == 0) { uint32_t ip = ntohl(me.sin_addr.s_addr);
        bool priv = (ip >> 24) == 10 || (ip >> 20) == 0xAC1 || (ip >> 16) == 0xC0A8; if (priv) gw = (ip & 0xFFFFFF00u) | 1; } }
    closesocket(t); return gw;
}
#endif
std::wstring g_natpmpStatus;
static std::atomic<int> g_natpmpPort{0};
// one request with RFC retry schedule (250 ms doubling, up to 9 tries); returns response length
static int NatPmpRequest(SOCKET s, const sockaddr_in& gw, const bytes& req, char* resp, int maxTries) {
    for (int k = 0; k < maxTries && g_running; k++) {
        sendto(s, req.data(), (int)req.size(), 0, (const sockaddr*)&gw, sizeof gw);
        SetRcvTimeout(s, 250u << k);
        sockaddr_in from; socklen_t fl = sizeof from;
        int n = recvfrom(s, resp, 64, 0, (sockaddr*)&from, &fl);
        if (n >= 8 && from.sin_addr.s_addr == gw.sin_addr.s_addr && (uint8_t)resp[1] == (uint8_t)(128 + (uint8_t)req[1])) return n;
    }
    return 0;
}
static std::atomic<int> g_extPort{0};
int ExtPort() { int e = g_extPort; return e > 0 ? e : g_port; }
static bool NatPmpMap(SOCKET s, const sockaddr_in& gw, int op, int port, uint32_t life, uint32_t& granted, int* ext = nullptr) {
    bytes q; q += (char)0; q += (char)op; PutU16(q, 0); PutU16(q, (uint16_t)port); PutU16(q, (uint16_t)(ext && *ext ? *ext : port)); PutU32(q, life);
    char r[64]; int n = NatPmpRequest(s, gw, q, r, 9);
    if (n < 16 || RdU16(r + 2) != 0) return false;
    granted = RdU32(r + 12); if (ext) *ext = RdU16(r + 10); return true;
}
static DWORD WINAPI NatPmpThread(LPVOID arg) {
    int port = (int)(intptr_t)arg;
    uint32_t gwip = DefaultGateway();
#ifndef _WIN32
    if (!gwip) gwip = GuessGateway();
    if (getenv("BITTI_NATPMP_GW")) gwip = ntohl(inet_addr(getenv("BITTI_NATPMP_GW"))); // test harness
#endif
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (NetBound()) { // VPN adapter: talk only through it, to the first address of its network (the convention of WireGuard VPNs with port forwarding)
        sockaddr_in me = {}; socklen_t ml = sizeof me; gwip = 0;
        if (!NetBindLocal(s, false) || getsockname(s, (sockaddr*)&me, &ml) != 0) { closesocket(s); Lock l; g_natpmpStatus = L"VPN port: adapter not connected"; return 0; }
        gwip = (ntohl(me.sin_addr.s_addr) & 0xFFFFFF00u) | 1;
    }
    if (!gwip) { closesocket(s); Lock l; g_natpmpStatus = L"NAT-PMP: no gateway"; return 0; }
    sockaddr_in gw = {}; gw.sin_family = AF_INET; gw.sin_port = htons(5351); gw.sin_addr.s_addr = htonl(gwip);
    bytes q0; q0 += (char)0; q0 += (char)0; char r[64];
    int n = NatPmpRequest(s, gw, q0, r, 4); // external address (also tells us whether NAT-PMP exists at all)
    if (n < 12) { closesocket(s); Lock l; g_natpmpStatus = L"NAT-PMP: not supported"; return 0; }
    char ext[32]; snprintf(ext, sizeof ext, "%u.%u.%u.%u", (uint8_t)r[8], (uint8_t)r[9], (uint8_t)r[10], (uint8_t)r[11]);
    while (g_running && g_natpmpPort == port) {
        uint32_t lt1 = 0, lt2 = 0;
        int xp = g_extPort; bool a = NatPmpMap(s, gw, 2, port, 7200, lt1, &xp), b = NatPmpMap(s, gw, 1, port, 7200, lt2, &xp); // TCP, UDP: the gateway may hand out another public port
        int now = (a || b) && xp > 0 && xp != port ? xp : 0; bool changed = now != g_extPort; g_extPort = now;
        { Lock l; g_natpmpStatus = (a || b) ? (now ? L"NAT-PMP: public port " + std::to_wstring(now) + L" (" : L"NAT-PMP: mapped (") + FromUtf8(ext) + L")" : L"NAT-PMP: refused";
          if (changed) for (auto t : g_torrents) for (auto& tr : t->trackers) if (tr.startedSent && !tr.busy) tr.next = 0; } // tell the trackers the port that really works
        uint32_t life = std::max<uint32_t>(20, std::min(a ? lt1 : 7200, b ? lt2 : 7200));
        for (uint32_t k = 0; k < life && g_running && g_natpmpPort == port; k++) Sleep(500); // renew at half the lifetime
    }
    if (g_natpmpPort == 0) g_extPort = 0;
    uint32_t dummy; NatPmpMap(s, gw, 2, port, 0, dummy); NatPmpMap(s, gw, 1, port, 0, dummy); // delete (best effort)
    closesocket(s); return 0;
}
void StartNatPmp(int port) { g_natpmpPort = port; HANDLE h = CreateThread(nullptr, 0, NatPmpThread, (LPVOID)(intptr_t)port, 0, nullptr); if (h) CloseHandle(h); }
void StopNatPmp() { g_natpmpPort = 0; }
