// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// engine_flow.cpp - smart download workflows (verify -> scan -> extract (nested) -> rename -> organise), Download Vault, power centre
// Long-running steps run on one worker thread; the engine thread only queues jobs and applies their results (FlowTick).
#include "engine.h"
#include "internal.h"
#include <filesystem>
#include <regex>
#include <deque>
#include <cwctype>
namespace fs = std::filesystem;
#ifndef _WIN32
#include <sys/wait.h>
#endif

// ---------------------------------------------------------------- helpers
static fs::path FsP(const std::wstring& s) {
#ifdef _WIN32
    return fs::path(s);
#else
    std::wstring t = s; for (auto& c : t) if (c == L'\\') c = L'/'; return fs::path(t);
#endif
}
static std::wstring WS(const fs::path& p) {
    std::wstring s = p.wstring();
#ifndef _WIN32
    for (auto& c : s) if (c == L'/') c = L'\\';
#endif
    return s;
}
static std::wstring LowerW(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }

bool RunProcess(const std::wstring& cmd, int timeoutMs, int& exitCode, std::string* out) {
    exitCode = -1;
#ifdef _WIN32
    SECURITY_ATTRIBUTES sa = { sizeof sa, nullptr, TRUE }; HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return false; SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = {}; si.cb = sizeof si; si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE; si.hStdOutput = wr; si.hStdError = wr;
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr); si.hStdInput = nul;
    PROCESS_INFORMATION pi = {}; std::wstring c = cmd;
    BOOL ok = CreateProcessW(nullptr, &c[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, nullptr, nullptr, &si, &pi);
    CloseHandle(wr); if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) { CloseHandle(rd); return false; }
    ULONGLONG t0 = GetTickCount64(); char buf[4096]; DWORD n;
    for (;;) {
        DWORD avail = 0; if (PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr) && avail) { if (ReadFile(rd, buf, sizeof buf, &n, nullptr) && n && out && out->size() < (1u << 20)) out->append(buf, n); continue; }
        if (WaitForSingleObject(pi.hProcess, 100) == WAIT_OBJECT_0) { while (PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr) && avail && ReadFile(rd, buf, sizeof buf, &n, nullptr) && n) if (out && out->size() < (1u << 20)) out->append(buf, n); break; }
        if (!g_running || GetTickCount64() - t0 > (ULONGLONG)timeoutMs) { TerminateProcess(pi.hProcess, 1); WaitForSingleObject(pi.hProcess, 2000); CloseHandle(rd); CloseHandle(pi.hThread); CloseHandle(pi.hProcess); return false; }
    }
    DWORD ec = 1; GetExitCodeProcess(pi.hProcess, &ec); exitCode = (int)ec; CloseHandle(rd); CloseHandle(pi.hThread); CloseHandle(pi.hProcess); return true;
#else
    (void)timeoutMs; std::string c = ToUtf8(cmd); for (auto& ch : c) if (ch == '\\') ch = '/'; c += " 2>&1"; FILE* f = popen(c.c_str(), "r"); if (!f) return false; char buf[4096]; size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) if (out && out->size() < (1u << 20)) out->append(buf, n);
    int st = pclose(f); exitCode = WIFEXITED(st) ? WEXITSTATUS(st) : -1; return true;
#endif
}

// ---------------------------------------------------------------- job model
struct WfJob {
    int id = 0; std::wstring name, root, category, ihHex; bool multi = false, vaulted = false;
    std::vector<std::wstring> files; // absolute paths of the torrent's data files
    bool scan = false, extract = false, organise = false;
    std::wstring scanCmd, extractCmd, tpl, libRoot; int orgMode = 0, nestDepth = 4;
};
struct WfRes { int id = 0; std::wstring status; int scan = 0 /*0 skipped, 1 clean, 2 infected, 3 no scanner*/; bool failed = false; };

static CRITICAL_SECTION g_fcs; static bool g_finit = false;
static std::deque<WfJob> g_jobs; static std::deque<WfRes> g_results; static std::wstring g_progress; static int g_runningId = 0;
static HANDLE g_worker = nullptr; static std::atomic<bool> g_workerStop{false};
static void FInit() { if (!g_finit) { InitializeCriticalSection(&g_fcs); g_finit = true; } }

static std::map<std::string, std::wstring> g_vault; // info-hash hex -> final folder (persisted)
static std::wstring VaultPath() { return g_dataDir + L"\\vault.dat"; }
static void VaultSave() {
    bytes o; for (auto& kv : g_vault) o += kv.first + "\t" + ToUtf8(kv.second) + "\n"; WriteWholeFileAtomic(VaultPath(), o);
}
static void VaultLoad() {
    g_vault.clear(); bytes raw; if (!ReadWholeFile(VaultPath(), raw)) return; size_t p = 0;
    while (p < raw.size()) { size_t e = raw.find('\n', p); if (e == std::string::npos) e = raw.size(); std::string l = raw.substr(p, e - p); p = e + 1; size_t t = l.find('\t'); if (t != std::string::npos) g_vault[l.substr(0, t)] = FromUtf8(l.substr(t + 1)); }
}

// ---------------------------------------------------------------- scanner / extractor discovery
static std::wstring EnvW(const wchar_t* n) { const wchar_t* v = nullptr;
#ifdef _WIN32
    static wchar_t buf[2][600]; static int k = 0; k ^= 1; DWORD r = GetEnvironmentVariableW(n, buf[k], 600); v = (r && r < 600) ? buf[k] : nullptr;
#else
    (void)n;
#endif
    return v ? v : L""; }
static bool Exists(const std::wstring& p) { std::error_code ec; return fs::exists(FsP(p), ec); }
static std::wstring FindDefender() {
    std::wstring pf = EnvW(L"ProgramFiles"); if (!pf.empty() && Exists(pf + L"\\Windows Defender\\MpCmdRun.exe")) return pf + L"\\Windows Defender\\MpCmdRun.exe";
    std::wstring pd = EnvW(L"ProgramData"); std::error_code ec; std::wstring best;
    if (!pd.empty()) for (auto& e : fs::directory_iterator(FsP(pd + L"\\Microsoft\\Windows Defender\\Platform"), ec)) { std::wstring c = WS(e.path()) + L"\\MpCmdRun.exe"; if (Exists(c) && c > best) best = c; }
    return best;
}
static std::wstring Find7z() {
    for (const wchar_t* e : { L"ProgramFiles", L"ProgramFiles(x86)" }) { std::wstring b = EnvW(e); if (!b.empty() && Exists(b + L"\\7-Zip\\7z.exe")) return b + L"\\7-Zip\\7z.exe"; }
    return L"";
}
static std::wstring Sub(std::wstring t, const std::wstring& key, const std::wstring& val) { size_t p; while ((p = t.find(key)) != std::wstring::npos) t.replace(p, key.size(), val); return t; }
static std::wstring ScanCommand(const WfJob& j, const std::wstring& path) {
    if (!j.scanCmd.empty()) return Sub(j.scanCmd, L"{path}", path);
    std::wstring d = FindDefender(); if (d.empty()) return L"";
    return L"\"" + d + L"\" -Scan -ScanType 3 -DisableRemediation -File \"" + path + L"\"";
}
static std::wstring ExtractCommand(const WfJob& j, const std::wstring& arc, const std::wstring& dest) {
    std::wstring t = j.extractCmd;
    if (t.empty()) { std::wstring z = Find7z(); t = z.empty() ? L"tar -xf \"{archive}\" -C \"{dest}\"" : L"\"" + z + L"\" x -y -bso0 -bsp0 -o\"{dest}\" \"{archive}\""; }
    return Sub(Sub(t, L"{archive}", arc), L"{dest}", dest);
}
static bool IsArchive(const std::wstring& n) {
    std::wstring l = LowerW(n);
    static const wchar_t* ext[] = { L".zip", L".7z", L".rar", L".tar", L".tgz", L".tar.gz", L".tar.bz2", L".tar.xz", L".gz", L".bz2", L".xz", L".iso", L".cab" };
    bool hit = false; for (auto e : ext) { size_t k = wcslen(e); if (l.size() > k && l.compare(l.size() - k, k, e) == 0) { hit = true; break; } }
    if (!hit) return false;
    std::wregex part(L"\\.part0*([0-9]+)\\.rar$"); std::wsmatch m; if (std::regex_search(l, m, part) && _wtoi(m[1].str().c_str()) != 1) return false; // only the first volume of a split RAR
    return true;
}

// ---------------------------------------------------------------- rename / organise
static std::wstring TypeFolder(const std::wstring& n) {
    std::wstring l = LowerW(n); size_t d = l.rfind(L'.'); std::wstring e = d == std::wstring::npos ? L"" : l.substr(d + 1);
    auto in = [&](std::initializer_list<const wchar_t*> v) { for (auto x : v) if (e == x) return true; return false; };
    if (in({ L"mkv", L"mp4", L"avi", L"mov", L"wmv", L"m4v", L"webm", L"ts", L"mpg", L"mpeg" })) return L"Video";
    if (in({ L"mp3", L"flac", L"m4a", L"aac", L"ogg", L"opus", L"wav", L"wma" })) return L"Audio";
    if (in({ L"jpg", L"jpeg", L"png", L"gif", L"bmp", L"webp", L"tif", L"tiff" })) return L"Images";
    if (in({ L"pdf", L"epub", L"mobi", L"azw3", L"doc", L"docx", L"xls", L"xlsx", L"ppt", L"pptx", L"txt", L"odt" })) return L"Documents";
    if (in({ L"zip", L"rar", L"7z", L"tar", L"gz", L"bz2", L"xz", L"iso" })) return L"Archives";
    if (in({ L"exe", L"msi", L"apk", L"dmg", L"deb", L"rpm" })) return L"Software";
    return L"Other";
}
static std::wstring CleanTitle(std::wstring s) {
    for (auto& c : s) if (c == L'.' || c == L'_') c = L' ';
    static const std::wregex q(L"\\b(480p|576p|720p|1080p|2160p|4k|uhd|x264|x265|h\\.?264|h\\.?265|hevc|bluray|bdrip|brrip|web-?dl|webrip|hdtv|dvdrip|hdrip|aac|ac3|dts|remux)\\b.*", std::regex::icase);
    s = std::regex_replace(s, q, L""); s = std::regex_replace(s, std::wregex(L"[\\[\\(][^\\]\\)]*[\\]\\)]"), L"");
    s = std::regex_replace(s, std::wregex(L"\\s+"), L" "); while (!s.empty() && s.back() == L' ') s.pop_back(); while (!s.empty() && s.front() == L' ') s.erase(0, 1);
    return s;
}
static std::wstring SafeName(std::wstring s) {
    for (auto& c : s) if (wcschr(L"<>:\"/\\|?*", c) || c < 32) c = L'_';
    while (!s.empty() && (s.back() == L'.' || s.back() == L' ')) s.pop_back(); return s.empty() ? L"file" : s;
}
static std::wstring ApplyTemplate(const WfJob& j, const std::wstring& file) {
    std::wstring base = file, ext; size_t d = file.rfind(L'.'); if (d != std::wstring::npos && d > 0 && file.size() - d <= 6) { base = file.substr(0, d); ext = file.substr(d); }
    std::wstring tpl = j.tpl.empty() ? L"{name}" : j.tpl; std::wstring year; { std::wsmatch m; if (std::regex_search(base, m, std::wregex(L"(?:^|[^0-9])((?:19|20)[0-9]{2})(?:[^0-9]|$)"))) year = m[1].str(); }
    time_t now = time(nullptr); tm lt = *localtime(&now); wchar_t date[16]; swprintf(date, 16, L"%04d-%02d-%02d", lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday);
    std::wstring r = Sub(tpl, L"{name}", base); r = Sub(r, L"{title}", CleanTitle(base)); r = Sub(r, L"{year}", year); r = Sub(r, L"{category}", j.category.empty() ? L"Uncategorized" : j.category);
    r = Sub(r, L"{date}", date); r = Sub(r, L"{torrent}", j.name); r = Sub(r, L"{ext}", ext.empty() ? L"" : ext.substr(1));
    r = std::regex_replace(r, std::wregex(L"\\(\\s*\\)"), L""); r = std::regex_replace(r, std::wregex(L"\\s+"), L" ");
    return SafeName(r) + ext;
}
static bool LinkOrCopy(const fs::path& src, const fs::path& dst) {
    std::error_code ec; fs::create_directories(dst.parent_path(), ec);
    fs::path d = dst; for (int n = 1; fs::exists(d, ec) && n < 1000; n++) { std::wstring st = dst.stem().wstring(), ex = dst.extension().wstring(); d = dst.parent_path() / (st + L" (" + std::to_wstring(n) + L")" + ex); }
    fs::create_hard_link(src, d, ec); if (!ec) return true;
    ec.clear(); fs::copy_file(src, d, fs::copy_options::none, ec); return !ec; // different volume: copy (the seeding files stay where they are)
}

// ---------------------------------------------------------------- the pipeline (worker thread)
static void SetProgress(int id, const std::wstring& s) { EnterCriticalSection(&g_fcs); g_progress = s; g_runningId = id; LeaveCriticalSection(&g_fcs); }
static void CollectFiles(const fs::path& dir, std::vector<fs::path>& out) {
    std::error_code ec; for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) if (it->is_regular_file(ec)) out.push_back(it->path());
}
static WfRes RunJob(const WfJob& j) {
    WfRes r; r.id = j.id; std::wstring st;
    // 1. verify: pieces were SHA-verified by the engine before completion, so the data on disk is what the torrent describes
    st = L"Verified";
    // 2. scan
    if (j.scan || j.vaulted) {
        SetProgress(j.id, L"Scanning\x2026"); std::wstring cmd = ScanCommand(j, j.root);
        if (cmd.empty()) { r.scan = 3; st += L" \x2022 no scanner found"; }
        else {
            int ec = -1; std::string out; bool ran = RunProcess(cmd, 30 * 60 * 1000, ec, &out);
            if (!ran) { r.scan = 3; st += L" \x2022 scanner did not run"; } else if (ec == 0) { r.scan = 1; st += L" \x2022 scan clean"; } else { r.scan = 2; st += L" \x2022 THREAT or scan error (exit " + std::to_wstring(ec) + L")"; }
        }
        if (r.scan == 2) { r.status = st + L" \x2022 stopped"; r.failed = true; return r; } // never extract or organise something flagged
    }
    // 3. extract (nested)
    std::vector<fs::path> extractedRoots; std::wstring exDir;
    if (j.extract) {
        std::vector<std::pair<fs::path, int>> q; std::vector<fs::path> all; for (auto& f : j.files) all.push_back(FsP(f));
        fs::path parent = FsP(j.root).parent_path(); exDir = WS(parent) + L"\\" + SafeName(j.name) + L" (extracted)";
        for (auto& p : all) if (IsArchive(p.filename().wstring())) q.push_back({ p, 0 });
        int done = 0, failed = 0; std::set<std::wstring> seen;
        while (!q.empty() && done + failed < 400) {
            auto cur = q.front(); q.erase(q.begin()); if (!seen.insert(WS(cur.first)).second) continue;
            fs::path dest = FsP(exDir) / cur.first.stem(); std::error_code ec; fs::create_directories(dest, ec);
            SetProgress(j.id, L"Extracting " + cur.first.filename().wstring());
            int xc = -1; std::string out; bool ran = RunProcess(ExtractCommand(j, WS(cur.first), WS(dest)), 60 * 60 * 1000, xc, &out);
            if (!ran || xc != 0) { failed++; continue; }
            done++; extractedRoots.push_back(dest);
            if (cur.second + 1 < j.nestDepth) { std::vector<fs::path> inner; CollectFiles(dest, inner); for (auto& f : inner) if (IsArchive(f.filename().wstring())) q.push_back({ f, cur.second + 1 }); }
        }
        if (done || failed) st += L" \x2022 extracted " + std::to_wstring(done) + L" archive(s)" + (failed ? L", " + std::to_wstring(failed) + L" failed" : L"");
        if (r.scan != 0 && done && j.scan) { // scan what the archives produced too
            std::wstring cmd = ScanCommand(j, exDir); int ec = -1; std::string out;
            if (!cmd.empty() && RunProcess(cmd, 30 * 60 * 1000, ec, &out) && ec != 0) { r.scan = 2; r.failed = true; r.status = st + L" \x2022 THREAT inside extracted files"; return r; }
        }
    }
    // 4+5. rename + organise into the library (hard links: seeding keeps working)
    if (j.organise && j.orgMode != 2) {
        SetProgress(j.id, L"Organising\x2026"); std::vector<fs::path> src; for (auto& f : j.files) src.push_back(FsP(f));
        for (auto& e : extractedRoots) CollectFiles(e, src);
        fs::path lib = FsP(j.libRoot); int n = 0;
        for (auto& f : src) {
            std::wstring fn = f.filename().wstring(); if (IsArchive(fn) && j.extract && !extractedRoots.empty()) continue; // the archive's content is what belongs in the library
            if (LowerW(fn).find(L".zone.identifier") != std::wstring::npos) continue;
            std::wstring folder = j.orgMode == 1 ? SafeName(j.category.empty() ? L"Uncategorized" : j.category) : TypeFolder(fn);
            if (LinkOrCopy(f, lib / folder / ApplyTemplate(j, fn))) n++;
        }
        st += L" \x2022 organised " + std::to_wstring(n) + L" file(s)";
    }
    r.status = st; return r;
}
static DWORD WINAPI WorkerMain(LPVOID) {
    while (!g_workerStop) {
        WfJob j; bool have = false;
        EnterCriticalSection(&g_fcs); if (!g_jobs.empty()) { j = g_jobs.front(); g_jobs.pop_front(); have = true; } LeaveCriticalSection(&g_fcs);
        if (!have) { Sleep(200); continue; }
        WfRes r = RunJob(j); EnterCriticalSection(&g_fcs); g_results.push_back(r); g_runningId = 0; g_progress.clear(); LeaveCriticalSection(&g_fcs);
    }
    return 0;
}
static void Enqueue(Torrent* t) {
    FInit(); WfJob j; j.id = t->id; j.name = t->name; j.root = CoreRoot(t); j.category = t->category; j.multi = t->multi; j.vaulted = t->vaulted; j.ihHex = FromUtf8(ToHex(t->ih));
    for (size_t i = 0; i < t->files.size(); i++) if (!t->files[i].pad && t->files[i].prio > 0) j.files.push_back(CoreFilePath(t, (int)i));
    j.scan = g_set.XBool("wf_scan", false); j.extract = g_set.XBool("wf_extract", false); j.organise = g_set.XBool("wf_organise", false);
    j.scanCmd = g_set.XStr("scan_cmd"); j.extractCmd = g_set.XStr("extract_cmd"); j.tpl = g_set.XStr("wf_rename", L"{name}"); j.orgMode = g_set.XInt("wf_orgmode", 0); j.nestDepth = std::max(1, std::min(8, g_set.XInt("wf_nest", 4)));
    j.libRoot = g_set.XStr("wf_library"); if (j.libRoot.empty()) j.libRoot = g_set.downloadDir + L"\\Library";
    if (!(j.scan || j.extract || j.organise || j.vaulted)) return;
    t->wfStatus = L"Queued"; EnterCriticalSection(&g_fcs); g_jobs.push_back(j); LeaveCriticalSection(&g_fcs);
    if (!g_worker) { g_workerStop = false; g_worker = CreateThread(nullptr, 0, WorkerMain, nullptr, 0, nullptr); }
}

// ---------------------------------------------------------------- hooks
std::wstring FlowPreAdd(Torrent* t, const std::wstring& saveDir) {
    if (!g_set.XBool("vault", false)) return saveDir;
    std::wstring dl = g_set.downloadDir; auto norm = [](std::wstring s) { while (s.size() > 3 && (s.back() == L'\\' || s.back() == L'/')) s.pop_back(); return LowerW(s); };
    if (norm(saveDir) != norm(dl)) return saveDir; // only downloads headed for the default folder are quarantined; an explicit folder is the user's decision
    FInit(); std::wstring v = dl; if (!v.empty() && v.back() != L'\\') v += L'\\'; v += L".vault";
    MakeDirs(v);
#ifdef _WIN32
    SetFileAttributesW(v.c_str(), FILE_ATTRIBUTE_HIDDEN);
#endif
    t->vaulted = true; t->finalDir = dl; g_vault[ToHex(t->ih)] = dl; VaultSave(); t->wfStatus = L"In the Vault \x2014 not released until scanned";
    return v;
}
void FlowOnComplete(Torrent* t) { Enqueue(t); }
static bool g_flowLoaded = false;
static void RestoreVault() {
    g_flowLoaded = true; VaultLoad();
    for (auto t : g_torrents) { auto it = g_vault.find(ToHex(t->ih)); if (it == g_vault.end()) continue; t->vaulted = true; t->finalDir = it->second; if (t->wfStatus.empty()) t->wfStatus = L"In the Vault"; if (CoreIsComplete(t) && t->completedTime) Enqueue(t); }
}

// power centre ------------------------------------------------------------
static PowerStatus g_power; static std::set<int> g_powerPaused; static u64 g_lastPower = 0;
static void PowerPoll(u64 now) {
    if (now - g_lastPower < 10000) return; g_lastPower = now;
#ifdef _WIN32
    SYSTEM_POWER_STATUS sp; if (!GetSystemPowerStatus(&sp)) return;
    g_power.onBattery = sp.ACLineStatus == 0; g_power.percent = sp.BatteryLifePercent == 255 ? -1 : sp.BatteryLifePercent;
#else
    g_power.onBattery = getenv("BITTI_FAKE_BATTERY") != nullptr; g_power.percent = getenv("BITTI_FAKE_BATTERY") ? atoi(getenv("BITTI_FAKE_BATTERY")) : -1;
#endif
    bool pauseOnBatt = g_set.XBool("pwr_batt_pause", false); int low = g_set.XInt("pwr_low_pct", 0);
    bool want = (pauseOnBatt && g_power.onBattery) || (low > 0 && g_power.onBattery && g_power.percent >= 0 && g_power.percent <= low);
    if (want && !g_power.pausedByPower) {
        g_power.pausedByPower = true; g_powerPaused.clear();
        for (auto t : g_torrents) if (!t->userPaused && !t->removeReq && (t->state == TS_DOWNLOADING || t->state == TS_SEEDING || t->state == TS_METADATA || t->state == TS_QUEUED)) { g_powerPaused.insert(t->id); eng::Pause(t->id); }
        CorePushEvent(L"Power", L"On battery \x2014 transfers paused");
    } else if (!want && g_power.pausedByPower) {
        g_power.pausedByPower = false; for (int id : g_powerPaused) eng::Resume(id); g_powerPaused.clear(); CorePushEvent(L"Power", L"Power restored \x2014 transfers resumed");
    }
}
PowerStatus eng::GetPower() { Lock l; return g_power; }

static void MoveExtracted(Torrent* t) { // extracted output was produced next to the quarantined data: it follows the torrent out of the Vault
    std::wstring root = CoreRoot(t); size_t s = root.find_last_of(L"\\/"); if (s == std::wstring::npos) return;
    std::wstring ex = root.substr(0, s) + L"\\" + SafeName(t->name) + L" (extracted)"; if (!Exists(ex)) return;
    std::wstring dst = t->finalDir; if (!dst.empty() && dst.back() != L'\\') dst += L'\\'; dst += SafeName(t->name) + L" (extracted)";
    std::error_code ec; fs::rename(FsP(ex), FsP(dst), ec);
}
void FlowTick(u64 now) {
    FInit(); if (!g_flowLoaded) RestoreVault();
    PowerPoll(now);
    for (;;) {
        WfRes r; EnterCriticalSection(&g_fcs); bool have = !g_results.empty(); if (have) { r = g_results.front(); g_results.pop_front(); } LeaveCriticalSection(&g_fcs);
        if (!have) break;
        Torrent* t = FindTorrent(r.id); if (!t) continue;
        t->wfStatus = r.status;
        if (r.scan == 2) { CorePushEvent(L"Security", t->name + L" \x2014 scanner flagged the download" + (t->vaulted ? L"; it stays in the Vault" : L"")); continue; }
        if (t->vaulted) {
            if (r.scan == 1) {
                if (eng::MoveStorage(t->id, t->finalDir)) { MoveExtracted(t);  t->vaulted = false; g_vault.erase(ToHex(t->ih)); VaultSave(); t->wfStatus += L" \x2022 released from the Vault"; CorePushEvent(L"Vault", t->name + L" \x2014 scan clean, moved to " + t->finalDir); }
            } else { t->wfStatus += L" \x2022 held in the Vault (release it manually)"; CorePushEvent(L"Vault", t->name + L" \x2014 no clean scan result; held in the Vault"); }
        } else CorePushEvent(L"Workflow", t->name + L": " + r.status);
    }
    { EnterCriticalSection(&g_fcs); std::wstring pr = g_progress; int id = g_runningId; LeaveCriticalSection(&g_fcs); if (id) if (Torrent* t = FindTorrent(id)) t->wfStatus = pr; }
}
void FlowInit() { FInit(); }
void FlowShutdown() { g_workerStop = true; if (g_worker) { WaitForSingleObject(g_worker, 3000); g_worker = nullptr; } }

// ---------------------------------------------------------------- API
bool eng::WorkflowRun(int id) { Lock l; Torrent* t = FindTorrent(id); if (!t || !CoreIsComplete(t)) return false; Enqueue(t); return true; }
std::wstring eng::WorkflowStatus(int id) { Lock l; Torrent* t = FindTorrent(id); return t ? t->wfStatus : L""; }
std::vector<VaultItem> eng::GetVault() {
    Lock l; std::vector<VaultItem> v; for (auto t : g_torrents) if (t->vaulted && !t->removeReq) { VaultItem x; x.id = t->id; x.name = t->name; x.status = t->wfStatus; x.finalDir = t->finalDir; v.push_back(x); } return v;
}
bool eng::VaultRelease(int id) {
    Lock l; Torrent* t = FindTorrent(id); if (!t || !t->vaulted || !CoreIsComplete(t)) return false;
    if (!eng::MoveStorage(id, t->finalDir)) return false; MoveExtracted(t);
    t->vaulted = false; g_vault.erase(ToHex(t->ih)); VaultSave(); t->wfStatus += L" \x2022 released by you"; return true;
}
bool eng::VaultRescan(int id) { Lock l; Torrent* t = FindTorrent(id); if (!t || !t->vaulted || !CoreIsComplete(t)) return false; Enqueue(t); return true; }
