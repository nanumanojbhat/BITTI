// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// gui_rss.cpp - RSS 2.0 / Atom reader with rule-based auto-downloading.
// Threading: feeds and .torrent files are fetched on short-lived worker threads that only touch their own heap Job;
// the finished Job is posted to the main window (WM_RSS_JOB) and merged on the UI thread.
#include "gui.h"
#include <winhttp.h>

bool NetOwnHttpNeeded(); bool NetBlocked(); // engine_priv.cpp
bool NetHttpGet(const std::string& url, bytes& body, std::wstring& err, int timeoutMs, const std::string& method, const std::string& post, const std::string& hdrs, size_t maxBody, int* status);
namespace rss {

static std::vector<Feed> g_feeds;
static std::vector<Rule> g_rules;
static std::set<std::string> g_done;            // processed item keys (downloaded, or handled once by a rule)
static std::vector<std::string> g_doneOrder;    // insertion order, to cap the set
static std::set<std::string> g_pending;         // .torrent downloads in flight
static std::wstring g_path;
static int g_nextId = 1, g_nextUid = 1, g_active = 0;
static bool g_dirty = false, g_inited = false, g_soon = false;
static unsigned long long g_startTick = 0, g_lastSave = 0;
// view state (UI thread)
static int g_selFeed = 0, g_selItem = 0;
static RectF g_feedPane = {}, g_itemPane = {};
static const float ROWH = 56, FROWH = 48, PANE = 272;

struct Job {
    HWND hwnd = nullptr; int kind = 0; // 0 feed, 1 .torrent file
    int feedId = 0; std::wstring url; bool ok = false; std::wstring err; bytes body;
    std::vector<Item> items; std::wstring feedTitle; bool looksLikeFeed = false;
    std::string key; std::wstring title, link, category, saveDir, ruleName; bool manual = false;
};

// ================================================================ small helpers
static std::wstring Lower(std::wstring s) { for (auto& c : s) c = towlower(c); return s; }
static std::wstring Trim(const std::wstring& s) { size_t a = 0, b = s.size(); while (a < b && iswspace(s[a])) a++; while (b > a && iswspace(s[b - 1])) b--; return s.substr(a, b - a); }
static bool StartsWithI(const std::wstring& s, const wchar_t* p) { size_t n = wcslen(p); return s.size() >= n && _wcsnicmp(s.c_str(), p, n) == 0; }
static std::string ItemKey(const Item& it) { return ToUtf8(!it.guid.empty() ? it.guid : !it.url.empty() ? it.url : !it.link.empty() ? it.link : it.title); }
static void MarkDone(const std::string& k) {
    if (k.empty() || g_done.count(k)) return;
    g_done.insert(k); g_doneOrder.push_back(k); g_dirty = true;
    while (g_doneOrder.size() > 10000) { g_done.erase(g_doneOrder.front()); g_doneOrder.erase(g_doneOrder.begin()); }
}
static Feed* FeedById(int id) { for (auto& f : g_feeds) if (f.id == id) return &f; return nullptr; }
const Feed* FindFeed(int id) { return FeedById(id); }
const std::vector<Feed>& Feeds() { return g_feeds; }
const std::vector<Rule>& Rules() { return g_rules; }
int SelectedFeed() { return g_selFeed; }
static bool FindItem(int uid, Feed*& f, Item*& it) {
    for (auto& ff : g_feeds) for (auto& ii : ff.items) if (ii.uid == uid) { f = &ff; it = &ii; return true; }
    f = nullptr; it = nullptr; return false;
}
static std::wstring FeedName(const Feed& f) {
    if (!f.title.empty()) return f.title;
    URL_COMPONENTS uc = {}; uc.dwStructSize = sizeof uc; uc.dwHostNameLength = (DWORD)-1;
    if (WinHttpCrackUrl(f.url.c_str(), (DWORD)f.url.size(), 0, &uc) && uc.lpszHostName && uc.dwHostNameLength) return std::wstring(uc.lpszHostName, uc.dwHostNameLength);
    return f.url;
}
static std::wstring Ago(int64_t t) {
    if (t <= 0) return L"";
    int64_t d = NowUnix() - t; wchar_t b[64];
    if (d < 0) d = 0;
    if (d < 60) return L"just now";
    if (d < 3600) { swprintf(b, 64, L"%lld min ago", (long long)(d / 60)); return b; }
    if (d < 86400) { swprintf(b, 64, L"%lld h ago", (long long)(d / 3600)); return b; }
    if (d < 86400 * 14) { swprintf(b, 64, L"%lld d ago", (long long)(d / 86400)); return b; }
    return DateStr(t);
}

// ================================================================ HTTP (worker threads only)
static bool HttpGet(const std::wstring& url, bytes& out, std::wstring& err, size_t cap) {
    if (NetOwnHttpNeeded() || NetBlocked()) { // user configured a proxy or chose a VPN adapter: go through BITTI's own proxy-aware client, never WinHTTP's system route
        int st = 0; bytes body;
        bool ok = NetHttpGet(ToUtf8(url), body, err, 20000, "GET", "", "Accept: application/rss+xml, application/atom+xml, application/xml, text/xml, application/x-bittorrent, */*;q=0.8\r\n", cap, &st);
        if (ok && st >= 200 && st < 300) { out = body; return true; }
        if (err.empty()) { wchar_t m[64]; swprintf(m, 64, L"The server answered HTTP %d", st); err = m; }
        return false;
    }
    URL_COMPONENTS uc = {}; uc.dwStructSize = sizeof uc;
    uc.dwSchemeLength = (DWORD)-1; uc.dwHostNameLength = (DWORD)-1; uc.dwUrlPathLength = (DWORD)-1; uc.dwExtraInfoLength = (DWORD)-1;
    if (!WinHttpCrackUrl(url.c_str(), (DWORD)url.size(), 0, &uc) || !uc.lpszHostName || !uc.dwHostNameLength) { err = L"Not a valid web address"; return false; }
    if (uc.nScheme != INTERNET_SCHEME_HTTP && uc.nScheme != INTERNET_SCHEME_HTTPS) { err = L"Only http and https links are supported"; return false; }
    std::wstring host(uc.lpszHostName, uc.dwHostNameLength), path;
    if (uc.lpszUrlPath) path.assign(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (uc.lpszExtraInfo) path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    if (path.empty()) path = L"/";
    HINTERNET s = WinHttpOpen(APP_NAME_W L"/" APP_VERSION_W, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) s = WinHttpOpen(APP_NAME_W L"/" APP_VERSION_W, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) { err = L"Networking is unavailable"; return false; }
    WinHttpSetTimeouts(s, 10000, 15000, 20000, 30000);
    DWORD dec = WINHTTP_DECOMPRESSION_FLAG_ALL; WinHttpSetOption(s, WINHTTP_OPTION_DECOMPRESSION, &dec, sizeof dec); // Windows 8.1+, harmless elsewhere
    bool ok = false; DWORD code = 0;
    if (HINTERNET c = WinHttpConnect(s, host.c_str(), uc.nPort, 0)) {
        if (HINTERNET r = WinHttpOpenRequest(c, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)) {
            const wchar_t* hdr = L"Accept: application/rss+xml, application/atom+xml, application/xml, text/xml, application/x-bittorrent, */*;q=0.8\r\n";
            if (WinHttpSendRequest(r, hdr, (DWORD)-1, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr)) {
                DWORD sz = sizeof code; WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &sz, WINHTTP_NO_HEADER_INDEX);
                DWORD avail = 0; bool tooBig = false;
                while (WinHttpQueryDataAvailable(r, &avail) && avail) {
                    size_t o = out.size(); out.resize(o + avail); DWORD rd = 0;
                    if (!WinHttpReadData(r, &out[o], avail, &rd)) { out.resize(o); break; }
                    out.resize(o + rd); if (out.size() > cap) { tooBig = true; break; }
                }
                if (tooBig) err = L"The response is too large";
                else if (code >= 200 && code < 300) ok = true;
                else { wchar_t m[64]; swprintf(m, 64, L"The server answered HTTP %u", (unsigned)code); err = m; }
            } else err = L"Could not reach the server";
            WinHttpCloseHandle(r);
        }
        WinHttpCloseHandle(c);
    } else err = L"Could not reach the server";
    WinHttpCloseHandle(s);
    return ok;
}

// ================================================================ tolerant RSS / Atom parsing (pure functions, worker thread)
static std::wstring DecodeBody(const bytes& b) {
    if (b.size() >= 2 && (uint8_t)b[0] == 0xFF && (uint8_t)b[1] == 0xFE) return std::wstring((const wchar_t*)(b.data() + 2), (b.size() - 2) / 2);
    if (b.size() >= 2 && (uint8_t)b[0] == 0xFE && (uint8_t)b[1] == 0xFF) { std::wstring w; for (size_t i = 2; i + 1 < b.size(); i += 2) w += (wchar_t)(((uint8_t)b[i] << 8) | (uint8_t)b[i + 1]); return w; }
    size_t st = (b.size() >= 3 && (uint8_t)b[0] == 0xEF && (uint8_t)b[1] == 0xBB && (uint8_t)b[2] == 0xBF) ? 3 : 0;
    std::string head = b.substr(st, 200); for (auto& c : head) c = (char)tolower((unsigned char)c);
    UINT cp = 0;
    if (head.find("encoding=\"iso-8859-1\"") != std::string::npos || head.find("encoding='iso-8859-1'") != std::string::npos) cp = 28591;
    else if (head.find("windows-1252") != std::string::npos) cp = 1252;
    if (cp) { int n = MultiByteToWideChar(cp, 0, b.data() + st, (int)(b.size() - st), nullptr, 0); std::wstring w(n > 0 ? n : 0, 0); if (n > 0) MultiByteToWideChar(cp, 0, b.data() + st, (int)(b.size() - st), &w[0], n); return w; }
    return FromUtf8(b.substr(st));
}
static bool NameAt(const std::wstring& s, size_t p, const wchar_t* name) { // s[p..] starts with name followed by a tag delimiter
    size_t n = wcslen(name); if (p + n > s.size() || _wcsnicmp(s.c_str() + p, name, n) != 0) return false;
    if (p + n == s.size()) return true; wchar_t c = s[p + n]; return c == L'>' || c == L'/' || iswspace(c);
}
static size_t SkipCdata(const std::wstring& s, size_t p) { // p at "<![CDATA[": returns index after "]]>"
    size_t e = s.find(L"]]>", p + 9); return e == std::wstring::npos ? s.size() : e + 3;
}
// Finds the next <name ...> element in [from, to). Fills the opening-tag text and the raw inner content.
static bool NextElem(const std::wstring& s, size_t from, size_t to, const wchar_t* name, std::wstring& tag, std::wstring& inner, size_t& after, size_t* start = nullptr) {
    size_t p = from;
    while (p < to) {
        size_t lt = s.find(L'<', p); if (lt == std::wstring::npos || lt >= to) return false;
        if (s.compare(lt, 9, L"<![CDATA[") == 0) { p = SkipCdata(s, lt); continue; }
        if (s.compare(lt, 4, L"<!--") == 0) { size_t e = s.find(L"-->", lt + 4); p = e == std::wstring::npos ? to : e + 3; continue; }
        if (!NameAt(s, lt + 1, name)) { p = lt + 1; continue; }
        // end of the opening tag (respecting quoted attribute values)
        size_t q = lt + 1; wchar_t quote = 0;
        for (; q < to; q++) { wchar_t c = s[q]; if (quote) { if (c == quote) quote = 0; } else if (c == L'"' || c == L'\'') quote = c; else if (c == L'>') break; }
        if (q >= to) return false;
        tag = s.substr(lt, q - lt + 1); if (start) *start = lt;
        if (s[q - 1] == L'/') { inner.clear(); after = q + 1; return true; }
        // matching close tag, skipping CDATA sections
        size_t r = q + 1, close = std::wstring::npos;
        while (r < to) {
            size_t l2 = s.find(L'<', r); if (l2 == std::wstring::npos || l2 >= to) break;
            if (s.compare(l2, 9, L"<![CDATA[") == 0) { r = SkipCdata(s, l2); continue; }
            if (s[l2 + 1] == L'/' && NameAt(s, l2 + 2, name)) { close = l2; break; }
            r = l2 + 1;
        }
        if (close == std::wstring::npos) { inner = s.substr(q + 1, to - q - 1); after = to; return true; }
        inner = s.substr(q + 1, close - q - 1);
        size_t gt = s.find(L'>', close); after = gt == std::wstring::npos ? to : gt + 1;
        return true;
    }
    return false;
}
static std::wstring Entities(const std::wstring& s) {
    std::wstring o; o.reserve(s.size());
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] != L'&') { o += s[i]; continue; }
        size_t e = s.find(L';', i); if (e == std::wstring::npos || e - i > 10) { o += s[i]; continue; }
        std::wstring n = s.substr(i + 1, e - i - 1);
        if (n == L"amp") o += L'&'; else if (n == L"lt") o += L'<'; else if (n == L"gt") o += L'>'; else if (n == L"quot") o += L'"'; else if (n == L"apos") o += L'\'';
        else if (n == L"nbsp") o += L' ';
        else if (n.size() > 1 && n[0] == L'#') {
            unsigned long v = (n[1] == L'x' || n[1] == L'X') ? wcstoul(n.c_str() + 2, nullptr, 16) : wcstoul(n.c_str() + 1, nullptr, 10);
            if (v == 0 || v > 0x10FFFF) { o += s.substr(i, e - i + 1); i = e; continue; }
            if (v >= 0x10000) { v -= 0x10000; o += (wchar_t)(0xD800 + (v >> 10)); o += (wchar_t)(0xDC00 + (v & 0x3FF)); } else o += (wchar_t)v;
        } else { o += s.substr(i, e - i + 1); }
        i = e;
    }
    return o;
}
static std::wstring Text(const std::wstring& raw) { // CDATA kept literally, tags dropped, entities decoded, whitespace collapsed
    std::wstring o; size_t p = 0;
    while (p < raw.size()) {
        size_t lt = raw.find(L'<', p);
        if (lt == std::wstring::npos) { o += Entities(raw.substr(p)); break; }
        o += Entities(raw.substr(p, lt - p));
        if (raw.compare(lt, 9, L"<![CDATA[") == 0) { size_t e = raw.find(L"]]>", lt + 9); o += raw.substr(lt + 9, (e == std::wstring::npos ? raw.size() : e) - lt - 9); p = e == std::wstring::npos ? raw.size() : e + 3; }
        else { size_t gt = raw.find(L'>', lt); p = gt == std::wstring::npos ? raw.size() : gt + 1; }
    }
    std::wstring c; bool sp = false;
    for (wchar_t ch : o) { if (iswspace(ch)) { if (!c.empty()) sp = true; } else { if (sp) c += L' '; sp = false; c += ch; } }
    return c;
}
static std::wstring Attr(const std::wstring& tag, const wchar_t* name) {
    size_t n = wcslen(name), p = 0;
    while ((p = tag.find(name, p)) != std::wstring::npos) {
        bool startOk = p > 0 && (iswspace(tag[p - 1]));
        size_t q = p + n; while (q < tag.size() && iswspace(tag[q])) q++;
        if (startOk && q < tag.size() && tag[q] == L'=') {
            q++; while (q < tag.size() && iswspace(tag[q])) q++;
            if (q < tag.size() && (tag[q] == L'"' || tag[q] == L'\'')) { wchar_t qt = tag[q]; size_t e = tag.find(qt, q + 1); if (e != std::wstring::npos) return Entities(tag.substr(q + 1, e - q - 1)); }
        }
        p += n;
    }
    return L"";
}
static std::wstring Child(const std::wstring& s, const wchar_t* name, std::wstring* tagOut = nullptr) {
    std::wstring tag, inner; size_t after;
    if (!NextElem(s, 0, s.size(), name, tag, inner, after)) return L"";
    if (tagOut) *tagOut = tag;
    return Text(inner);
}

// ---------------------------------------------------------------- dates
static int64_t DaysFromCivil(int64_t y, unsigned m, unsigned d) {
    y -= m <= 2; int64_t era = (y >= 0 ? y : y - 399) / 400; unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1; unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}
static int64_t ParseDate(const std::wstring& in) {
    std::wstring s = Trim(in); if (s.empty()) return 0;
    int Y = 0, Mo = 0, D = 0, h = 0, mi = 0, se = 0; int64_t off = 0;
    if (s.size() >= 10 && iswdigit(s[0]) && s[4] == L'-') { // ISO 8601 / RFC 3339
        Y = _wtoi(s.c_str()); Mo = _wtoi(s.c_str() + 5); D = _wtoi(s.c_str() + 8);
        if (s.size() >= 16 && (s[10] == L'T' || s[10] == L' ')) { h = _wtoi(s.c_str() + 11); mi = _wtoi(s.c_str() + 14); if (s.size() >= 19 && s[16] == L':') se = _wtoi(s.c_str() + 17); }
        size_t z = s.find_first_of(L"Z+-", std::min<size_t>(16, s.size())); // zone follows the time (and optional fraction)
        if (z != std::wstring::npos && s[z] != L'Z') {
            const wchar_t* q = s.c_str() + z + 1; int oh = 0, om = 0;
            if (iswdigit(q[0]) && iswdigit(q[1])) { oh = (q[0] - L'0') * 10 + (q[1] - L'0'); const wchar_t* r = q + 2; if (*r == L':') r++; if (iswdigit(r[0]) && iswdigit(r[1])) om = (r[0] - L'0') * 10 + (r[1] - L'0'); }
            off = ((int64_t)oh * 3600 + om * 60) * (s[z] == L'-' ? -1 : 1);
        }
    } else { // RFC 822: [Wkd,] DD Mon YYYY HH:MM[:SS] ZONE
        std::vector<std::wstring> tok; std::wstring cur;
        for (wchar_t c : s) { if (iswspace(c) || c == L',') { if (!cur.empty()) tok.push_back(cur); cur.clear(); } else cur += c; }
        if (!cur.empty()) tok.push_back(cur);
        size_t i = 0; if (i < tok.size() && !iswdigit(tok[i][0])) i++;
        if (i + 2 >= tok.size()) return 0;
        D = _wtoi(tok[i].c_str());
        static const wchar_t* mons[] = { L"jan", L"feb", L"mar", L"apr", L"may", L"jun", L"jul", L"aug", L"sep", L"oct", L"nov", L"dec" };
        std::wstring mn = Lower(tok[i + 1].substr(0, 3)); for (int k = 0; k < 12; k++) if (mn == mons[k]) Mo = k + 1;
        Y = _wtoi(tok[i + 2].c_str()); if (Y < 100) Y += Y < 70 ? 2000 : 1900;
        if (i + 3 < tok.size()) { const std::wstring& t = tok[i + 3]; h = _wtoi(t.c_str()); size_t c1 = t.find(L':'); if (c1 != std::wstring::npos) { mi = _wtoi(t.c_str() + c1 + 1); size_t c2 = t.find(L':', c1 + 1); if (c2 != std::wstring::npos) se = _wtoi(t.c_str() + c2 + 1); } }
        if (i + 4 < tok.size()) {
            std::wstring z = tok[i + 4];
            if ((z[0] == L'+' || z[0] == L'-') && z.size() >= 5) { int64_t v = _wtoi(z.c_str() + 1); if (v < 0 || v > 1459) v = 0; off = ((v / 100) * 3600 + (v % 100) * 60) * (z[0] == L'-' ? -1 : 1); }
            else { static const struct { const wchar_t* n; int h; } zs[] = { {L"EST", -5}, {L"EDT", -4}, {L"CST", -6}, {L"CDT", -5}, {L"MST", -7}, {L"MDT", -6}, {L"PST", -8}, {L"PDT", -7} };
                for (auto& zz : zs) if (_wcsicmp(z.c_str(), zz.n) == 0) off = zz.h * 3600; }
        }
    }
    if (Y < 1971 || Mo < 1 || Mo > 12 || D < 1 || D > 31) return 0;
    return DaysFromCivil(Y, (unsigned)Mo, (unsigned)D) * 86400 + h * 3600 + mi * 60 + se - off;
}

static std::wstring FindMagnet(const std::wstring& block) {
    size_t p = block.find(L"magnet:?"); if (p == std::wstring::npos) return L"";
    size_t e = p; while (e < block.size() && block[e] != L'"' && block[e] != L'\'' && block[e] != L'<' && block[e] != L']' && !iswspace(block[e])) e++;
    std::wstring m = Entities(block.substr(p, e - p));
    return m.find(L"btih:") != std::wstring::npos ? m : L"";
}
static bool IsTorrentUrl(const std::wstring& u) {
    std::wstring l = Lower(u); size_t q = l.find_first_of(L"?#"); std::wstring path = q == std::wstring::npos ? l : l.substr(0, q);
    return path.size() > 8 && path.compare(path.size() - 8, 8, L".torrent") == 0;
}
static void ParseFeed(const bytes& body, std::vector<Item>& out, std::wstring& feedTitle, bool& looksLikeFeed) {
    std::wstring s = DecodeBody(body);
    std::wstring lowHead = Lower(s.substr(0, 4096));
    looksLikeFeed = lowHead.find(L"<rss") != std::wstring::npos || lowHead.find(L"<feed") != std::wstring::npos || lowHead.find(L"<rdf") != std::wstring::npos || lowHead.find(L"<channel") != std::wstring::npos;
    const wchar_t* itemTag = L"item";
    { std::wstring t, in; size_t a; if (!NextElem(s, 0, s.size(), L"item", t, in, a) && NextElem(s, 0, s.size(), L"entry", t, in, a)) itemTag = L"entry"; }
    // channel / feed title = first <title> before the first item
    { std::wstring t, in; size_t a, firstItem = s.size(); NextElem(s, 0, s.size(), itemTag, t, in, a, &firstItem);
      std::wstring tt, ti; size_t aa; if (NextElem(s, 0, firstItem, L"title", tt, ti, aa)) feedTitle = Text(ti); }
    size_t p = 0; std::wstring tag, inner; size_t after;
    while (out.size() < 500 && NextElem(s, p, s.size(), itemTag, tag, inner, after)) {
        p = after; Item it;
        it.title = Child(inner, L"title");
        it.guid = Child(inner, L"guid"); if (it.guid.empty()) it.guid = Child(inner, L"id");
        std::wstring date = Child(inner, L"pubDate"); if (date.empty()) date = Child(inner, L"published"); if (date.empty()) date = Child(inner, L"updated"); if (date.empty()) date = Child(inner, L"dc:date");
        it.date = ParseDate(date);
        std::wstring enclosure;
        { std::wstring et; Child(inner, L"enclosure", &et); if (!et.empty()) enclosure = Attr(et, L"url"); }
        // <link>: RSS text content, or Atom <link href rel type/>
        size_t lp = 0; std::wstring lt, li; size_t la;
        while (NextElem(inner, lp, inner.size(), L"link", lt, li, la)) {
            lp = la; std::wstring href = Attr(lt, L"href");
            if (!href.empty()) {
                std::wstring rel = Lower(Attr(lt, L"rel")), type = Lower(Attr(lt, L"type"));
                if (rel == L"enclosure" || type == L"application/x-bittorrent") { if (enclosure.empty()) enclosure = href; }
                else if (it.link.empty() && (rel.empty() || rel == L"alternate")) it.link = href;
            } else if (it.link.empty()) it.link = Text(li);
        }
        std::wstring magnet = Child(inner, L"torrent:magnetURI");
        if (magnet.empty() && StartsWithI(enclosure, L"magnet:")) magnet = enclosure;
        if (magnet.empty() && StartsWithI(it.link, L"magnet:")) magnet = it.link;
        if (magnet.empty()) magnet = FindMagnet(inner);
        if (magnet.empty()) { std::wstring ih = Child(inner, L"torrent:infoHash"); if (ih.size() == 40) magnet = L"magnet:?xt=urn:btih:" + ih + L"&dn=" + FromUtf8(UrlEncode(ToUtf8(it.title))); }
        if (!magnet.empty()) { it.url = magnet; it.magnet = true; }
        else if (!enclosure.empty()) it.url = enclosure;
        else if (IsTorrentUrl(it.link)) it.url = it.link;
        else it.url = it.link;
        if (it.title.empty()) it.title = it.url.empty() ? L"(untitled)" : it.url;
        if (!it.url.empty() || !it.link.empty()) out.push_back(it);
    }
}

static DWORD WINAPI Worker(LPVOID arg) {
    Job* j = (Job*)arg;
    j->ok = HttpGet(j->url, j->body, j->err, j->kind == 0 ? 16u * 1024 * 1024 : 32u * 1024 * 1024);
    if (j->ok && j->kind == 0) {
        ParseFeed(j->body, j->items, j->feedTitle, j->looksLikeFeed); j->body.clear(); j->body.shrink_to_fit();
        if (j->items.empty() && !j->looksLikeFeed) { j->ok = false; j->err = L"This address is not an RSS or Atom feed"; }
    }
    if (!PostMessageW(j->hwnd, WM_RSS_JOB, 0, (LPARAM)j)) delete j; // window gone: nobody will collect it
    return 0;
}
static bool Spawn(Job* j) {
    j->hwnd = g_hwnd;
    HANDLE th = CreateThread(nullptr, 0, Worker, j, 0, nullptr);
    if (!th) { delete j; return false; }
    CloseHandle(th); g_active++; return true;
}

// ================================================================ rules
static bool Glob(const wchar_t* p, const wchar_t* s) {
    const wchar_t* star = nullptr; const wchar_t* ss = nullptr;
    while (*s) {
        if (*p == L'*') { star = p++; ss = s; }
        else if (*p == *s) { p++; s++; }
        else if (star) { p = star + 1; s = ++ss; }
        else return false;
    }
    while (*p == L'*') p++;
    return !*p;
}
static bool PatternMatch(const std::wstring& pattern, const std::wstring& text) { // both lower-case; "a b|c" = (a AND b) OR c
    size_t s = 0;
    while (s <= pattern.size()) {
        size_t e = pattern.find(L'|', s); std::wstring alt = pattern.substr(s, e == std::wstring::npos ? std::wstring::npos : e - s);
        std::vector<std::wstring> terms; std::wstring cur;
        for (wchar_t c : alt) { if (iswspace(c)) { if (!cur.empty()) terms.push_back(cur); cur.clear(); } else cur += c; }
        if (!cur.empty()) terms.push_back(cur);
        if (!terms.empty()) {
            bool all = true;
            for (auto& t : terms) { bool hit = t.find(L'*') != std::wstring::npos ? Glob((L"*" + t + L"*").c_str(), text.c_str()) : text.find(t) != std::wstring::npos; if (!hit) { all = false; break; } }
            if (all) return true;
        }
        if (e == std::wstring::npos) break; s = e + 1;
    }
    return false;
}
bool Matches(const Rule& r, const Item& it, int feedId) {
    if (r.feedId && r.feedId != feedId) return false;
    std::wstring t = Lower(it.title), must = Lower(Trim(r.must)), no = Lower(Trim(r.mustNot));
    if (must.empty()) return false; // a rule without words matches nothing (use * to take everything on purpose)
    if (!PatternMatch(must, t)) return false;
    if (!no.empty() && PatternMatch(no, t)) return false;
    return true;
}

// ================================================================ downloading
static void Notify(const std::vector<std::wstring>& titles) {
    if (titles.empty()) return;
    if (titles.size() == 1) { ShowToast(L"RSS \x00B7 added " + titles[0], L"", nullptr, 5000); NotifyBalloon(L"RSS download started", titles[0]); }
    else {
        std::wstring b; for (size_t i = 0; i < titles.size() && i < 3; i++) { if (!b.empty()) b += L"\n"; b += titles[i]; }
        if (titles.size() > 3) b += L"\n+" + std::to_wstring(titles.size() - 3) + L" more";
        ShowToast(L"RSS \x00B7 added " + std::to_wstring(titles.size()) + L" torrents", L"", nullptr, 5000); NotifyBalloon(L"RSS downloads started", b);
    }
}
static Rule* RuleByName(const std::wstring& n) { for (auto& r : g_rules) if (r.name == n) return &r; return nullptr; }

// interactive add of downloaded .torrent bytes (mirrors AddFromPath)
static void AddDataInteractive(const bytes& data, const std::wstring& fallbackName) {
    PendingAdd pa; std::wstring err;
    if (!eng::PeekTorrent(data, pa.name, pa.files, err, &pa.hash)) { ShowToast(L"Not a valid torrent: " + err); return; }
    for (auto& t : G.list) if (t.hashHex == pa.hash) { std::wstring e2; eng::AddTorrentData(data, L"", true, e2); ShowToast(L"Already in your list \x2014 trackers merged"); G.sel = {t.id}; G.focus = t.id; return; }
    if (pa.name.empty()) pa.name = fallbackName;
    Settings s = eng::GetSettings();
    pa.data = data; pa.prio.assign(pa.files.size(), 1);
    if (s.askOnAdd) { g_addQueue.push_back(pa); if (!ModalActive()) OpenModal(M_ADD); }
    else { int id = eng::AddTorrentData(data, s.downloadDir, s.startPaused, err); ShowToast(id ? L"Added " + pa.name : err); }
}

// returns true when something was handed to the engine right away (magnets); .torrent files report later
static bool StartDownload(const Feed& f, const Item& it, const Rule* r, bool manual, std::vector<std::wstring>* added) {
    std::string key = ItemKey(it);
    if (it.url.empty()) { if (manual) ShowToast(L"This item has no download link"); else MarkDone(key); return false; }
    if (g_pending.count(key)) { if (manual) ShowToast(L"Already fetching this one\x2026"); return false; }
    Settings s = eng::GetSettings();
    if (it.magnet) {
        if (manual) { AddFromMagnet(ToUtf8(it.url)); MarkDone(key); return true; }
        std::wstring err; std::wstring dir = r && !r->saveDir.empty() ? r->saveDir : s.downloadDir;
        int id = eng::AddMagnet(ToUtf8(it.url), dir, s.startPaused, err, r ? r->category : L"");
        MarkDone(key);
        if (id && err.empty()) { if (Rule* rr = r ? RuleByName(r->name) : nullptr) rr->matched++; if (added) added->push_back(it.title); g_dirty = true; return true; }
        if (!id) ShowToast(L"RSS \x00B7 " + err);
        return false;
    }
    if (!StartsWithI(it.url, L"http://") && !StartsWithI(it.url, L"https://")) { if (manual) ShowToast(L"Unsupported link in this item"); else MarkDone(key); return false; }
    Job* j = new Job; j->kind = 1; j->feedId = f.id; j->url = it.url; j->key = key; j->title = it.title; j->link = it.link; j->manual = manual;
    if (r) { j->category = r->category; j->saveDir = r->saveDir; j->ruleName = r->name; }
    if (!Spawn(j)) { if (manual) ShowToast(L"Could not start the download"); return false; }
    g_pending.insert(key);
    return false;
}

// tags matching items and auto-downloads the unprocessed ones; returns how many were started
static int ApplyRules(Feed& f, std::vector<std::wstring>& added) {
    int started = 0;
    for (auto& it : f.items) {
        it.rule.clear();
        for (auto& r : g_rules) {
            if (!r.enabled || Trim(r.name).empty()) continue;
            if (!Matches(r, it, f.id)) continue;
            it.rule = r.name;
            std::string k = ItemKey(it);
            if (!g_done.count(k) && !g_pending.count(k)) { Rule copy = r; StartDownload(f, it, &copy, false, &added); started++; }
            break;
        }
    }
    return started;
}

// ================================================================ persistence
static void Save() {
    if (g_path.empty()) return;
    BVal d = BVal::Dict(); d["v"] = BVal::Int(1); d["next"] = BVal::Int(g_nextId);
    BVal fl = BVal::List();
    for (auto& f : g_feeds) {
        BVal x = BVal::Dict();
        x["id"] = BVal::Int(f.id); x["url"] = BVal::Str(ToUtf8(f.url)); x["title"] = BVal::Str(ToUtf8(f.title)); x["iv"] = BVal::Int(f.interval);
        x["en"] = BVal::Int(f.enabled); x["last"] = BVal::Int(f.lastFetch); x["err"] = BVal::Str(ToUtf8(f.error));
        BVal il = BVal::List();
        for (size_t i = 0; i < f.items.size() && i < 200; i++) {
            const Item& it = f.items[i]; BVal y = BVal::Dict();
            y["t"] = BVal::Str(ToUtf8(it.title)); y["l"] = BVal::Str(ToUtf8(it.link)); y["u"] = BVal::Str(ToUtf8(it.url)); y["g"] = BVal::Str(ToUtf8(it.guid));
            y["d"] = BVal::Int(it.date); y["m"] = BVal::Int(it.magnet);
            il.l.push_back(y);
        }
        x["items"] = il; fl.l.push_back(x);
    }
    d["feeds"] = fl;
    BVal rl = BVal::List();
    for (auto& r : g_rules) {
        BVal x = BVal::Dict();
        x["n"] = BVal::Str(ToUtf8(r.name)); x["must"] = BVal::Str(ToUtf8(r.must)); x["not"] = BVal::Str(ToUtf8(r.mustNot)); x["cat"] = BVal::Str(ToUtf8(r.category));
        x["dir"] = BVal::Str(ToUtf8(r.saveDir)); x["feed"] = BVal::Int(r.feedId); x["en"] = BVal::Int(r.enabled); x["cnt"] = BVal::Int(r.matched);
        rl.l.push_back(x);
    }
    d["rules"] = rl;
    BVal dl = BVal::List(); for (auto& k : g_doneOrder) dl.l.push_back(BVal::Str(k)); d["done"] = dl;
    if (WriteWholeFileAtomic(g_path, BEncode(d))) g_dirty = false;
    g_lastSave = GetTickCount64();
}
static std::wstring W8(const BVal& v, const char* k) { return FromUtf8(v.str(k)); }
void Init(const std::wstring& appDir) {
    g_path = appDir + L"\\rss.dat"; g_startTick = g_lastSave = GetTickCount64(); g_inited = true;
    bytes b; BVal d;
    if (!ReadWholeFile(g_path, b) || !BDecode(b, d) || d.t != BVal::DICT) return;
    g_nextId = (int)std::max<int64_t>(1, d.num("next", 1));
    if (const BVal* fl = d.get("feeds")) if (fl->t == BVal::LIST) for (auto& x : fl->l) {
        if (x.t != BVal::DICT) continue;
        Feed f; f.id = (int)x.num("id"); f.url = W8(x, "url"); f.title = W8(x, "title"); f.interval = (int)x.num("iv", 30); f.enabled = x.num("en", 1) != 0;
        f.lastFetch = x.num("last"); f.error = W8(x, "err");
        if (f.id <= 0 || f.url.empty()) continue;
        if (const BVal* il = x.get("items")) if (il->t == BVal::LIST) for (auto& y : il->l) {
            if (y.t != BVal::DICT) continue;
            Item it; it.uid = g_nextUid++; it.title = W8(y, "t"); it.link = W8(y, "l"); it.url = W8(y, "u"); it.guid = W8(y, "g"); it.date = y.num("d"); it.magnet = y.num("m") != 0;
            f.items.push_back(it);
        }
        g_nextId = std::max(g_nextId, f.id + 1);
        g_feeds.push_back(f);
    }
    if (const BVal* rl = d.get("rules")) if (rl->t == BVal::LIST) for (auto& x : rl->l) {
        if (x.t != BVal::DICT) continue;
        Rule r; r.name = W8(x, "n"); r.must = W8(x, "must"); r.mustNot = W8(x, "not"); r.category = W8(x, "cat"); r.saveDir = W8(x, "dir");
        r.feedId = (int)x.num("feed"); r.enabled = x.num("en", 1) != 0; r.matched = (int)x.num("cnt");
        g_rules.push_back(r);
    }
    if (const BVal* dl = d.get("done")) if (dl->t == BVal::LIST) for (auto& x : dl->l) if (x.t == BVal::STR && !g_done.count(x.s)) { g_done.insert(x.s); g_doneOrder.push_back(x.s); }
    // tag items for highlighting only; downloads wait for the next fetch
    for (auto& f : g_feeds) for (auto& it : f.items) for (auto& r : g_rules) if (r.enabled && !Trim(r.name).empty() && Matches(r, it, f.id)) { it.rule = r.name; break; }
}
void Shutdown() { if (g_inited && (g_dirty || !g_feeds.empty() || !g_rules.empty())) Save(); }

// ================================================================ scheduling
static void StartFetch(Feed& f) {
    Job* j = new Job; j->kind = 0; j->feedId = f.id; j->url = f.url;
    f.lastFetch = NowUnix();
    if (Spawn(j)) f.fetching = true; else f.error = L"Could not start a background fetch";
    g_dirty = true;
}
void Tick() {
    if (!g_inited) return;
    unsigned long long nowT = GetTickCount64();
    if (g_soon || nowT - g_startTick > 8000) { // give the engine a moment after launch
        int64_t now = NowUnix();
        for (auto& f : g_feeds) {
            if (g_active >= 3) break;
            if (!f.enabled || f.fetching) continue;
            int64_t iv = std::max(5, f.interval) * 60LL;
            if (now - f.lastFetch >= iv || f.lastFetch > now + 300) StartFetch(f);
        }
        bool anyWaiting = false; for (auto& f : g_feeds) if (f.enabled && !f.fetching && f.lastFetch == 0) anyWaiting = true;
        if (!anyWaiting) g_soon = false;
    }
    if (g_dirty && nowT - g_lastSave > 3000) Save();
}
void Refresh(int feedId) {
    for (auto& f : g_feeds) {
        if ((feedId != 0 && f.id != feedId) || f.fetching) continue;
        if (feedId == 0 && !f.enabled) continue;              // "refresh all" leaves paused feeds alone
        if (g_active < 3) StartFetch(f); else f.lastFetch = 0; // over the limit: Tick picks it up as soon as a slot frees
    }
    g_soon = true; Invalidate();
}

void OnJob(LPARAM lp) {
    Job* j = (Job*)lp; if (!j) return;
    g_active = std::max(0, g_active - 1);
    if (j->kind == 0) {
        Feed* f = FeedById(j->feedId);
        if (f) {
            f->fetching = false;
            if (!j->ok) {
                f->error = j->err;
                int64_t iv = std::max(5, f->interval) * 60LL; f->lastFetch = NowUnix() - iv + std::min<int64_t>(iv, 300); // retry in 5 minutes
            } else {
                f->error.clear(); if (!j->feedTitle.empty()) f->title = j->feedTitle;
                // merge: fresh items first (keeping their uid if known), then older items the feed no longer lists
                std::map<std::string, int> oldUid; for (auto& it : f->items) oldUid[ItemKey(it)] = it.uid;
                std::set<std::string> seen; std::vector<Item> merged;
                for (auto& it : j->items) { std::string k = ItemKey(it); if (seen.count(k)) continue; seen.insert(k); auto o = oldUid.find(k); it.uid = o != oldUid.end() ? o->second : g_nextUid++; merged.push_back(it); }
                for (auto& it : f->items) { std::string k = ItemKey(it); if (!seen.count(k) && merged.size() < 300) { seen.insert(k); merged.push_back(it); } }
                std::stable_sort(merged.begin(), merged.end(), [](const Item& a, const Item& b) { return a.date > b.date; });
                f->items.swap(merged);
                std::vector<std::wstring> added; ApplyRules(*f, added); Notify(added);
            }
            g_dirty = true;
        }
    } else {
        g_pending.erase(j->key);
        bool isTorrent = j->ok && !j->body.empty() && j->body[0] == 'd';
        if (!j->ok) { if (j->manual) ShowToast(L"Couldn\x2019t download \x201C" + j->title + L"\x201D: " + j->err); } // auto: retried on the next refresh
        else if (!isTorrent) {
            if (j->manual) {
                std::wstring link = !j->link.empty() ? j->link : j->url;
                ShowToast(L"That link is a web page, not a .torrent file", L"Open page", [link]() { ShellExecuteW(nullptr, L"open", link.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }, 6000);
            }
            MarkDone(j->key);
        } else if (j->manual) { MarkDone(j->key); AddDataInteractive(j->body, j->title); }
        else {
            Settings s = eng::GetSettings(); std::wstring err;
            int id = eng::AddTorrentData(j->body, j->saveDir.empty() ? s.downloadDir : j->saveDir, s.startPaused, err, nullptr, j->category);
            MarkDone(j->key);
            if (id && err.empty()) { if (Rule* r = RuleByName(j->ruleName)) r->matched++; Notify({j->title}); }
            else if (!id) ShowToast(L"RSS \x00B7 " + err);
        }
        g_dirty = true;
    }
    delete j;
    Invalidate();
}

// ================================================================ editing API (modals)
int AddFeed(const std::wstring& url, int interval) {
    for (auto& f : g_feeds) if (_wcsicmp(f.url.c_str(), url.c_str()) == 0) { g_selFeed = f.id; Refresh(f.id); return f.id; }
    Feed f; f.id = g_nextId++; f.url = url; f.interval = std::max(5, std::min(1440, interval));
    g_feeds.push_back(f); g_selFeed = f.id; G.rssScroll = 0; g_dirty = true;
    Refresh(f.id);
    return f.id;
}
void EditFeed(int id, const std::wstring& url, int interval, bool enabled) {
    Feed* f = FeedById(id); if (!f) return;
    bool changed = _wcsicmp(f->url.c_str(), url.c_str()) != 0;
    f->url = url; f->interval = std::max(5, std::min(1440, interval)); f->enabled = enabled; g_dirty = true;
    if (changed) { f->items.clear(); f->title.clear(); f->error.clear(); }
    if (changed || (enabled && f->lastFetch == 0)) Refresh(id);
}
void RemoveFeed(int id) {
    for (size_t i = 0; i < g_feeds.size(); i++) if (g_feeds[i].id == id) {
        Feed copy = g_feeds[i]; copy.fetching = false; // a fetch in flight finds no feed and is dropped
        g_feeds.erase(g_feeds.begin() + i); g_dirty = true;
        for (auto& r : g_rules) if (r.feedId == id) r.feedId = -id; // keep the rule but make it match nothing until the feed returns
        if (g_selFeed == id) g_selFeed = 0;
        ShowToast(L"Feed removed", L"Undo", [copy]() {
            if (FeedById(copy.id)) return;
            g_feeds.push_back(copy); for (auto& r : g_rules) if (r.feedId == -copy.id) r.feedId = copy.id;
            g_selFeed = copy.id; g_dirty = true; Invalidate(); }, 6000);
        Invalidate(); return;
    }
}
void SetRules(const std::vector<Rule>& rules) {
    g_rules = rules; g_dirty = true;
    std::vector<std::wstring> added; for (auto& f : g_feeds) ApplyRules(f, added);
    Notify(added); Save(); Invalidate();
}
int NewMatches() { int n = 0; for (auto& f : g_feeds) for (auto& it : f.items) if (!it.rule.empty() && !g_done.count(ItemKey(it))) n++; return n; }

// ================================================================ drawing
static void AddH(const RectF& r, int kind, int a = 0, int b = 0, const std::wstring& tip = L"") { G.hits.push_back({r, kind, a, b, tip}); }
static bool Hot(int kind, int a) { if (G.hot < 0 || G.hot >= (int)G.hits.size()) return false; const Hit& h = G.hits[G.hot]; return h.kind == kind && h.a == a; }
static void IconBtn(const RectF& r, wchar_t g, int act, const std::wstring& tip) {
    bool hot = Hot(H_BTN, act); if (hot) D::FillR(r, 7, 0xFFFFFF, 0.07f);
    D::Icon(g, r, hot ? C::text : C::text2, 15); AddH(r, H_BTN, act, 0, tip);
}
static void TextBtn(const RectF& r, wchar_t g, const std::wstring& label, int act, bool primary, const std::wstring& tip = L"") {
    bool hot = Hot(H_BTN, act);
    if (primary) D::GradR(r, 8, C::accent, hot ? 0x6E8CFF : C::accent, true);
    else { D::FillR(r, 8, hot ? C::raised : C::panel); D::StrokeR(r, 8, C::border2); }
    float tw = D::TextW(label, 12.5f, 600), total = tw + 22, x = r.l + (r.w() - total) / 2;
    D::Icon(g, RW(x, r.t, 16, r.h()), primary ? 0xFFFFFF : C::text2, 11);
    D::Text(label, RW(x + 22, r.t, tw + 4, r.h()), primary ? 0xFFFFFF : C::text, 12.5f, 600);
    AddH(r, H_BTN, act, 0, tip);
}

struct Row { const Feed* f; const Item* it; };
static std::vector<Row> BuildRows() {
    std::vector<Row> v; std::wstring q = Lower(G.search);
    for (auto& f : g_feeds) {
        if (g_selFeed && f.id != g_selFeed) continue;
        for (auto& it : f.items) { if (!q.empty() && Lower(it.title).find(q) == std::wstring::npos) continue; v.push_back({&f, &it}); }
    }
    if (!g_selFeed) std::stable_sort(v.begin(), v.end(), [](const Row& a, const Row& b) { return a.it->date > b.it->date; });
    return v;
}

void DrawToolbar(const RectF& r) {
    D::Fill(r, C::list);
    const Feed* f = g_selFeed ? FeedById(g_selFeed) : nullptr;
    std::wstring title = f ? FeedName(*f) : L"RSS";
    float tw = std::min(D::TextW(title, 19, 650), r.w() - 520);
    D::Text(title, RW(r.l + 22, r.t, tw + 2, r.h()), C::text, 19, 650);
    size_t n = BuildRows().size(); wchar_t b[32]; swprintf(b, 32, L"%d", (int)n);
    D::Text(b, RW(r.l + 30 + tw, r.t + 2, 60, r.h()), C::faint, 14, 500);
    float x = r.r - 16 - 112;
    TextBtn(RW(x, r.t + 13, 112, 32), IC::Add, L"Add feed", A_RSS_ADD_FEED, true, L"Follow a new RSS or Atom feed"); x -= 8 + 92;
    int active = 0; for (auto& ru : g_rules) if (ru.enabled) active++;
    TextBtn(RW(x, r.t + 13, 92, 32), IC::Filter, active ? L"Rules \x00B7 " + std::to_wstring(active) : L"Rules", A_RSS_RULES, false, L"Auto-download rules"); x -= 8 + 32;
    IconBtn(RW(x, r.t + 13, 32, 32), IC::Refresh, A_RSS_REFRESH, f ? L"Refresh this feed (F5)" : L"Refresh all feeds (F5)");
}

static void DrawEmptyState(const RectF& area) {
    float cx = (area.l + area.r) / 2, cy = (area.t + area.b) / 2 - 30;
    RectF ib = RW(cx - 30, cy - 92, 60, 60); D::FillR(ib, 16, C::accent, 0.14f); D::Icon(IC::Feed, ib, C::accent, 26);
    D::Text(L"Follow feeds, download automatically", RW(area.l, cy - 18, area.w(), 28), C::text, 17, 600, D::CENTER);
    D::Text(L"Add an RSS or Atom feed, then create rules that pick the releases you want. BITTI checks in the background.", RW(area.l + 40, cy + 12, area.w() - 80, 22), C::text2, 13, 400, D::CENTER);
    RectF b1 = RW(cx - 158, cy + 52, 150, 36), b2 = RW(cx + 8, cy + 52, 150, 36);
    TextBtn(b1, IC::Add, L"Add feed", A_RSS_ADD_FEED, true); TextBtn(b2, IC::Filter, L"Create a rule", A_RSS_RULES, false);
    D::Text(L"Rules: words must all appear \x00B7 | means or \x00B7 * is a wildcard (on its own: everything)", RW(area.l, cy + 108, area.w(), 20), C::faint, 12, 400, D::CENTER);
}

void DrawBody(const RectF& area) {
    D::Fill(area, C::list);
    G.sbContent[2] = 0; G.sbTrack[2] = RectF{};
    if (g_feeds.empty()) { g_feedPane = g_itemPane = RectF{}; DrawEmptyState(area); return; }
    // ---- feed pane
    RectF fp = R(area.l, area.t, area.l + PANE, area.b); g_feedPane = fp;
    D::Fill(fp, C::sidebar, 0.6f); D::Line(fp.r - 0.5f, fp.t, fp.r - 0.5f, fp.b, C::border);
    D::Text(L"Feeds", RW(fp.l + 20, fp.t + 10, 120, 20), C::faint, 11, 600);
    RectF rulesCard = RW(fp.l + 12, fp.b - 92, fp.w() - 24, 80);
    RectF list = R(fp.l, fp.t + 36, fp.r, rulesCard.t - 8);
    float total = (g_feeds.size() + 1) * (FROWH + 2);
    G.rssFeedScroll = std::max(0.f, std::min(G.rssFeedScroll, std::max(0.f, total - list.h())));
    D::PushClip(list);
    float y = list.t - G.rssFeedScroll;
    for (int i = -1; i < (int)g_feeds.size(); i++, y += FROWH + 2) {
        if (y > list.b) break; if (y + FROWH < list.t) continue;
        const Feed* f = i < 0 ? nullptr : &g_feeds[i]; int id = f ? f->id : 0;
        RectF row = RW(fp.l + 10, y, fp.w() - 20, FROWH); bool on = g_selFeed == id, hot = Hot(H_RSS_FEED, id);
        if (on) D::FillR(row, 8, C::sel); else if (hot) D::FillR(row, 8, C::hover);
        UINT32 col = !f ? C::accent : (!f->error.empty() ? C::err : (!f->enabled ? C::paused : C::accent));
        RectF ib = RW(row.l + 8, row.t + 10, 28, 28); D::FillR(ib, 8, col, 0.14f);
        D::Icon(!f ? IC::Library : (f->fetching ? IC::Refresh : (!f->error.empty() ? IC::Warning : IC::Feed)), ib, col, 13);
        std::wstring name = f ? FeedName(*f) : L"All feeds", sub; UINT32 sc = C::faint;
        size_t cnt = 0; if (f) cnt = f->items.size(); else for (auto& ff : g_feeds) cnt += ff.items.size();
        if (!f) sub = std::to_wstring(g_feeds.size()) + (g_feeds.size() == 1 ? L" feed \x00B7 " : L" feeds \x00B7 ") + std::to_wstring(cnt) + L" items";
        else if (f->fetching) { sub = L"Updating\x2026"; sc = C::accent; }
        else if (!f->error.empty()) { sub = f->error; sc = C::err; }
        else if (!f->enabled) sub = L"Paused \x00B7 " + std::to_wstring(cnt) + L" items";
        else sub = std::to_wstring(cnt) + L" items" + (f->lastFetch > 0 ? L" \x00B7 " + Ago(f->lastFetch) : L"");
        D::Text(name, RW(row.l + 46, row.t + 6, row.w() - 54, 20), on ? C::text : 0xC6CCDA, 13, on ? 600 : 500);
        D::Text(sub, RW(row.l + 46, row.t + 25, row.w() - 54, 16), sc, 11.5f);
        AddH(Isect(row, list), H_RSS_FEED, id, 0, f ? f->url : L"");
    }
    D::PopClip();
    // rules summary card
    D::FillR(rulesCard, 10, C::panel); D::StrokeR(rulesCard, 10, C::border);
    int active = 0, dl = 0; for (auto& r : g_rules) { if (r.enabled) active++; dl += r.matched; }
    D::Text(L"AUTO-DOWNLOAD", RW(rulesCard.l + 14, rulesCard.t + 10, 160, 16), C::faint, 11, 600);
    D::Text(g_rules.empty() ? L"No rules yet" : (std::to_wstring(active) + (active == 1 ? L" rule active" : L" rules active")), RW(rulesCard.l + 14, rulesCard.t + 28, rulesCard.w() - 28, 22), C::text, 13.5f, 600);
    D::Text(g_rules.empty() ? L"Create one to grab new items" : (std::to_wstring(dl) + L" downloaded so far"), RW(rulesCard.l + 14, rulesCard.t + 50, rulesCard.w() - 110, 18), C::text2, 11.5f);
    RectF mb = RW(rulesCard.r - 86, rulesCard.t + 44, 74, 26); bool mh = Hot(H_BTN, A_RSS_RULES);
    D::FillR(mb, 7, C::accent, mh ? 0.3f : 0.16f); D::Text(g_rules.empty() ? L"Create" : L"Manage", mb, C::accent, 12, 700, D::CENTER); AddH(mb, H_BTN, A_RSS_RULES);

    // ---- items pane
    RectF ip = R(fp.r, area.t, area.r, area.b); g_itemPane = ip;
    std::vector<Row> rows = BuildRows();
    if (rows.empty()) {
        const Feed* f = g_selFeed ? FeedById(g_selFeed) : nullptr;
        bool fetching = false; for (auto& ff : g_feeds) if ((!f || &ff == f) && ff.fetching) fetching = true;
        std::wstring msg = !G.search.empty() ? L"No item matches \x201C" + G.search + L"\x201D" : fetching ? L"Fetching the feed\x2026" : (f && !f->error.empty() ? f->error : L"No items yet");
        float cy = (ip.t + ip.b) / 2 - 20;
        D::Icon(fetching ? IC::Refresh : (f && !f->error.empty() ? IC::Warning : IC::Feed), RW((ip.l + ip.r) / 2 - 30, cy - 46, 60, 40), f && !f->error.empty() ? C::err : C::faint, 26);
        D::Text(msg, RW(ip.l + 30, cy, ip.w() - 60, 26), C::text2, 15, 500, D::CENTER);
        if (f && !f->error.empty() && !fetching) { RectF rb = RW((ip.l + ip.r) / 2 - 60, cy + 40, 120, 32); TextBtn(rb, IC::Refresh, L"Try again", A_RSS_REFRESH, false); }
        return;
    }
    RectF body = R(ip.l, ip.t + 4, ip.r, ip.b);
    float content = rows.size() * ROWH + 8;
    float maxS = std::max(0.f, content - body.h()); G.rssScroll = std::max(0.f, std::min(G.rssScroll, maxS));
    D::PushClip(body);
    int first = std::max(0, (int)(G.rssScroll / ROWH));
    for (int i = first; i < (int)rows.size(); i++) {
        float ry = body.t + 4 + i * ROWH - G.rssScroll; if (ry > body.b) break;
        const Feed& f = *rows[i].f; const Item& it = *rows[i].it;
        RectF row = RW(ip.l + 8, ry, ip.w() - 22, ROWH - 4);
        std::string key = ItemKey(it); bool done = g_done.count(key) > 0, pend = g_pending.count(key) > 0, matched = !it.rule.empty();
        bool on = g_selItem == it.uid, hot = Hot(H_RSS_ITEM, it.uid) || Hot(H_RSS_DL, it.uid);
        if (on) D::FillR(row, 8, C::sel); else if (matched) D::FillR(row, 8, C::accent, hot ? 0.11f : 0.07f); else if (hot) D::FillR(row, 8, C::hover);
        if (matched) D::FillR(RW(row.l, row.t + 10, 3, row.h() - 20), 1.5f, C::accent);
        if (on && GetFocus() == g_hwnd && G.kbdNav) D::StrokeR(row, 8, C::accent, 1, 0.55f);
        AddH(Isect(row, body), H_RSS_ITEM, it.uid, 0, it.title.size() > 64 ? it.title.substr(0, 160) : L"");
        UINT32 ic = done ? C::seed : (matched ? C::accent : C::text2);
        RectF ib = RW(row.l + 10, row.t + 12, 28, 28); D::FillR(ib, 8, ic, 0.13f); D::Icon(done ? IC::Check : (it.magnet ? IC::Magnet : IC::Document), ib, ic, 12);
        float tx = row.l + 50, tw = row.w() - 50 - 250;
        D::Text(it.title, RW(tx, row.t + 7, tw, 20), C::text, 13.5f, 600);
        std::wstring sub; if (!g_selFeed) sub = FeedName(f) + L"  \x00B7  ";
        sub += it.magnet ? L"Magnet" : (IsTorrentUrl(it.url) ? L".torrent" : L"Link");
        D::Text(sub, RW(tx, row.t + 28, tw, 16), C::faint, 11.5f);
        if (matched) { float sw = std::min(D::TextW(sub, 11.5f), tw * 0.6f); std::wstring rl = L"\x00B7  Rule: " + it.rule; D::Text(rl, RW(tx + sw + 8, row.t + 28, tw - sw - 8, 16), C::accent, 11.5f, 600); }
        D::Text(it.date ? Ago(it.date) : L"\x2014", RW(row.r - 246, row.t, 110, row.h()), C::text2, 12, 400, D::RIGHT);
        RectF pill = RW(row.r - 122, row.t + (row.h() - 28) / 2, 110, 28); bool ph = Hot(H_RSS_DL, it.uid);
        if (pend) { D::FillR(pill, 14, 0xFFFFFF, 0.05f); D::Text(L"Fetching\x2026", pill, C::text2, 12, 600, D::CENTER); }
        else if (done) { D::FillR(pill, 14, C::seed, ph ? 0.22f : 0.12f); D::Text(L"\x2713  Added", pill, C::seed, 12, 600, D::CENTER); AddH(Isect(pill, body), H_RSS_DL, it.uid, 0, L"Add it again"); }
        else { if (ph) D::GradR(pill, 14, C::accent, 0x6E8CFF, true); else D::FillR(pill, 14, C::accent, 0.85f); D::Icon(IC::Down, RW(pill.l + 14, pill.t, 14, pill.h()), 0xFFFFFF, 10); D::Text(L"Download", RW(pill.l + 32, pill.t, pill.w() - 40, pill.h()), 0xFFFFFF, 12, 600); AddH(Isect(pill, body), H_RSS_DL, it.uid, 0, it.magnet ? L"Add this magnet link" : L"Fetch the .torrent and add it"); }
    }
    D::PopClip();
    if (maxS > 0) DrawVScroll(2, R(ip.r - 12, body.t, ip.r, body.b), content, G.rssScroll);
}

// ================================================================ input
static void DownloadUid(int uid) {
    Feed* f; Item* it; if (!FindItem(uid, f, it)) return;
    Feed fc = *f; Item ic = *it; // StartDownload may open a modal; work on copies
    StartDownload(fc, ic, nullptr, true, nullptr);
    Invalidate();
}
bool Click(const Hit& h, bool dbl) {
    switch (h.kind) {
    case H_RSS_FEED: if (g_selFeed != h.a) { g_selFeed = h.a; G.rssScroll = 0; } return true;
    case H_RSS_ITEM: g_selItem = h.a; G.kbdNav = false; if (dbl) DownloadUid(h.a); return true;
    case H_RSS_DL: g_selItem = h.a; DownloadUid(h.a); return true;
    }
    return false;
}
bool RightClick(const Hit& h, int px, int py) {
    POINT p = {px, py}; ClientToScreen(g_hwnd, &p);
    if (h.kind == H_RSS_FEED && h.a > 0) {
        int fid = h.a; g_selFeed = fid; Invalidate();
        const Feed* f = FeedById(fid); if (!f) return true;
        HMENU m = CreatePopupMenu();
        AppendMenuW(m, MF_STRING, 1, L"Refresh now\tF5");
        AppendMenuW(m, MF_STRING, 2, L"Edit feed\x2026");
        AppendMenuW(m, MF_STRING, 3, L"Copy feed address");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING, 4, L"Remove feed");
        int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, g_hwnd, nullptr); DestroyMenu(m);
        f = FeedById(fid); if (!f) return true; // re-resolve: the menu loop may have merged a fetch
        if (c == 1) Refresh(fid);
        else if (c == 2) OpenModal(M_RSS_FEED, fid);
        else if (c == 3) { ClipboardSetText(f->url); ShowToast(L"Feed address copied"); }
        else if (c == 4) RemoveFeed(fid);
        return true;
    }
    if (h.kind == H_RSS_ITEM || h.kind == H_RSS_DL) {
        int uid = h.a; g_selItem = uid; Invalidate();
        Feed* f; Item* it; if (!FindItem(uid, f, it)) return true;
        bool web = StartsWithI(it->link, L"http://") || StartsWithI(it->link, L"https://");
        HMENU m = CreatePopupMenu();
        AppendMenuW(m, MF_STRING, 1, L"Download\tEnter");
        AppendMenuW(m, MF_STRING | (web ? 0 : MF_GRAYED), 2, L"Open page in browser");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING | (it->url.empty() ? MF_GRAYED : 0), 3, it->magnet ? L"Copy magnet link" : L"Copy download link");
        AppendMenuW(m, MF_STRING, 4, L"Copy title");
        int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, g_hwnd, nullptr); DestroyMenu(m);
        if (!FindItem(uid, f, it)) return true;
        if (c == 1) DownloadUid(uid);
        else if (c == 2) { std::wstring l = it->link; ShellExecuteW(nullptr, L"open", l.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }
        else if (c == 3) { std::wstring u = it->url; if (it->magnet) G.lastClipOffered = u; ClipboardSetText(u); ShowToast(L"Link copied"); }
        else if (c == 4) { ClipboardSetText(it->title); ShowToast(L"Title copied"); }
        return true;
    }
    return false;
}
bool Key(WPARAM vk) {
    if (vk == VK_F5) { Refresh(g_selFeed); return true; }
    std::vector<Row> rows = BuildRows();
    if (vk == VK_RETURN) { if (g_selItem) DownloadUid(g_selItem); return true; }
    int d = vk == VK_UP ? -1 : vk == VK_DOWN ? 1 : vk == VK_PRIOR ? -10 : vk == VK_NEXT ? 10 : vk == VK_HOME ? -100000 : vk == VK_END ? 100000 : 0;
    if (!d) return false;
    if (rows.empty()) return true;
    int cur = -1; for (int i = 0; i < (int)rows.size(); i++) if (rows[i].it->uid == g_selItem) cur = i;
    int n = cur < 0 ? 0 : std::max(0, std::min((int)rows.size() - 1, cur + d));
    g_selItem = rows[n].it->uid; G.kbdNav = true;
    float h = g_itemPane.h() - 4, top = n * ROWH + 4;
    if (top < G.rssScroll) G.rssScroll = std::max(0.f, top - 4); else if (top + ROWH > G.rssScroll + h) G.rssScroll = top + ROWH - h;
    return true;
}
void Wheel(float x, float y, float delta) {
    if (g_feedPane.in(x, y)) G.rssFeedScroll = std::max(0.f, G.rssFeedScroll + delta);
    else G.rssScroll = std::max(0.f, G.rssScroll + delta);
}

} // namespace rss
