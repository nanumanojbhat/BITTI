// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// engine_irc.cpp - IRC announce monitor (autobrr-style) and optional external-engine hand-off (aria2 / WebTorrent CLI)
#include "engine.h"
#include "internal.h"
#include <regex>
#include <atomic>
#include <deque>

// ================================================================= IRC announce
static std::atomic<bool> g_ircRun(false); static HANDLE g_ircThread = nullptr; static CRITICAL_SECTION g_ircCs; static bool g_ircCsInit = false;
struct IrcLock { IrcLock() { if (!g_ircCsInit) { InitializeCriticalSection(&g_ircCs); g_ircCsInit = true; } EnterCriticalSection(&g_ircCs); } ~IrcLock() { LeaveCriticalSection(&g_ircCs); } };
static std::wstring g_ircStatus = L"Off"; static std::deque<std::wstring> g_ircLog; static std::set<std::string> g_ircSeen; static std::deque<int64_t> g_ircAdds;

static void IrcLogLine(const std::wstring& s) {
    IrcLock l; g_ircLog.push_back(s); while (g_ircLog.size() > 200) g_ircLog.pop_front();
}
static void IrcSetStatus(const std::wstring& s) { IrcLock l; g_ircStatus = s; }
static std::string XS(const Settings& s, const char* k, const char* d = "") { auto it = s.x.find(k); return it == s.x.end() ? std::string(d) : it->second; }

static std::string StripIrcFormatting(const std::string& in) {
    std::string o; for (size_t i = 0; i < in.size(); i++) {
        unsigned char c = in[i];
        if (c == 0x03) { int n = 0; while (i + 1 < in.size() && isdigit((unsigned char)in[i + 1]) && n < 2) { i++; n++; } if (i + 2 < in.size() && in[i + 1] == ',' && isdigit((unsigned char)in[i + 2])) { i += 2; n = 1; while (i + 1 < in.size() && isdigit((unsigned char)in[i + 1]) && n < 2) { i++; n++; } } continue; }
        if (c == 0x02 || c == 0x0F || c == 0x16 || c == 0x1D || c == 0x1F || c == 0x1E || c == 0x11) continue;
        o += (char)c;
    }
    return o;
}
static std::vector<std::string> SplitCsv(const std::string& s) { std::vector<std::string> v; size_t p = 0; while (p <= s.size()) { size_t e = s.find(',', p); if (e == std::string::npos) e = s.size(); std::string t = s.substr(p, e - p); while (!t.empty() && isspace((unsigned char)t.front())) t.erase(0, 1); while (!t.empty() && isspace((unsigned char)t.back())) t.pop_back(); if (!t.empty()) v.push_back(t); p = e + 1; } return v; }

// An announce line is accepted when it matches the include filter (if set), does not match the exclude filter, and yields a URL.
static bool IrcExtract(const Settings& s, const std::string& line, std::string& url) {
    try {
        std::string inc = XS(s, "irc_filter"), exc = XS(s, "irc_exclude"), ur = XS(s, "irc_url_regex");
        if (!inc.empty() && !std::regex_search(line, std::regex(inc, std::regex::icase | std::regex::ECMAScript))) return false;
        if (!exc.empty() && std::regex_search(line, std::regex(exc, std::regex::icase | std::regex::ECMAScript))) return false;
        std::smatch m;
        if (ur.empty()) ur = "(magnet:\\?[^\\s]+|https?://[^\\s]+)";
        if (!std::regex_search(line, m, std::regex(ur, std::regex::icase | std::regex::ECMAScript))) return false;
        url = m.size() > 1 ? m[1].str() : m[0].str();
        while (!url.empty() && (url.back() == '.' || url.back() == ',' || url.back() == ')' || url.back() == '>' || url.back() == '"' || url.back() == '\'')) url.pop_back();
        std::string tmpl = XS(s, "irc_url_template"); if (!tmpl.empty()) { size_t k = tmpl.find("{url}"); if (k != std::string::npos) tmpl.replace(k, 5, url); url = tmpl; }
        return !url.empty();
    } catch (...) { return false; }
}
static bool IrcHandleAnnounce(const Settings& s, const std::string& sender, const std::string& target, const std::string& text) {
    std::string only = XS(s, "irc_announcer"); if (!only.empty()) { bool ok = false; for (auto& a : SplitCsv(only)) { std::string l1 = a, l2 = sender; for (auto& c : l1) c = (char)tolower((unsigned char)c); for (auto& c : l2) c = (char)tolower((unsigned char)c); if (l1 == l2) ok = true; } if (!ok) return false; }
    std::string clean = StripIrcFormatting(text), url; if (!IrcExtract(s, clean, url)) return false;
    { IrcLock l; if (g_ircSeen.count(url)) return false; g_ircSeen.insert(url); if (g_ircSeen.size() > 5000) g_ircSeen.clear();
      int64_t now = UnixNow(); while (!g_ircAdds.empty() && now - g_ircAdds.front() > 3600) g_ircAdds.pop_front(); int cap = atoi(XS(s, "irc_max_per_hour", "20").c_str()); if (cap > 0 && (int)g_ircAdds.size() >= cap) { return false; } g_ircAdds.push_back(now); }
    std::wstring err, save = s.downloadDir, cat = FromUtf8(XS(s, "irc_category")); int id = 0; bool paused = XS(s, "irc_paused") == "1";
    if (url.compare(0, 7, "magnet:") == 0) id = eng::AddMagnet(url, save, paused, err, cat);
    else {
        bytes body; int status = 0; if (!NetHttpGet(url, body, err, 30000, "GET", "", "", 8u << 20, &status)) { IrcLogLine(L"Fetch failed: " + err); return false; }
        if (status && status != 200) { IrcLogLine(L"Fetch failed: HTTP " + std::to_wstring(status)); return false; }
        id = eng::AddTorrentData(body, save, paused, err, nullptr, cat);
    }
    IrcLogLine((id > 0 ? L"Added: " : L"Not added (" + err + L"): ") + FromUtf8(clean.substr(0, 160)));
    if (id > 0) EnginePushEvent(L"IRC announce", FromUtf8(clean.substr(0, 120)));
    return id > 0;
}

static bool IrcSend(NetStream* ns, const std::string& line) { std::string l = line + "\r\n"; return NetStreamWrite(ns, l.data(), l.size()); }

static DWORD WINAPI IrcMain(LPVOID) {
    int backoff = 5;
    while (g_ircRun) {
        Settings s = eng::GetSettings(); std::string host = XS(s, "irc_host"), nick = XS(s, "irc_nick", "bitti"), pass = XS(s, "irc_pass"); int port = atoi(XS(s, "irc_port", "6697").c_str()); bool tls = XS(s, "irc_tls", "1") != "0";
        std::vector<std::string> chans = SplitCsv(XS(s, "irc_channels")); std::string nsPass = XS(s, "irc_nickserv");
        if (host.empty() || chans.empty()) { IrcSetStatus(L"Not configured (server and channels needed)"); for (int i = 0; i < 20 && g_ircRun; i++) Sleep(250); if (XS(eng::GetSettings(), "irc_host").empty()) continue; else continue; }
        IrcSetStatus(L"Connecting to " + FromUtf8(host) + L"…");
        std::wstring err; NetStream* ns = NetStreamOpen(host, port, tls, 20000, err);
        if (!ns) { IrcSetStatus(L"Connect failed: " + err); IrcLogLine(L"Connect failed: " + err); for (int i = 0; i < backoff * 4 && g_ircRun; i++) Sleep(250); backoff = std::min(backoff * 2, 300); continue; }
        if (!pass.empty()) IrcSend(ns, "PASS " + pass);
        IrcSend(ns, "NICK " + nick); IrcSend(ns, "USER " + nick + " 0 * :BITTI");
        bool joined = false; std::string buf; int idle = 0; bool alive = true; u64 lastRx = NowMs();
        while (g_ircRun && alive) {
            bytes in; int k = NetStreamRead(ns, in, 1000);
            if (k == 0) { alive = false; break; }
            if (k < 0) { // timeout or error: keepalive
                idle++; if (NowMs() - lastRx > 300000) { if (!IrcSend(ns, "PING :bitti")) { alive = false; break; } lastRx = NowMs(); }
                if (idle > 900) { alive = false; break; } continue;
            }
            idle = 0; lastRx = NowMs(); buf += in; if (buf.size() > 1 << 20) buf.clear();
            size_t p;
            while ((p = buf.find('\n')) != std::string::npos) {
                std::string line = buf.substr(0, p); buf.erase(0, p + 1); while (!line.empty() && (line.back() == '\r')) line.pop_back(); if (line.empty()) continue;
                std::string prefix; size_t i = 0; if (line[0] == ':') { size_t sp = line.find(' '); if (sp == std::string::npos) continue; prefix = line.substr(1, sp - 1); i = sp + 1; }
                size_t sp2 = line.find(' ', i); std::string cmd = line.substr(i, sp2 == std::string::npos ? std::string::npos : sp2 - i); std::string rest = sp2 == std::string::npos ? "" : line.substr(sp2 + 1);
                if (cmd == "PING") { IrcSend(ns, "PONG " + rest); continue; }
                if (cmd == "001") {
                    backoff = 5; IrcSetStatus(L"Connected to " + FromUtf8(host) + L"; joining");
                    if (!nsPass.empty()) IrcSend(ns, "PRIVMSG NickServ :IDENTIFY " + nsPass);
                    std::string key = XS(s, "irc_chankey"); for (auto& c : chans) IrcSend(ns, "JOIN " + c + (key.empty() ? "" : " " + key));
                    joined = true; continue;
                }
                if (cmd == "433") { nick += "_"; IrcSend(ns, "NICK " + nick); continue; }
                if (cmd == "JOIN" && joined) { std::string who = prefix.substr(0, prefix.find('!')); if (who == nick) { IrcSetStatus(L"Listening in " + FromUtf8(XS(s, "irc_channels"))); IrcLogLine(L"Joined " + FromUtf8(rest)); } continue; }
                if (cmd == "ERROR") { IrcLogLine(L"Server: " + FromUtf8(rest)); alive = false; break; }
                if (cmd == "PRIVMSG" || cmd == "NOTICE") {
                    size_t sp = rest.find(' '); if (sp == std::string::npos) continue; std::string target = rest.substr(0, sp), text = rest.substr(sp + 1); if (!text.empty() && text[0] == ':') text.erase(0, 1);
                    if (!text.empty() && text[0] == 1) continue; // CTCP
                    std::string who = prefix.substr(0, prefix.find('!'));
                    Settings cur = eng::GetSettings(); IrcHandleAnnounce(cur, who, target, text);
                }
            }
        }
        if (ns) { if (g_ircRun) IrcSend(ns, "QUIT :bye"); NetStreamClose(ns); }
        if (g_ircRun) { IrcSetStatus(L"Disconnected; retrying"); for (int i = 0; i < backoff * 4 && g_ircRun; i++) Sleep(250); backoff = std::min(backoff * 2, 300); }
    }
    IrcSetStatus(L"Off"); return 0;
}
bool eng::IrcStart() { if (g_ircRun) return true; if (XS(eng::GetSettings(), "irc_host").empty()) { IrcSetStatus(L"Not configured (server and channels needed)"); return false; } g_ircRun = true; g_ircThread = CreateThread(nullptr, 0, IrcMain, nullptr, 0, nullptr); return true; }
void eng::IrcStop() { if (!g_ircRun) return; g_ircRun = false; if (g_ircThread) { WaitForSingleObject(g_ircThread, 8000); CloseHandle(g_ircThread); g_ircThread = nullptr; } IrcSetStatus(L"Off"); }
std::wstring eng::IrcStatus() { IrcLock l; return g_ircStatus; }
std::vector<std::wstring> eng::IrcLog() { IrcLock l; return std::vector<std::wstring>(g_ircLog.begin(), g_ircLog.end()); }

// ================================================================= external engines
// The torrent is handed to a separate program that downloads it on its own. BITTI pauses its own copy so the two clients do not write the same files.
// Running two clients on one torrent does not make it faster: both draw on the same swarm and the same connection.
static std::wstring FindExe(int which) {
    Settings s = eng::GetSettings(); std::wstring custom = s.XStr(which == 0 ? "aria2_path" : "webtorrent_path");
    if (!custom.empty()) { return GetFileAttributesW(custom.c_str()) != INVALID_FILE_ATTRIBUTES ? custom : L""; }
#ifdef _WIN32
    const wchar_t* names[2][3] = { { L"aria2c.exe", L"aria2c", nullptr }, { L"webtorrent.cmd", L"webtorrent.exe", L"webtorrent" } };
    for (int i = 0; i < 3 && names[which][i]; i++) { wchar_t b[MAX_PATH]; DWORD n = SearchPathW(nullptr, names[which][i], nullptr, MAX_PATH, b, nullptr); if (n && n < MAX_PATH) return b; }
    return L"";
#else
    std::string out; int ec; std::wstring cmd = which == 0 ? L"which aria2c" : L"which webtorrent"; if (RunProcess(cmd, 5000, ec, &out) && ec == 0) { while (!out.empty() && isspace((unsigned char)out.back())) out.pop_back(); return FromUtf8(out); }
    return L"";
#endif
}
bool eng::ExternalEngineAvailable(int which) { return which >= 0 && which <= 1 && !FindExe(which).empty(); }
static bool SpawnDetached(const std::wstring& cmd, const std::wstring& logPath) {
#ifdef _WIN32
    SECURITY_ATTRIBUTES sa = { sizeof sa, nullptr, TRUE }; HANDLE lg = CreateFileW(logPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    STARTUPINFOW si = {}; si.cb = sizeof si; si.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES; si.wShowWindow = SW_HIDE; si.hStdOutput = lg; si.hStdError = lg; si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi = {}; std::wstring c = cmd; BOOL ok = CreateProcessW(nullptr, &c[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW | DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP, nullptr, nullptr, &si, &pi);
    if (lg != INVALID_HANDLE_VALUE) CloseHandle(lg); if (!ok) return false; CloseHandle(pi.hThread); CloseHandle(pi.hProcess); return true;
#else
    std::string c = ToUtf8(cmd) + " > " + ToUtf8(logPath) + " 2>&1 &"; for (auto& ch : c) if (ch == '\\') ch = '/'; return system(c.c_str()) == 0;
#endif
}
static std::wstring Q(const std::wstring& s) { std::wstring o = L"\""; for (wchar_t c : s) { if (c == L'"') continue; o += c; } return o + L"\""; }
int eng::ExternalEngineAdd(int which, int id, std::wstring& err) {
    if (which < 0 || which > 1) { err = L"Unknown engine"; return 0; }
    std::wstring exe = FindExe(which); if (exe.empty()) { err = which == 0 ? L"aria2c was not found. Install aria2 or set its path in Settings." : L"The WebTorrent CLI was not found. Install it with npm (npm i -g webtorrent-cli) or set its path in Settings."; return 0; }
    std::string mag = eng::GetMagnet(id); if (mag.empty()) { err = L"This torrent has no magnet link to hand over"; return 0; }
    std::vector<TorrentSnap> v; eng::GetList(v); std::wstring save; for (auto& t : v) if (t.id == id) save = t.savePath; if (save.empty()) { err = L"Unknown torrent"; return 0; }
    // BITTI's save path for a multi-file torrent ends with the torrent name; the other client wants the parent folder
    size_t cut = save.find_last_of(L"\\/"); std::wstring parent = (cut != std::wstring::npos && v.size()) ? save.substr(0, cut) : save;
    eng::Pause(id);
    std::wstring cmd, magW = FromUtf8(mag);
    if (which == 0) cmd = Q(exe) + L" --dir=" + Q(parent) + L" --seed-time=0 --bt-save-metadata=false --file-allocation=none " + Q(magW);
    else {
#ifdef _WIN32
        bool isCmd = exe.size() > 4 && (_wcsicmp(exe.c_str() + exe.size() - 4, L".cmd") == 0 || _wcsicmp(exe.c_str() + exe.size() - 4, L".bat") == 0);
        cmd = (isCmd ? L"cmd.exe /c " : L"") + Q(exe) + L" download " + Q(magW) + L" --out " + Q(parent);
#else
        cmd = Q(exe) + L" download " + Q(magW) + L" --out " + Q(parent);
#endif
    }
    std::wstring log = g_dataDir + (which == 0 ? L"\\aria2.log" : L"\\webtorrent.log");
    if (!SpawnDetached(cmd, log)) { eng::Resume(id); err = L"Could not start the program"; return 0; }
    EnginePushEvent(which == 0 ? L"aria2" : L"WebTorrent", L"Handed over; BITTI paused its own copy");
    return 1;
}
