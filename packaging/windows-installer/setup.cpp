// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// setup.cpp - BITTI-Setup.exe: per-user installer / updater / uninstaller (no admin, asInvoker).
// The app binary is embedded as RCDATA 100. The same exe, copied to the install dir as
// "Uninstall BITTI.exe", runs in /uninstall mode. Registry/shell code is shared with the app via
// ../gui_lifecycle.cpp so both always write the same keys.
//
// Command line:
//   (none)                 interactive install / update / repair
//   /S                     silent install (defaults; keeps the choices of an existing install)
//   /D=<dir>               install directory (must be last; rest of line, NSIS style)
//   /nodesktop /noautostart /noassoc   opt out (silent or interactive defaults)
//   /firewall              also add the firewall rule in silent mode (shows one UAC prompt)
//   /launch                launch BITTI after a silent install
//   /uninstall [/S] [/purge]   uninstall; /purge also removes %APPDATA%\BITTI settings + torrent list
// Exit codes: 0 ok, 1 error, 2 cancelled, 3 another setup is already running.
#define LIFE_NO_ENGINE
#include "../../windows/gui_lifecycle.cpp"
#include <d2d1.h>
#include <dwrite.h>
#include <shobjidl.h>
#include <propkey.h>
#include <tlhelp32.h>
#include <cstdarg>
#include <cstdint>
#include <uxtheme.h>
#include <cmath>
#include <map>
#include <algorithm>

#define S1(x) #x
#define S2(x) S1(x)
#define W1(s) L##s
#define W2(s) W1(s)
#ifndef BITTI_VER
#define BITTI_VER 1.0.0
#endif
static const wchar_t* kVersion = W2(S2(BITTI_VER));
#define IDR_PAYLOAD 100

// ================================================================ palette (matches the app)
namespace C {
    const UINT32 canvas = 0x0B0D12, panel = 0x151923, field = 0x1E2330, hover = 0x1B202C, border = 0x232836, border2 = 0x323A4D;
    const UINT32 text = 0xF2F4F8, text2 = 0x9AA3B5, faint = 0x6B7488;
    const UINT32 accent = 0x5B7CFA, accent2 = 0x4767F0, seed = 0x4ADE80, warn = 0xFFB547, err = 0xFF6B6B;
}

// ================================================================ log (%TEMP%\BITTI-Setup.log)
static void Log(const wchar_t* fmt, ...) {
    wchar_t tmp[MAX_PATH]; if (!GetTempPathW(MAX_PATH, tmp)) return;
    wchar_t line[2048]; va_list ap; va_start(ap, fmt); _vsnwprintf(line, 2000, fmt, ap); va_end(ap); line[2000] = 0;
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t full[2100]; swprintf(full, 2100, L"%04d-%02d-%02d %02d:%02d:%02d  %ls\r\n", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, line);
    std::wstring w = full; int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string u(n, 0); WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &u[0], n, nullptr, nullptr);
    HANDLE f = CreateFileW((std::wstring(tmp) + L"BITTI-Setup.log").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return; DWORD wr; WriteFile(f, u.data(), (DWORD)u.size(), &wr, nullptr); CloseHandle(f);
}

// ================================================================ state
struct Opts { bool desktop = true, autostart = true, assoc = true, firewall = true, launch = true, purge = false; std::wstring dir; };
static Opts g_o;
static bool g_uninstall = false, g_silent = false, g_flagFirewall = false, g_flagLaunch = false;
static bool g_noDesktop = false, g_noAutostart = false, g_noAssoc = false;
static bool g_exist = false; static std::wstring g_existVer, g_existDir; static int g_cmp = 1; // setup vs installed
static bool g_wasRunning = false, g_fwSkipped = false, g_launched = false, g_selfDelete = false;
static std::wstring g_selfDeleteExe, g_selfDeleteDir;
static HWND g_hwnd = nullptr;

static CRITICAL_SECTION g_cs; static std::wstring g_step; static volatile float g_prog = 0;
static void Step(float p, const wchar_t* s) { EnterCriticalSection(&g_cs); g_step = s; g_prog = p; LeaveCriticalSection(&g_cs); Log(L"[%3d%%] %ls", (int)(p * 100), s); }
static std::wstring StepText() { EnterCriticalSection(&g_cs); std::wstring s = g_step; LeaveCriticalSection(&g_cs); return s; }

// ================================================================ small helpers
static std::wstring DirOf(const std::wstring& p) { size_t s = p.find_last_of(L"\\/"); return s == std::wstring::npos ? L"" : p.substr(0, s); }
static std::wstring FileOf(const std::wstring& p) { size_t s = p.find_last_of(L"\\/"); return s == std::wstring::npos ? p : p.substr(s + 1); }
static bool SamePath(const std::wstring& a, const std::wstring& b) { return NormPath(a) == NormPath(b); }
static std::wstring DefaultDir() { std::wstring l = KnownFolder(FOLDERID_LocalAppData); return (l.empty() ? std::wstring(L"C:\\BITTI") : l + L"\\Programs\\BITTI"); }

static bool MakeDirs(const std::wstring& d) {
    if (d.empty()) return false; if (DirExists(d)) return true;
    std::wstring parent = DirOf(d); if (!parent.empty() && parent != d && !DirExists(parent) && parent.size() > 3) MakeDirs(parent);
    return CreateDirectoryW(d.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}
static bool CanWriteIn(const std::wstring& dir) {
    std::wstring t = dir + L"\\.bitti-write-test";
    HANDLE f = CreateFileW(t.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false; CloseHandle(f); return true;
}
static std::vector<int> ParseVer(const std::wstring& v) { std::vector<int> r; int cur = 0; bool any = false; for (wchar_t c : v) { if (c >= L'0' && c <= L'9') { cur = cur * 10 + (c - L'0'); any = true; } else if (c == L'.') { r.push_back(cur); cur = 0; any = false; } else break; } if (any || !r.empty()) r.push_back(cur); while (r.size() < 4) r.push_back(0); return r; }
static int CmpVer(const std::wstring& a, const std::wstring& b) { auto x = ParseVer(a), y = ParseVer(b); for (int i = 0; i < 4; i++) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1; return 0; }
static bool IsElevated() {
    HANDLE t; if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return false;
    TOKEN_ELEVATION e = {}; DWORD n = 0; bool r = GetTokenInformation(t, TokenElevation, &e, sizeof e, &n) && e.TokenIsElevated; CloseHandle(t); return r;
}
static bool Payload(const BYTE** p, DWORD* n) {
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_PAYLOAD), MAKEINTRESOURCEW(10) /* RT_RCDATA */); if (!r) return false;
    HGLOBAL g = LoadResource(nullptr, r); if (!g) return false;
    const BYTE* z = (const BYTE*)LockResource(g); DWORD len = SizeofResource(nullptr, r); if (!z || len != PAYLOAD_SIZE || z[0] != 'M' || z[1] != 'Z') return false;
    static int good = -1; // the program is stored as it is, so anybody (and any scanner) can look inside; a damaged download is refused
    if (good < 0) { uint32_t c = ~0u; for (DWORD i = 0; i < len; i++) { c ^= z[i]; for (int k = 0; k < 8; k++) c = c >> 1 ^ (0xEDB88320u & (0u - (c & 1))); } good = ~c == PAYLOAD_CRC; }
    *p = z; *n = len; return good == 1;
}
static int64_t FileSize(const std::wstring& p) { WIN32_FILE_ATTRIBUTE_DATA a; if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a)) return 0; return ((int64_t)a.nFileSizeHigh << 32) | a.nFileSizeLow; }

// ================================================================ running-app handling
static std::vector<DWORD> PidsByImage(const std::wstring& exe) {
    std::vector<DWORD> r; HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0); if (s == INVALID_HANDLE_VALUE) return r;
    PROCESSENTRY32W pe = {}; pe.dwSize = sizeof pe;
    if (Process32FirstW(s, &pe)) do {
        if (_wcsicmp(pe.szExeFile, LIFE_EXE_NAME) != 0 || pe.th32ProcessID == GetCurrentProcessId()) continue;
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID); if (!h) continue;
        wchar_t img[MAX_PATH * 2]; DWORD n = MAX_PATH * 2;
        if (QueryFullProcessImageNameW(h, 0, img, &n) && SamePath(img, exe)) r.push_back(pe.th32ProcessID);
        CloseHandle(h);
    } while (Process32NextW(s, &pe));
    CloseHandle(s); return r;
}

// Asks a running BITTI (any copy: it is single-instance) to quit via BITTI_QuitForUpdate, waits up to
// 10 s, then terminates it. Also catches copies of our exe that have no window yet.
static bool CloseRunningApp(const std::wstring& exe, bool* was) {
    *was = false;
    HWND w = FindWindowW(LIFE_WINDOW_CLASS, nullptr);
    HANDLE mtx = OpenMutexW(SYNCHRONIZE, FALSE, LIFE_MUTEX_NAME);
    std::vector<DWORD> pids = PidsByImage(exe);
    if (!w && !mtx && pids.empty()) return true;
    *was = true; Log(L"BITTI is running (window %p, mutex %p, %d process(es)); asking it to quit", (void*)w, (void*)mtx, (int)pids.size());
    for (int i = 0; !w && mtx && i < 30; i++) { Sleep(100); w = FindWindowW(LIFE_WINDOW_CLASS, nullptr); } // still starting up
    if (w) { DWORD pid = 0; GetWindowThreadProcessId(w, &pid); if (pid && std::find(pids.begin(), pids.end(), pid) == pids.end()) pids.push_back(pid);
             PostMessageW(w, Life_QuitForUpdateMsg(), (WPARAM)LIFE_QUIT_MAGIC, 0); }
    std::vector<HANDLE> hs; for (DWORD pid : pids) if (HANDLE h = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, pid)) hs.push_back(h);
    bool ok = true;
    if (!hs.empty()) {
        DWORD r = WaitForMultipleObjects((DWORD)std::min<size_t>(hs.size(), MAXIMUM_WAIT_OBJECTS), hs.data(), TRUE, 10000);
        if (r == WAIT_TIMEOUT || r == WAIT_FAILED) {
            Log(L"BITTI did not quit within 10 s; terminating");
            for (HANDLE h : hs) if (WaitForSingleObject(h, 0) == WAIT_TIMEOUT) TerminateProcess(h, 1);
            WaitForMultipleObjects((DWORD)std::min<size_t>(hs.size(), MAXIMUM_WAIT_OBJECTS), hs.data(), TRUE, 5000);
        }
        for (HANDLE h : hs) { if (WaitForSingleObject(h, 0) == WAIT_TIMEOUT) ok = false; CloseHandle(h); }
    } else if (w) { for (int i = 0; i < 100 && IsWindow(w); i++) Sleep(100); if (IsWindow(w)) ok = false; }
    if (mtx) { DWORD r = WaitForSingleObject(mtx, 3000); if (r == WAIT_OBJECT_0 || r == WAIT_ABANDONED) ReleaseMutex(mtx); else ok = false; CloseHandle(mtx); }
    Sleep(300); // let the loader drop the image mapping
    return ok && !FindWindowW(LIFE_WINDOW_CLASS, nullptr);
}

// ================================================================ files
static void CleanupStale(const std::wstring& dir) {
    DeleteFileW((dir + L"\\" LIFE_EXE_NAME L".new").c_str());
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((dir + L"\\*.old*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) { do { std::wstring n = fd.cFileName; if (Lower(n).find(L".exe.old") != std::wstring::npos) DeleteFileW((dir + L"\\" + n).c_str()); } while (FindNextFileW(h, &fd)); FindClose(h); }
}
// Moves src over dst; if dst is locked (still mapped, AV scan), renames dst aside first.
static bool ReplaceFileRobust(const std::wstring& src, const std::wstring& dst) {
    for (int i = 0; i < 40; i++) {
        if (MoveFileExW(src.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
        DWORD e = GetLastError(); if (e != ERROR_ACCESS_DENIED && e != ERROR_SHARING_VIOLATION && e != ERROR_LOCK_VIOLATION) break;
        if (i == 12) { // a running image can be renamed but not overwritten
            wchar_t aside[64]; swprintf(aside, 64, L".old%llu", (unsigned long long)GetTickCount64());
            std::wstring old = dst + aside;
            if (MoveFileExW(dst.c_str(), old.c_str(), 0)) { MoveFileExW(old.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT); Log(L"renamed locked %ls aside", dst.c_str()); }
        }
        Sleep(250);
    }
    Log(L"replace %ls failed: %lu", dst.c_str(), GetLastError()); return false;
}
static bool WritePayload(const std::wstring& exe, float p0, float p1, std::wstring& err) {
    const BYTE* p; DWORD n;
    if (!Payload(&p, &n)) { err = L"This setup file is damaged (the BITTI program inside it is missing). Download it again."; return false; }
    std::wstring tmp = exe + L".new";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) { err = L"Couldn't write to the install folder (error " + std::to_wstring(GetLastError()) + L")."; return false; }
    DWORD done = 0; bool ok = true;
    while (done < n) {
        DWORD chunk = std::min<DWORD>(n - done, 64 * 1024), wr = 0;
        if (!WriteFile(f, p + done, chunk, &wr, nullptr) || wr != chunk) { ok = false; break; }
        done += chunk; g_prog = p0 + (p1 - p0) * (float)done / (float)n;
    }
    if (ok) ok = FlushFileBuffers(f) != FALSE;
    CloseHandle(f);
    if (!ok || FileSize(tmp) != (int64_t)n) { DeleteFileW(tmp.c_str()); err = L"Couldn't write BITTI.exe \x2014 is the disk full?"; return false; }
    if (!ReplaceFileRobust(tmp, exe)) { DeleteFileW(tmp.c_str()); err = L"BITTI.exe is in use and couldn't be replaced. Quit BITTI (tray icon \x2192 Quit) and try again."; return false; }
    return true;
}
static bool CopyRobust(const std::wstring& src, const std::wstring& dst) {
    std::wstring tmp = dst + L".new";
    for (int i = 0; i < 20; i++) { if (CopyFileW(src.c_str(), tmp.c_str(), FALSE)) return ReplaceFileRobust(tmp, dst); Sleep(250); }
    return false;
}

// ================================================================ shortcuts
static bool MakeShortcut(const std::wstring& lnk, const std::wstring& target, const std::wstring& desc) {
    IShellLinkW* sl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&sl)) || !sl) return false;
    sl->SetPath(target.c_str()); sl->SetArguments(L""); sl->SetDescription(desc.c_str());
    sl->SetWorkingDirectory(DirOf(target).c_str()); sl->SetIconLocation(target.c_str(), 0);
    IPropertyStore* ps = nullptr;
    if (SUCCEEDED(sl->QueryInterface(IID_IPropertyStore, (void**)&ps)) && ps) {
        PROPVARIANT pv; PropVariantInit(&pv);
        size_t cb = (wcslen(LIFE_AUMID) + 1) * sizeof(wchar_t);
        pv.vt = VT_LPWSTR; pv.pwszVal = (LPWSTR)CoTaskMemAlloc(cb);
        if (pv.pwszVal) { memcpy(pv.pwszVal, LIFE_AUMID, cb); ps->SetValue(PKEY_AppUserModel_ID, pv); ps->Commit(); }
        PropVariantClear(&pv); ps->Release();
    }
    IPersistFile* pf = nullptr; bool ok = false;
    if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf)) && pf) { ok = SUCCEEDED(pf->Save(lnk.c_str(), TRUE)); pf->Release(); }
    sl->Release(); return ok;
}
static std::wstring LnkTarget(const std::wstring& lnk) {
    if (!FileExists(lnk)) return L"";
    IShellLinkW* sl = nullptr; std::wstring r;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&sl)) || !sl) return r;
    IPersistFile* pf = nullptr;
    if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf)) && pf) {
        if (SUCCEEDED(pf->Load(lnk.c_str(), STGM_READ))) { wchar_t b[MAX_PATH * 2] = {}; if (SUCCEEDED(sl->GetPath(b, MAX_PATH * 2, nullptr, SLGP_RAWPATH))) r = b; }
        pf->Release();
    }
    sl->Release(); return r;
}
static std::wstring StartLnk() { std::wstring p = KnownFolder(FOLDERID_Programs); return p.empty() ? p : p + L"\\BITTI.lnk"; }
static std::wstring DesktopLnk() { std::wstring p = KnownFolder(FOLDERID_Desktop); return p.empty() ? p : p + L"\\BITTI.lnk"; } // follows OneDrive redirection
static void RemoveLnkIfOurs(const std::wstring& lnk, const std::wstring& exe) {
    if (lnk.empty() || !FileExists(lnk)) return;
    std::wstring t = LnkTarget(lnk);
    if (RefersTo(t, exe)) { DeleteFileW(lnk.c_str()); Log(L"removed %ls", lnk.c_str()); }
}

// ================================================================ launch
static void LaunchApp(const std::wstring& exe, bool tray) {
    if (IsElevated()) { // never start the app elevated: route through Explorer, which runs it at the user's normal level
        ShellExecuteW(nullptr, L"open", (SysDir() + L"\\..\\explorer.exe").c_str(), (L"\"" + exe + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
        g_launched = true; return;
    }
    std::wstring cl = L"\"" + exe + L"\"" + (tray ? L" --tray" : L"");
    std::vector<wchar_t> b(cl.begin(), cl.end()); b.push_back(0);
    STARTUPINFOW si = {}; si.cb = sizeof si; PROCESS_INFORMATION pi = {};
    std::wstring dir = DirOf(exe);
    if (CreateProcessW(exe.c_str(), b.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) {
        AllowSetForegroundWindow(pi.dwProcessId); CloseHandle(pi.hThread); CloseHandle(pi.hProcess); g_launched = !tray;
    } else Log(L"launch failed: %lu", GetLastError());
}

// ================================================================ install
static void DetectExisting() {
    std::wstring d;
    g_exist = Life_IsInstalled(&d);
    if (g_exist) { g_existDir = d; g_existVer = RegGetStr(HKEY_CURRENT_USER, LIFE_UNINSTALL_KEY, L"DisplayVersion"); g_cmp = CmpVer(kVersion, g_existVer); }
    else { std::wstring loc = RegGetStr(HKEY_CURRENT_USER, LIFE_UNINSTALL_KEY, L"InstallLocation"); if (!loc.empty() && DirExists(loc)) g_existDir = loc; }
    g_o.dir = g_existDir.empty() ? DefaultDir() : g_existDir;
    if (g_exist) { // keep the user's earlier choices
        std::wstring exe = g_existDir + L"\\" LIFE_EXE_NAME;
        g_o.desktop = FileExists(DesktopLnk()) && RefersTo(LnkTarget(DesktopLnk()), exe);
        g_o.autostart = AutostartPointsTo(exe);
        g_o.assoc = FileTypesRegistered(exe) || RefersTo(RegGetStr(HKEY_CURRENT_USER, L"Software\\Classes\\" LIFE_PROGID_TORRENT L"\\shell\\open\\command", nullptr), exe);
    }
    if (g_noDesktop) g_o.desktop = false; if (g_noAutostart) g_o.autostart = false; if (g_noAssoc) g_o.assoc = false;
    if (g_silent) { g_o.firewall = g_flagFirewall; g_o.launch = g_flagLaunch; }
    Log(L"setup %ls; installed: %ls (%ls) in %ls", kVersion, g_exist ? L"yes" : L"no", g_existVer.c_str(), g_o.dir.c_str());
}

static bool DoInstall(std::wstring& err) {
    const std::wstring dir = g_o.dir, exe = dir + L"\\" LIFE_EXE_NAME, un = dir + L"\\" LIFE_UNINSTALLER, self = Life_ExePath();
    g_fwSkipped = false; g_wasRunning = false;
    Step(0.03f, L"Preparing\x2026");
    if (!MakeDirs(dir) || !CanWriteIn(dir)) { err = L"Can't write to \"" + dir + L"\". Pick a folder inside your user profile, such as the default location."; return false; }
    bool fresh = !FileExists(exe);
    Step(0.07f, L"Closing BITTI\x2026");
    if (!CloseRunningApp(exe, &g_wasRunning)) { err = L"BITTI is still running and couldn't be closed. Quit it from its tray icon, then try again."; return false; }
    CleanupStale(dir);
    Step(0.12f, L"Copying BITTI\x2026");
    if (!WritePayload(exe, 0.12f, 0.62f, err)) { if (fresh) RemoveDirectoryW(dir.c_str()); return false; }
    Step(0.65f, L"Adding the uninstaller\x2026");
    if (!SamePath(self, un) && !CopyRobust(self, un)) {
        err = L"Couldn't create the uninstaller (error " + std::to_wstring(GetLastError()) + L").";
        if (fresh) { DeleteFileW(exe.c_str()); RemoveDirectoryW(dir.c_str()); } return false;
    }
    Step(0.72f, L"Creating shortcuts\x2026");
    std::wstring sm = StartLnk();
    if (!sm.empty() && !MakeShortcut(sm, exe, L"BITTI \x2014 BitTorrent client")) Log(L"start menu shortcut failed");
    std::wstring dk = DesktopLnk();
    if (g_o.desktop) { if (!dk.empty() && !MakeShortcut(dk, exe, L"BITTI \x2014 BitTorrent client")) Log(L"desktop shortcut failed"); }
    else RemoveLnkIfOurs(dk, exe);
    Step(0.80f, L"Registering BITTI with Windows\x2026");
    const std::wstring K = LIFE_UNINSTALL_KEY; HKEY H = HKEY_CURRENT_USER;
    RegSetStr(H, K, L"DisplayName", LIFE_APP_NAME); RegSetStr(H, K, L"DisplayVersion", kVersion); RegSetStr(H, K, L"Publisher", LIFE_PUBLISHER); RegSetStr(H, K, L"URLInfoAbout", L"https://nanumanojbhat.github.io/BITTI/"); RegSetStr(H, K, L"HelpLink", L"https://github.com/nanumanojbhat/BITTI/issues"); RegSetStr(H, K, L"URLUpdateInfo", L"https://github.com/nanumanojbhat/BITTI/releases/latest");
    RegSetStr(H, K, L"DisplayIcon", exe + L",0"); RegSetStr(H, K, L"InstallLocation", dir);
    RegSetStr(H, K, L"UninstallString", L"\"" + un + L"\" /uninstall"); RegSetStr(H, K, L"QuietUninstallString", L"\"" + un + L"\" /uninstall /S");
    RegSetStr(H, K, L"Comments", L"Crafted by Manoj Bhat");
    { SYSTEMTIME st; GetLocalTime(&st); wchar_t d[16]; swprintf(d, 16, L"%04d%02d%02d", st.wYear, st.wMonth, st.wDay); RegSetStr(H, K, L"InstallDate", d); }
    RegSetDword(H, K, L"EstimatedSize", (DWORD)((FileSize(exe) + FileSize(un) + 1023) / 1024));
    RegSetDword(H, K, L"NoModify", 1); RegSetDword(H, K, L"NoRepair", 1);
    { auto v = ParseVer(kVersion); RegSetDword(H, K, L"VersionMajor", v[0]); RegSetDword(H, K, L"VersionMinor", v[1]); }
    SetAutostart(exe, g_o.autostart);
    if (g_o.assoc) RegisterFileTypes(exe); else UnregisterFileTypes(exe);
    if (g_o.firewall) {
        bool have = SamePath(RegGetStr(H, K, L"FirewallRuleFor"), exe) && FirewallRuleExists();
        if (!have) {
            Step(0.88f, L"Allowing BITTI through Windows Firewall\x2026");
            if (AddFirewallRule(exe, g_silent ? nullptr : g_hwnd)) { RegSetStr(H, K, L"FirewallRuleFor", exe); Log(L"firewall rule added"); }
            else { g_fwSkipped = true; Log(L"firewall rule skipped (UAC declined or netsh failed)"); }
        }
    }
    Step(1.0f, L"Done");
    return true;
}

// ================================================================ uninstall
static void PurgeData() {
    std::wstring d = Life_DataDir(); if (d.empty() || !DirExists(d)) return;
    // Only BITTI's own files. Anything else (e.g. downloads someone pointed here) stays, and then so does the folder.
    const wchar_t* top[] = { L"settings.dat", L"dht.dat", L"window.dat" };
    for (auto n : top) { DeleteFileW((d + L"\\" + n).c_str()); DeleteFileW((d + L"\\" + n + L".tmp").c_str()); }
    std::wstring t = d + L"\\torrents"; WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((t + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do { std::wstring n = Lower(fd.cFileName); if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
             if (n.size() > 7 && (n.find(L".resume") != std::wstring::npos || n.find(L".meta") != std::wstring::npos || n.find(L".tmp") != std::wstring::npos)) DeleteFileW((t + L"\\" + fd.cFileName).c_str());
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(t.c_str()); RemoveDirectoryW(d.c_str());
    Log(L"purged %ls (%ls)", d.c_str(), DirExists(d) ? L"other files kept" : L"removed");
}

static bool DoUninstall(std::wstring& err) {
    std::wstring self = Life_ExePath(), dir;
    if (!Life_IsInstalled(&dir)) {
        dir = RegGetStr(HKEY_CURRENT_USER, LIFE_UNINSTALL_KEY, L"InstallLocation");
        if (dir.empty() && _wcsicmp(FileOf(self).c_str(), LIFE_UNINSTALLER) == 0) dir = DirOf(self);
    }
    while (!dir.empty() && dir.back() == L'\\') dir.pop_back();
    if (dir.empty()) { err = L"BITTI doesn't seem to be installed for this account."; return false; }
    const std::wstring exe = dir + L"\\" LIFE_EXE_NAME, un = dir + L"\\" LIFE_UNINSTALLER;
    Log(L"uninstall from %ls (purge %d)", dir.c_str(), (int)g_o.purge);
    Step(0.05f, L"Closing BITTI\x2026");
    bool was; if (!CloseRunningApp(exe, &was)) { err = L"BITTI is still running and couldn't be closed. Quit it from its tray icon, then try again."; return false; }
    Step(0.20f, L"Removing shortcuts\x2026");
    RemoveLnkIfOurs(StartLnk(), exe); RemoveLnkIfOurs(DesktopLnk(), exe);
    Step(0.35f, L"Removing file associations\x2026");
    UnregisterFileTypes(exe); SetAutostart(exe, false);
    Step(0.50f, L"Checking Windows Firewall\x2026");
    if (FirewallRuleExists()) { Step(0.52f, L"Removing the firewall rule\x2026"); if (!RemoveFirewallRule(g_silent ? nullptr : g_hwnd)) g_fwSkipped = true; }
    Step(0.65f, L"Removing BITTI\x2026");
    bool gone = false; for (int i = 0; i < 20 && !(gone = (DeleteFileW(exe.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND)); i++) Sleep(250);
    if (!gone) { MoveFileExW(exe.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT); Log(L"could not delete %ls now", exe.c_str()); }
    CleanupStale(dir);
    RegDeleteTreeW(HKEY_CURRENT_USER, LIFE_UNINSTALL_KEY); RegDeleteKeyW(HKEY_CURRENT_USER, LIFE_UNINSTALL_KEY);
    if (g_o.purge) { Step(0.80f, L"Removing your settings\x2026"); PurgeData(); }
    if (SamePath(self, un)) { g_selfDelete = true; g_selfDeleteExe = un; g_selfDeleteDir = dir; } // after we exit
    else { DeleteFileW(un.c_str()); RemoveDirectoryW(dir.c_str()); }
    Step(1.0f, L"Done");
    return true;
}

// The uninstaller can't delete its own image while it runs: a detached, hidden cmd waits ~3 s, deletes it
// and removes the (then empty) folder. Never recursive. Fallback: delete at next reboot (needs admin; may fail).
static void SpawnSelfDelete() {
    if (!g_selfDelete) return;
    std::wstring inner = L"ping -n 4 127.0.0.1 > nul & del /f /q \"" + g_selfDeleteExe + L"\" & rmdir \"" + g_selfDeleteDir + L"\"";
    std::wstring cmd = SysDir() + L"\\cmd.exe", cl = L"\"" + cmd + L"\" /d /c \"" + inner + L"\"";
    std::vector<wchar_t> b(cl.begin(), cl.end()); b.push_back(0);
    STARTUPINFOW si = {}; si.cb = sizeof si; si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE; PROCESS_INFORMATION pi = {};
    std::wstring sd = SysDir(); // cwd must not be the folder we are deleting
    if (CreateProcessW(cmd.c_str(), b.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr, sd.c_str(), &si, &pi)) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
    else { MoveFileExW(g_selfDeleteExe.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT); MoveFileExW(g_selfDeleteDir.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT); }
}

// ================================================================ drawing
struct RectF { float l, t, r, b; float w() const { return r - l; } float h() const { return b - t; } bool in(float x, float y) const { return x >= l && x < r && y >= t && y < b; } RectF inset(float d) const { return {l + d, t + d, r - d, b - d}; } };
static RectF RW(float x, float y, float w, float h) { return {x, y, x + w, y + h}; }
static RectF R4(float l, float t, float r, float b) { return {l, t, r, b}; }
static ID2D1Factory* g_fac; static IDWriteFactory* g_dw; static ID2D1HwndRenderTarget* g_rt; static ID2D1SolidColorBrush* g_br; static ID2D1StrokeStyle* g_round;
static float g_scale = 1.f; static std::wstring g_font = L"Segoe UI", g_fontDisp = L"Segoe UI";
static std::map<uint64_t, IDWriteTextFormat*> g_fmts;
static inline D2D1_RECT_F DR(const RectF& r) { return D2D1::RectF(r.l, r.t, r.r, r.b); }
static inline void Col(UINT32 c, float a) { g_br->SetColor(D2D1::ColorF(c, a)); }
static void Fill(const RectF& r, UINT32 c, float a = 1) { Col(c, a); g_rt->FillRectangle(DR(r), g_br); }
static void FillR(const RectF& r, float rad, UINT32 c, float a = 1) { Col(c, a); g_rt->FillRoundedRectangle(D2D1::RoundedRect(DR(r), rad, rad), g_br); }
static void StrokeR(const RectF& r, float rad, UINT32 c, float w = 1, float a = 1) { Col(c, a); RectF q = r.inset(w / 2); g_rt->DrawRoundedRectangle(D2D1::RoundedRect(DR(q), rad, rad), g_br, w); }
static void Line(float x1, float y1, float x2, float y2, UINT32 c, float w = 1, float a = 1) { Col(c, a); g_rt->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), g_br, w, g_round); }
static void Circle(float cx, float cy, float rad, UINT32 c, float a = 1) { Col(c, a); g_rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rad, rad), g_br); }
static void Grad(const RectF& r, float rad, const D2D1_GRADIENT_STOP* st, int n, D2D1_POINT_2F a, D2D1_POINT_2F b) {
    ID2D1GradientStopCollection* sc = nullptr; g_rt->CreateGradientStopCollection(st, n, &sc); if (!sc) return;
    ID2D1LinearGradientBrush* lg = nullptr; g_rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(a, b), sc, &lg); sc->Release(); if (!lg) return;
    g_rt->FillRoundedRectangle(D2D1::RoundedRect(DR(r), rad, rad), lg); lg->Release();
}
static void GradAccent(const RectF& r, float rad, float a = 1) {
    D2D1_GRADIENT_STOP st[2] = { {0.f, D2D1::ColorF(C::accent, a)}, {1.f, D2D1::ColorF(C::accent2, a)} };
    Grad(r, rad, st, 2, D2D1::Point2F(r.l, r.t), D2D1::Point2F(r.r, r.b));
}
enum { LEFT = 0, CENTER = 1, RIGHT = 2 };
static IDWriteTextFormat* Fmt(float size, int weight, int align, bool wrap, bool disp) {
    uint64_t key = (uint64_t)(size * 10) | ((uint64_t)weight << 16) | ((uint64_t)align << 28) | ((uint64_t)wrap << 31) | ((uint64_t)disp << 32);
    auto it = g_fmts.find(key); if (it != g_fmts.end()) return it->second;
    IDWriteTextFormat* f = nullptr;
    g_dw->CreateTextFormat((disp ? g_fontDisp : g_font).c_str(), nullptr, (DWRITE_FONT_WEIGHT)weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"en-us", &f);
    if (!f) return nullptr;
    f->SetTextAlignment(align == CENTER ? DWRITE_TEXT_ALIGNMENT_CENTER : align == RIGHT ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
    f->SetParagraphAlignment(wrap ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR : DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    f->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    if (!wrap) { IDWriteInlineObject* el = nullptr; g_dw->CreateEllipsisTrimmingSign(f, &el); DWRITE_TRIMMING tr = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 }; f->SetTrimming(&tr, el); if (el) el->Release(); }
    g_fmts[key] = f; return f;
}
static void Text(const std::wstring& s, const RectF& r, UINT32 c, float size, int weight = 400, int align = LEFT, float a = 1, bool wrap = false, bool disp = false) {
    if (s.empty() || r.w() <= 1) return; IDWriteTextFormat* f = Fmt(size, weight, align, wrap, disp); if (!f) return;
    Col(c, a); g_rt->DrawTextW(s.c_str(), (UINT32)s.size(), f, DR(r), g_br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
}
static float TextW(const std::wstring& s, float size, int weight = 400) {
    IDWriteTextFormat* f = Fmt(size, weight, LEFT, false, false); if (!f || s.empty()) return 0;
    IDWriteTextLayout* l = nullptr; g_dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), f, 4000.f, 100.f, &l); if (!l) return 0;
    DWRITE_TEXT_METRICS m; l->GetMetrics(&m); l->Release(); return m.widthIncludingTrailingWhitespace;
}
static UINT32 Mix(UINT32 a, UINT32 b, float t) { auto c = [&](int k) { int x = (a >> k) & 255, y = (b >> k) & 255; return (UINT32)(x + (y - x) * t + 0.5f) << k; }; return c(16) | c(8) | c(0); }
// The BITTI mark: eight pieces in place, the last one landing (same drawing as tools/make_brand.py)
static void Logo(const RectF& r) {
    float s = std::min(r.w(), r.h()); RectF b = RW(r.l + (r.w() - s) / 2, r.t + (r.h() - s) / 2, s, s);
    D2D1_GRADIENT_STOP st[2] = { {0.f, D2D1::ColorF(0x202A46)}, {1.f, D2D1::ColorF(0x0D111C)} }; Grad(b, s * 0.235f, st, 2, D2D1::Point2F(b.l, b.t), D2D1::Point2F(b.l, b.b));
    float pad = s * 0.19f, gap = s * 0.05f, c = (s - 2 * pad - 2 * gap) / 3.f;
    for (int y = 0; y < 3; y++) for (int x = 0; x < 3; x++) { bool last = x == 2 && y == 2; float o = last ? c * 0.16f : 0; FillR(RW(b.l + pad + x * (c + gap) + o, b.t + pad + y * (c + gap) + o, c, c), c * 0.24f, last ? C::seed : Mix(0x9DB4FF, 0x4766F0, (x + y) / 4.f)); }
}
static void CheckMark(float cx, float cy, float s, UINT32 c, float w) {
    ID2D1PathGeometry* g = nullptr; g_fac->CreatePathGeometry(&g); if (!g) return;
    ID2D1GeometrySink* k = nullptr; g->Open(&k);
    k->BeginFigure(D2D1::Point2F(cx - s * 0.42f, cy + s * 0.02f), D2D1_FIGURE_BEGIN_HOLLOW);
    k->AddLine(D2D1::Point2F(cx - s * 0.12f, cy + s * 0.32f)); k->AddLine(D2D1::Point2F(cx + s * 0.44f, cy - s * 0.28f));
    k->EndFigure(D2D1_FIGURE_END_OPEN); k->Close(); k->Release();
    Col(c, 1); g_rt->DrawGeometry(g, g_br, w, g_round); g->Release();
}

// ================================================================ UI model
enum Screen { S_WELCOME, S_PROGRESS, S_DONE, S_ERROR, U_WELCOME, U_PROGRESS, U_DONE };
enum Id { ID_NONE = 0, ID_CLOSE, ID_MIN, ID_PRIMARY, ID_SECONDARY, ID_CHANGE, ID_LINK, ID_CUSTOM, ID_TOG = 20 /* +0..4 install options, +5 purge */ };
struct Hit { RectF r; int id; bool focusable; };
static std::vector<Hit> g_hits; static int g_hot = 0, g_down = 0, g_focus = 0; static bool g_focusVisible = false;
static Screen g_screen = S_WELCOME; static ULONGLONG g_fadeAt = 0; static bool g_busy = false, g_workDone = false, g_workOk = false;
static float g_anim = 0, g_tog[8]; static std::wstring g_err, g_locWarn;
static float g_W = 860, g_H = 540; static bool g_custom = false, g_motion = true; static float g_customT = 0, g_mx = 430, g_my = 270; static ULONGLONG g_doneAt = 0;
static const UINT WM_WORKDONE = WM_APP + 1; static const UINT_PTR T_ANIM = 1;
static bool g_timerOn = false;

static bool* OptPtr(int i) { switch (i) { case 0: return &g_o.desktop; case 1: return &g_o.autostart; case 2: return &g_o.assoc; case 3: return &g_o.firewall; case 4: return &g_o.launch; default: return &g_o.purge; } }
static void StartAnim() { if (!g_timerOn && g_hwnd) { SetTimer(g_hwnd, T_ANIM, 15, nullptr); g_timerOn = true; } }
static void Invalidate() { if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE); }
static void Go(Screen s) { g_screen = s; g_fadeAt = GetTickCount64(); g_focus = 0; g_hot = 0; StartAnim(); Invalidate(); }

static void AddHit(const RectF& r, int id, bool focusable = true) { g_hits.push_back({r, id, focusable}); }
static void FocusRing(const RectF& r, float rad, int id) { if (g_focusVisible && g_focus == id) StrokeR(RW(r.l - 3, r.t - 3, r.w() + 6, r.h() + 6), rad + 3, C::accent, 2, 0.9f); }

static void Button(const RectF& r, const std::wstring& label, int id, bool primary, bool danger = false) {
    bool hot = g_hot == id, dn = g_down == id && hot;
    if (primary) FillR(r, 10, danger ? C::err : C::accent); else FillR(r, 10, C::field);
    if (hot) FillR(r, 10, 0xFFFFFF, primary ? 0.10f : 0.05f);
    if (dn) FillR(r, 10, 0x000000, 0.14f);
    Text(label, r, primary ? 0xFFFFFF : C::text, 14, 600, CENTER);
    FocusRing(r, 8, id); AddHit(r, id);
}
static void Toggle(const RectF& row, int idx, const std::wstring& label, const std::wstring& sub, bool last) {
    int id = ID_TOG + idx; bool on = *OptPtr(idx);
    if (g_hot == id) Fill(row, C::hover);
    float t = g_tog[idx];
    RectF tr = RW(row.r - 16 - 40, row.t + (row.h() - 22) / 2, 40, 22);
    if (t > 0.01f) GradAccent(tr, 11, t);
    if (t < 0.99f) { FillR(tr, 11, C::field, 1 - t); StrokeR(tr, 11, C::border2, 1, 1 - t); }
    float kx = tr.l + 11 + t * 18;
    Circle(kx, tr.t + 11, 8, 0xFFFFFF, 0.6f + 0.4f * t);
    Text(label, RW(row.l + 16, row.t + (sub.empty() ? 0 : (row.h() - 38) / 2), row.w() - 90, sub.empty() ? row.h() : 20), C::text, 14, 500);
    if (!sub.empty()) Text(sub, RW(row.l + 16, row.t + (row.h() - 38) / 2 + 20, row.w() - 90, 16), C::text2, 12);
    if (!last) Line(row.l + 16, row.b, row.r - 16, row.b, C::border, 1);
    if (g_focusVisible && g_focus == id) StrokeR(row.inset(2), 6, C::accent, 2, 0.9f);
    AddHit(row, id); (void)on;
}
static void BigTitle(const std::wstring& s, float y) { Text(s, RW(40, y, g_W - 80, 34), C::text, 24, 600, CENTER, 1, false, true); }
static void Body(const std::wstring& s, float y, float h, UINT32 c = C::text2) { Text(s, RW(70, y, g_W - 140, h), c, 13.5f, 400, CENTER, 1, true); }
static void Link(const std::wstring& s, float cy, int id) {
    float w = TextW(s, 13, 500); RectF r = RW((g_W - w) / 2, cy, w, 20);
    Text(s, r, C::accent, 13, 500, CENTER, g_hot == id ? 1 : 0.9f);
    if (g_hot == id) Line(r.l, r.b - 1, r.r, r.b - 1, C::accent, 1);
    FocusRing(r, 4, id); AddHit(r, id);
}
static void Badge(float cy, UINT32 c, int kind /* 0 check, 1 alert */) {
    float cx = g_W / 2; Circle(cx, cy, 34, c, 0.14f); Circle(cx, cy, 26, c, 1);
    if (kind == 0) CheckMark(cx, cy, 24, 0x0B0D12, 3.2f);
    else { Line(cx, cy - 11, cx, cy + 3, 0x0B0D12, 3.4f); Circle(cx, cy + 11, 2.2f, 0x0B0D12); }
}
static void BottomButtons(const std::wstring& primary, const std::wstring& secondary, bool danger = false, bool centered = false) {
    float y = g_H - 62, bw = 150, sw = 110, gap = 12;
    if (centered) {
        float total = bw + (secondary.empty() ? 0 : gap + sw), x = (g_W - total) / 2;
        Button(RW(x, y, bw, 40), primary, ID_PRIMARY, true, danger);
        if (!secondary.empty()) Button(RW(x + bw + gap, y, sw, 40), secondary, ID_SECONDARY, false);
    } else {
        Button(RW(g_W - 40 - bw, y, bw, 40), primary, ID_PRIMARY, true, danger);
        if (!secondary.empty()) Button(RW(g_W - 40 - bw - gap - sw, y, sw, 40), secondary, ID_SECONDARY, false);
    }
}
static std::wstring ModeWord(bool ing) {
    if (!g_exist) return ing ? L"Installing" : L"Install";
    if (g_cmp == 0) return ing ? L"Repairing" : L"Repair";
    if (g_cmp < 0) return ing ? L"Downgrading" : L"Downgrade";
    return ing ? L"Updating" : L"Update";
}

static void Header(const std::wstring& title, const std::wstring& line2) {
    Logo(RW(40, 60, 64, 64));
    Text(title, RW(122, 58, g_W - 160, 38), C::text, 30, 700, LEFT, 1, false, true);
    Text(line2, RW(123, 96, g_W - 160, 18), C::text2, 13);
    Text(L"Crafted by Manoj Bhat", RW(123, 114, g_W - 160, 16), C::faint, 12);
}

// ================================================================ the piece field: 81 pieces drift in and lock together into the BITTI mark as the install advances
static const int NP = 81; static const float P0 = 0.27f; // part of the mark is already there on the first screen
struct Piece { float sx, sy, rot, ph, depth; int order; ULONGLONG at; }; static Piece g_pc[NP]; static bool g_pcInit = false;
static void PieceHome(int i, float& x, float& y) { int c = i % 9, r = i / 9; const float t = 34, g = 5, bg = 12; x = 466 + c * (t + g) + (c / 3) * (bg - g); y = 96 + r * (t + g) + (r / 3) * (bg - g); }
static bool PieceLast(int i) { return i % 9 >= 6 && i / 9 >= 6; }
static void PiecesInit() {
    g_pcInit = true; uint32_t s = 2463534242u; auto rnd = [&]() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return (s % 10000) / 10000.f; };
    std::vector<int> a, b; for (int i = 0; i < NP; i++) (PieceLast(i) ? b : a).push_back(i);
    for (size_t k = a.size(); k > 1; k--) std::swap(a[k - 1], a[(size_t)(rnd() * k)]); for (size_t k = b.size(); k > 1; k--) std::swap(b[k - 1], b[(size_t)(rnd() * k)]);
    a.insert(a.end(), b.begin(), b.end());
    for (int k = 0; k < NP; k++) { Piece& p = g_pc[a[k]]; p.order = k; float an = rnd() * 6.2832f, d = 34 + rnd() * 96; p.sx = cosf(an) * d; p.sy = sinf(an) * d; p.rot = (rnd() - 0.5f) * 90; p.ph = rnd() * 6.2832f; p.depth = 0.4f + rnd() * 0.6f; p.at = 0; }
}
static void DrawPieces(float prog, float alpha) { // prog 0..1 of the install
    if (!g_pcInit) PiecesInit(); if (alpha <= 0.01f) return;
    ULONGLONG now = GetTickCount64(); float t = g_motion ? (now % 600000) / 1000.f : 0; float locked = (P0 + (1 - P0) * prog) * NP;
    for (int pass = 0; pass < 2; pass++) for (int i = 0; i < NP; i++) {
        Piece& p = g_pc[i]; bool in = p.order < locked - 0.001f; if (in && !p.at) p.at = prog <= 0 || !g_motion ? 1 : now; if (!in) p.at = 0;
        if ((pass == 1) != in) continue; // loose pieces first, locked ones above them
        float hx, hy; PieceHome(i, hx, hy); int c = i % 9, r = i / 9; float e = !in ? 0 : p.at == 1 ? 1 : std::min(1.f, (now - p.at) / 560.f);
        float k = e >= 1 ? 1 : 1 + 2.0f * powf(e - 1, 3) + 1.0f * powf(e - 1, 2); // ease out, slight overshoot
        float dx = (p.sx + sinf(t * 0.55f + p.ph) * 9 + (g_mx - 430) * 0.035f * p.depth) * (1 - k), dy = (p.sy + cosf(t * 0.45f + p.ph) * 9 + (g_my - 270) * 0.035f * p.depth) * (1 - k), ro = (p.rot + sinf(t * 0.3f + p.ph) * 10) * (1 - k);
        UINT32 base = PieceLast(i) ? Mix(0x86F0AE, 0x35C56F, ((c - 6) + (r - 6)) / 4.f) : Mix(0x9DB4FF, 0x4766F0, (c + r) / 14.f); float a = in ? 1.f : 0.10f + 0.16f * p.depth, sz = 34 * (in ? 1.f : 0.6f + 0.35f * p.depth);
        if (in && p.at > 1) { float fl = 1 - std::min(1.f, (now - p.at) / 900.f); if (fl > 0) base = Mix(base, 0xFFFFFF, fl * 0.55f); a = 0.35f + 0.65f * e; }
        if (g_doneAt) { float w = (now - g_doneAt) / 1000.f * 13 - (c + r); if (w > 0 && w < 4) { float b = sinf(w / 4 * 3.1416f); base = Mix(base, 0xFFFFFF, b * 0.45f); sz *= 1 + 0.10f * b; } }
        float cx = hx + 17 + dx, cy = hy + 17 + dy; g_rt->SetTransform(D2D1::Matrix3x2F::Rotation(ro, D2D1::Point2F(cx, cy))); RectF q = RW(cx - sz / 2, cy - sz / 2, sz, sz);
        FillR(q, sz * 0.24f, base, a * alpha); g_rt->SetTransform(D2D1::Matrix3x2F::Identity());
    }
}
static void TextLink(const std::wstring& s, float x, float y, int id) {
    float w = TextW(s, 13.5f, 600); RectF r = RW(x, y, w + 4, 22); Text(s, r, g_hot == id ? C::text : C::text2, 13.5f, 600); if (g_hot == id) Line(r.l, r.b - 1, r.l + w, r.b - 1, C::text2, 1); FocusRing(r, 4, id); AddHit(r, id);
}
static const float LX = 52, LW = 340;
static void Foot(const std::wstring& s) { Text(s, RW(LX, g_H - 66, LW, 34), C::faint, 12, 400, LEFT, 1, true); }
static void PaintWelcome() {
    DrawPieces(0, 1 - g_customT);
    Text(L"BITTI", RW(LX - 3, 92, LW, 66), C::text, 54, 700, LEFT, 1, false, true);
    Text(L"The torrent client that tells you what your download is doing, and whether it can finish.", RW(LX, 168, LW - 10, 72), C::text2, 16, 400, LEFT, 1, true);
    std::wstring v = std::wstring(L"Version ") + kVersion; if (g_exist && g_cmp > 0) v += L", replaces " + g_existVer; else if (g_exist && g_cmp == 0) v += L", already installed"; else if (g_exist) v += L", older than the installed " + g_existVer;
    Text(v, RW(LX, 244, LW, 20), C::faint, 13);
    Button(RW(LX, 292, 176, 46), ModeWord(false), ID_PRIMARY, true);
    TextLink(g_custom ? L"Hide options" : L"Options", LX + 198, 304, ID_CUSTOM);
    Foot(g_o.firewall ? L"Installs for your account only. Windows asks for permission once, and that covers everything BITTI needs." : L"Installs for your account only. No permission needed.");
    Text(L"Crafted by Manoj Bhat", RW(LX, g_H - 30, LW, 16), C::faint, 12);
    if (g_customT > 0.01f) {
        float ox = 440 + (1 - g_customT) * 36; g_rt->PushAxisAlignedClip(D2D1::RectF(430, 40, g_W, g_H), D2D1_ANTIALIAS_MODE_ALIASED);
        RectF panel = RW(ox, 92, 372, 4 * 58); FillR(panel, 12, C::panel); StrokeR(panel, 12, C::border);
        struct { const wchar_t* l; const wchar_t* s; } rows[4] = { { L"Desktop shortcut", L"Puts BITTI on your desktop" }, { L"Finish downloads after a restart", L"Starts with Windows only if work is left" },
            { L"Open magnet links and .torrent files", L"Links from your browser come to BITTI" }, { L"Let peers connect to you", L"Firewall rule, so more peers can reach you" } };
        for (int i = 0; i < 4; i++) Toggle(RW(panel.l + 1, panel.t + i * 58, panel.w() - 2, 58), i, rows[i].l, rows[i].s, i == 3);
        float ly = panel.b + 20; Text(g_exist ? L"Installed in" : L"Install to", RW(ox + 2, ly, 300, 16), C::text2, 12.5f);
        RectF box = RW(ox, ly + 22, g_exist ? 372 : 268, 38); FillR(box, 9, C::field); Text(g_o.dir, RW(box.l + 12, box.t, box.w() - 24, box.h()), C::text, 13);
        if (!g_exist) Button(RW(box.r + 8, box.t, 96, 38), L"Change", ID_CHANGE, false);
        if (!g_locWarn.empty()) Text(g_locWarn, RW(ox, box.b + 6, 372, 34), C::err, 12, 400, LEFT, 1, true);
        if (g_customT < 0.99f) Fill(R4(430, 40, g_W, g_H), C::canvas, 1 - g_customT);
        g_rt->PopAxisAlignedClip();
    }
}
static void CheckRow(float y, const wchar_t* s, float from, float to, bool skip = false) {
    float p = g_anim; bool done = p >= to, now = p >= from && !done; Circle(LX + 9, y + 10, 9, done ? (skip ? C::warn : C::seed) : C::field);
    if (done && !skip) CheckMark(LX + 9, y + 10, 9, C::canvas, 2); else if (now) { float a = (GetTickCount64() % 1000) / 1000.f; Circle(LX + 9, y + 10, 3 + 2 * sinf(a * 3.1416f), C::accent); }
    Text(s, RW(LX + 30, y, LW - 30, 20), done || now ? C::text : C::faint, 14, now ? 600 : 400);
}
static void PaintProgress(bool un) {
    if (un) {
        Logo(RW((g_W - 56) / 2, 70, 56, 56)); BigTitle(L"Removing BITTI", 146); Text(StepText(), RW(40, 186, g_W - 80, 20), C::text2, 13, 400, CENTER);
        RectF bar = RW(90, 232, g_W - 180, 8); FillR(bar, 4, C::field); FillR(RW(bar.l, bar.t, std::max(8.f, bar.w() * g_anim), 8), 4, C::accent); return;
    }
    DrawPieces(g_anim, 1); wchar_t pct[16]; swprintf(pct, 16, L"%d%%", (int)(g_anim * 100 + 0.5f));
    Text(pct, RW(LX - 3, 92, LW, 66), C::text, 54, 700, LEFT, 1, false, true); Text(ModeWord(true) + L" BITTI", RW(LX, 168, LW, 24), C::text2, 16);
    CheckRow(226, L"Program files", 0, 0.62f); CheckRow(258, L"Shortcuts", 0.62f, 0.79f); CheckRow(290, g_o.assoc ? L"Links, .torrent files and startup" : L"Startup and settings", 0.79f, 0.87f);
    if (g_o.firewall) CheckRow(322, L"Permission to receive connections", 0.87f, 0.99f, g_fwSkipped);
    if (g_o.firewall && g_prog >= 0.86f && !g_workDone) Foot(L"If Windows shows a permission window, choose Yes. It is asked only this once.");
    else if (g_exist) Foot(L"Your torrents and settings stay as they are.");
}
static void PaintDone() {
    DrawPieces(1, 1);
    Text(!g_exist ? L"Ready" : g_cmp == 0 ? L"Repaired" : L"Updated", RW(LX - 3, 92, LW, 66), C::text, 54, 700, LEFT, 1, false, true);
    Text(L"BITTI is in your Start menu. Paste a magnet link to begin.", RW(LX, 168, LW - 20, 48), C::text2, 16, 400, LEFT, 1, true);
    Button(RW(LX, 238, 176, 46), g_launched ? L"Close" : L"Open BITTI", ID_PRIMARY, true); if (!g_launched) TextLink(L"Close", LX + 198, 250, ID_SECONDARY);
    float y = 318; if (g_fwSkipped) { Text(L"The firewall permission was not given. Downloads work, but fewer peers can reach you. Run this setup again to add it.", RW(LX, y, LW, 52), C::warn, 13, 400, LEFT, 1, true); y += 62; }
    if (g_o.assoc) { Text(L"Only you can choose the default app:", RW(LX, y, LW, 20), C::text2, 13); TextLink(L"Choose BITTI in Default Apps", LX, y + 22, ID_LINK); }
}
static void PaintError() {
    Badge(124, C::err, 1);
    BigTitle(g_uninstall ? L"Uninstall couldn't finish" : L"Setup couldn't finish", 178);
    Body(g_err, 220, 80);
    wchar_t tmp[MAX_PATH] = L""; GetTempPathW(MAX_PATH, tmp);
    Text(std::wstring(L"Details: ") + tmp + L"BITTI-Setup.log", RW(40, 306, g_W - 80, 16), C::faint, 11.5f, 400, CENTER);
    BottomButtons(L"Try again", L"Close", false, true);
}
static void PaintUnWelcome() {
    Header(L"Uninstall BITTI", g_existVer.empty() ? std::wstring(L"Installed in ") + g_o.dir : L"Version " + g_existVer + L" in " + g_o.dir);
    Text(L"This removes BITTI, its shortcuts, startup entry, file associations and firewall rule from this PC. Files you downloaded are never touched.",
         RW(40, 146, g_W - 80, 44), C::text2, 13.5f, 400, LEFT, 1, true);
    RectF panel = RW(40, 200, g_W - 80, 54);
    FillR(panel, 10, C::panel); StrokeR(panel, 10, C::border);
    g_rt->PushAxisAlignedClip(DR(panel.inset(1)), D2D1_ANTIALIAS_MODE_ALIASED);
    Toggle(panel, 5, L"Also remove my settings and torrent list", L"Deletes BITTI's data in %APPDATA%\\BITTI \x2014 not your downloads", true);
    g_rt->PopAxisAlignedClip();
    Line(0, g_H - 82, g_W, g_H - 82, C::border, 1);
    BottomButtons(L"Uninstall", L"Cancel", true);
}
static void PaintUnDone() {
    Badge(96, C::seed, 0);
    BigTitle(L"BITTI has been removed", 146);
    Body(g_fwSkipped ? L"The firewall rule named \"BITTI\" was left in place because permission was declined. You can delete it in Windows Defender Firewall."
                     : L"Thanks for using BITTI. Your downloaded files are where you left them.", 186, 60, g_fwSkipped ? C::warn : C::text2);
    BottomButtons(L"Close", L"", false, true);
}

static void Paint() {
    if (!g_rt) {
        RECT rc; GetClientRect(g_hwnd, &rc);
        D2D1_RENDER_TARGET_PROPERTIES p = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_UNKNOWN, D2D1_ALPHA_MODE_IGNORE), 96.f * g_scale, 96.f * g_scale);
        g_fac->CreateHwndRenderTarget(p, D2D1::HwndRenderTargetProperties(g_hwnd, D2D1::SizeU(rc.right, rc.bottom)), &g_rt);
        if (!g_rt) return;
        g_rt->CreateSolidColorBrush(D2D1::ColorF(0xFFFFFF), &g_br); g_rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    }
    g_hits.clear();
    g_rt->BeginDraw(); g_rt->SetTransform(D2D1::Matrix3x2F::Identity()); g_rt->Clear(D2D1::ColorF(C::canvas));
    // title bar
    Logo(RW(14, 11, 18, 18));
    Text(g_uninstall ? L"BITTI Uninstall" : L"BITTI Setup", RW(40, 0, 300, 40), C::text2, 12, 500);
    RectF mn = RW(g_W - 92, 0, 46, 36), cl = RW(g_W - 46, 0, 46, 36);
    if (g_hot == ID_MIN) Fill(mn, 0xFFFFFF, 0.07f);
    if (g_hot == ID_CLOSE) Fill(cl, 0xC42B1C);
    Line(mn.l + 18, 18.5f, mn.r - 18, 18.5f, C::text2, 1);
    UINT32 xc = g_hot == ID_CLOSE ? 0xFFFFFF : (g_busy ? C::faint : C::text2);
    Line(cl.l + 18, 13, cl.r - 18, 23, xc, 1); Line(cl.r - 18, 13, cl.l + 18, 23, xc, 1);
    AddHit(mn, ID_MIN, false); AddHit(cl, ID_CLOSE, false);
    switch (g_screen) {
    case S_WELCOME: PaintWelcome(); break;
    case S_PROGRESS: PaintProgress(false); break;
    case S_DONE: PaintDone(); break;
    case S_ERROR: PaintError(); break;
    case U_WELCOME: PaintUnWelcome(); break;
    case U_PROGRESS: PaintProgress(true); break;
    case U_DONE: PaintUnDone(); break;
    }
    float f = 1.f - (float)(GetTickCount64() - g_fadeAt) / 220.f;
    if (f > 0) Fill(RW(0, 40, g_W, g_H - 40), C::canvas, f * f);
    if (g_rt->EndDraw() == (HRESULT)D2DERR_RECREATE_TARGET) { if (g_br) g_br->Release(); g_br = nullptr; g_rt->Release(); g_rt = nullptr; Invalidate(); }
}

// ================================================================ actions
static DWORD WINAPI Worker(LPVOID) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::wstring err; bool ok = g_uninstall ? DoUninstall(err) : DoInstall(err);
    if (!ok) Log(L"FAILED: %ls", err.c_str());
    g_err = err; CoUninitialize();
    PostMessageW(g_hwnd, WM_WORKDONE, ok, 0);
    return 0;
}
static void StartWork() {
    g_busy = true; g_workDone = false; g_anim = 0; g_prog = 0; g_launched = false; g_fwSkipped = false;
    Go(g_uninstall ? U_PROGRESS : S_PROGRESS);
    HANDLE t = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr); if (t) CloseHandle(t); else { g_busy = false; g_err = L"Couldn't start the installer thread."; Go(S_ERROR); }
}
static void Finish() { // called once the bar has reached 100 %
    g_busy = false;
    if (!g_workOk) { Go(S_ERROR); return; }
    if (g_uninstall) { Go(U_DONE); return; }
    std::wstring exe = g_o.dir + L"\\" LIFE_EXE_NAME;
    if (g_o.launch) LaunchApp(exe, false);
    else if (g_wasRunning) LaunchApp(exe, true); // it was running before the update: bring it back in the tray
    g_doneAt = GetTickCount64(); Go(S_DONE);
}
static void PickFolder() {
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IFileOpenDialog, (void**)&d)) || !d) return;
    DWORD o = 0; d->GetOptions(&o); d->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    d->SetTitle(L"Choose where to install BITTI");
    std::wstring start = DirOf(g_o.dir); IShellItem* si = nullptr;
    if (DirExists(start) && SUCCEEDED(SHCreateItemFromParsingName(start.c_str(), nullptr, IID_IShellItem, (void**)&si)) && si) { d->SetFolder(si); si->Release(); }
    if (SUCCEEDED(d->Show(g_hwnd))) {
        IShellItem* r = nullptr;
        if (SUCCEEDED(d->GetResult(&r)) && r) {
            PWSTR p = nullptr;
            if (SUCCEEDED(r->GetDisplayName(SIGDN_FILESYSPATH, &p)) && p) {
                std::wstring base = p; CoTaskMemFree(p);
                while (base.size() > 3 && base.back() == L'\\') base.pop_back();
                std::wstring dir = (_wcsicmp(FileOf(base).c_str(), L"BITTI") == 0) ? base : (base.back() == L'\\' ? base + L"BITTI" : base + L"\\BITTI");
                std::wstring probe = DirExists(dir) ? dir : base;
                if (CanWriteIn(probe)) { g_o.dir = dir; g_locWarn.clear(); }
                else g_locWarn = L"You can't write to that folder without admin rights \x2014 pick one in your user profile.";
            }
            r->Release();
        }
    }
    d->Release(); Invalidate();
}
static void CloseWindow() { if (g_busy) { MessageBeep(MB_ICONWARNING); return; } DestroyWindow(g_hwnd); }
static void Activate(int id) {
    if (id == ID_CLOSE) { CloseWindow(); return; }
    if (id == ID_MIN) { ShowWindow(g_hwnd, SW_MINIMIZE); return; }
    if (id >= ID_TOG && id <= ID_TOG + 5) { bool* b = OptPtr(id - ID_TOG); *b = !*b; StartAnim(); Invalidate(); return; }
    if (id == ID_CHANGE) { PickFolder(); return; }
    if (id == ID_CUSTOM) { g_custom = !g_custom; if (!g_motion) g_customT = g_custom ? 1.f : 0.f; StartAnim(); Invalidate(); return; }
    if (id == ID_LINK) { Life_OpenDefaultAppsSettings(); return; }
    std::wstring exe = g_o.dir + L"\\" LIFE_EXE_NAME;
    switch (g_screen) {
    case S_WELCOME: if (id == ID_PRIMARY) StartWork(); else CloseWindow(); break;
    case U_WELCOME: if (id == ID_PRIMARY) StartWork(); else CloseWindow(); break;
    case S_DONE:
        if (g_launched) { if (id == ID_SECONDARY) LaunchApp(exe, false); }
        else if (id == ID_PRIMARY) LaunchApp(exe, false);
        CloseWindow(); break;
    case S_ERROR: if (id == ID_PRIMARY) Go(g_uninstall ? U_WELCOME : S_WELCOME); else CloseWindow(); break;
    case U_DONE: CloseWindow(); break;
    default: break;
    }
}
static int HitAt(float x, float y) { for (int i = (int)g_hits.size() - 1; i >= 0; i--) if (g_hits[i].r.in(x, y)) return g_hits[i].id; return 0; }
static void MoveFocus(int dir) {
    std::vector<int> ids; for (auto& h : g_hits) if (h.focusable) ids.push_back(h.id);
    if (ids.empty()) return;
    auto it = std::find(ids.begin(), ids.end(), g_focus);
    int i = it == ids.end() ? (dir > 0 ? 0 : (int)ids.size() - 1) : (int)(it - ids.begin()) + dir;
    g_focus = ids[(i + (int)ids.size()) % (int)ids.size()]; g_focusVisible = true; Invalidate();
}

// ================================================================ window
static void ApplyDpi(UINT dpi) { g_scale = dpi / 96.f; if (g_rt) g_rt->SetDpi(96.f * g_scale, 96.f * g_scale); }
static UINT WindowDpi(HWND h) { typedef UINT (WINAPI *GD)(HWND); static GD f = (GD)(void*)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"); if (f) return f(h); HDC dc = GetDC(nullptr); UINT d = GetDeviceCaps(dc, LOGPIXELSX); ReleaseDC(nullptr, dc); return d; }

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_NCCALCSIZE: if (w) return 0; break;
    case WM_NCHITTEST: {
        POINT p = {(short)LOWORD(l), (short)HIWORD(l)}; ScreenToClient(h, &p);
        float x = p.x / g_scale, y = p.y / g_scale;
        if (y < 40 && HitAt(x, y) == 0) return HTCAPTION;
        return HTCLIENT;
    }
    case WM_DPICHANGED: { ApplyDpi(HIWORD(w)); RECT* r = (RECT*)l; SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE); Invalidate(); return 0; }
    case WM_SIZE: if (g_rt) g_rt->Resize(D2D1::SizeU(LOWORD(l), HIWORD(l))); Invalidate(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(h, &ps); Paint(); EndPaint(h, &ps); return 0; }
    case WM_TIMER: {
        if (w != T_ANIM) return 0;
        bool more = false;
        for (int i = 0; i < 6; i++) { float t = *OptPtr(i) ? 1.f : 0.f, d = t - g_tog[i]; if (fabsf(d) > 0.01f) { g_tog[i] += d * 0.3f; more = true; } else g_tog[i] = t; }
        if (g_screen == S_PROGRESS || g_screen == U_PROGRESS) {
            more = true;
            float target = g_prog; if (!g_workDone) target = std::min(target, 0.97f);
            float stp = (target - g_anim) * 0.12f + (target > g_anim ? 0.002f : 0); if (g_motion && !g_uninstall) stp = std::min(stp, 0.0075f); /* about 2.5 s from start to finish, so every piece can be seen landing */ g_anim += stp; if (g_anim > target) g_anim = target;
            if (g_workDone && (!g_workOk || g_anim >= 0.995f)) { g_anim = 1; Finish(); }
        }
        { float ct = g_custom ? 1.f : 0.f; if (fabsf(ct - g_customT) > 0.005f) { g_customT += (ct - g_customT) * 0.22f; more = true; } else g_customT = ct; }
        if (g_motion && g_screen == S_WELCOME && !IsIconic(h)) more = true; if (g_screen == S_DONE && GetTickCount64() - g_doneAt < 2500) more = true;
        if (GetTickCount64() - g_fadeAt < 240) more = true;
        if (!more) { KillTimer(h, T_ANIM); g_timerOn = false; }
        Invalidate(); return 0;
    }
    case WM_WORKDONE: g_workDone = true; g_workOk = w != 0; if (g_workOk) g_prog = 1.f; StartAnim(); return 0;
    case WM_MOUSEMOVE: {
        float x = (short)LOWORD(l) / g_scale, y = (short)HIWORD(l) / g_scale; int id = HitAt(x, y);
        g_mx += (x - g_mx) * 0.3f; g_my += (y - g_my) * 0.3f;
        TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, h, 0 }; TrackMouseEvent(&t);
        if (id != g_hot) { g_hot = id; Invalidate(); }
        return 0;
    }
    case WM_MOUSELEAVE: g_hot = 0; Invalidate(); return 0;
    case WM_SETCURSOR: if (LOWORD(l) == HTCLIENT) { SetCursor(LoadCursor(nullptr, g_hot ? IDC_HAND : IDC_ARROW)); return TRUE; } break;
    case WM_LBUTTONDOWN: { float x = (short)LOWORD(l) / g_scale, y = (short)HIWORD(l) / g_scale; g_down = HitAt(x, y); g_focusVisible = false; SetCapture(h); Invalidate(); return 0; }
    case WM_LBUTTONUP: {
        ReleaseCapture(); float x = (short)LOWORD(l) / g_scale, y = (short)HIWORD(l) / g_scale; int id = HitAt(x, y), d = g_down; g_down = 0;
        if (id && id == d) { if (id >= ID_TOG || id == ID_PRIMARY || id == ID_SECONDARY || id == ID_CHANGE || id == ID_LINK || id == ID_CUSTOM) g_focus = id; Activate(id); }
        Invalidate(); return 0;
    }
    case WM_KEYDOWN:
        if (w == VK_TAB) { MoveFocus(GetKeyState(VK_SHIFT) < 0 ? -1 : 1); return 0; }
        if (w == VK_SPACE || w == VK_RETURN) {
            if (g_busy) return 0;
            if (g_focus && g_focusVisible) Activate(g_focus); else if (w == VK_RETURN) Activate(ID_PRIMARY);
            return 0;
        }
        if (w == VK_ESCAPE) { if (!g_busy) CloseWindow(); return 0; }
        break;
    case WM_SYSCOMMAND: if ((w & 0xFFF0) == SC_CLOSE) { CloseWindow(); return 0; } break;
    case WM_CLOSE: CloseWindow(); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static bool HasFamily(const wchar_t* n) {
    IDWriteFontCollection* c = nullptr; if (FAILED(g_dw->GetSystemFontCollection(&c, FALSE)) || !c) return false;
    UINT32 i; BOOL e = FALSE; c->FindFamilyName(n, &i, &e); c->Release(); return e != FALSE;
}

static int RunUI(HINSTANCE hi) {
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &g_fac)) ||
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&g_dw)))) {
        MessageBoxW(nullptr, L"This setup needs Direct2D (Windows 7 SP1 or later).", L"BITTI Setup", MB_ICONERROR); return 1;
    }
    D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
    g_fac->CreateStrokeStyle(sp, nullptr, 0, &g_round);
    if (HasFamily(L"Segoe UI Variable Text")) g_font = L"Segoe UI Variable Text";
    if (HasFamily(L"Segoe UI Variable Display")) g_fontDisp = L"Segoe UI Variable Display";
    for (int i = 0; i < 6; i++) g_tog[i] = *OptPtr(i) ? 1.f : 0.f;
    { BOOL an = TRUE; if (SystemParametersInfoW(0x1042 /* SPI_GETCLIENTAREAANIMATION */, 0, &an, 0)) g_motion = an != FALSE; }
    if (g_uninstall) { g_W = 580; g_H = 380; } else g_o.launch = g_flagLaunch; // the last screen has its own Open button

    WNDCLASSEXW wc = {}; wc.cbSize = sizeof wc; wc.lpfnWndProc = WndProc; wc.hInstance = hi; wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(1)); wc.hIconSm = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, 0);
    wc.lpszClassName = L"BITTISetupWnd"; wc.hbrBackground = CreateSolidBrush(RGB(0x0B, 0x0D, 0x12));
    RegisterClassExW(&wc);
    POINT cur; GetCursorPos(&cur); MONITORINFO mi = { sizeof mi }; GetMonitorInfoW(MonitorFromPoint(cur, MONITOR_DEFAULTTOPRIMARY), &mi);
    g_hwnd = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, g_uninstall ? L"Uninstall BITTI" : L"BITTI Setup",
                             WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, mi.rcWork.left + 40, mi.rcWork.top + 40, 200, 200, nullptr, nullptr, hi, nullptr);
    if (!g_hwnd) return 1;
    ApplyDpi(WindowDpi(g_hwnd));
    int pw = (int)(g_W * g_scale + 0.5f), ph = (int)(g_H * g_scale + 0.5f);
    RECT wa = mi.rcWork;
    SetWindowPos(g_hwnd, nullptr, wa.left + (wa.right - wa.left - pw) / 2, wa.top + (wa.bottom - wa.top - ph) / 2, pw, ph, SWP_NOZORDER | SWP_FRAMECHANGED);
    if (HMODULE d = LoadLibraryExW(L"dwmapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        typedef HRESULT (WINAPI *SA)(HWND, DWORD, LPCVOID, DWORD); typedef HRESULT (WINAPI *EF)(HWND, const MARGINS*);
        BOOL dark = TRUE; int corner = 2;
        if (auto f = (SA)(void*)GetProcAddress(d, "DwmSetWindowAttribute")) { f(g_hwnd, 20, &dark, sizeof dark); f(g_hwnd, 33, &corner, sizeof corner); }
        if (auto e = (EF)(void*)GetProcAddress(d, "DwmExtendFrameIntoClientArea")) { MARGINS mg = {0, 0, 1, 0}; e(g_hwnd, &mg); }
    }
    Go(g_uninstall ? U_WELCOME : S_WELCOME);
    ShowWindow(g_hwnd, SW_SHOWNORMAL); SetForegroundWindow(g_hwnd); UpdateWindow(g_hwnd);
    MSG msg; while (GetMessageW(&msg, nullptr, 0, 0)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    if (!g_workDone) return 2;
    return g_workOk ? 0 : 1;
}

// ================================================================ entry
static void ParseArgs() {
    int n = 0; LPWSTR* av = CommandLineToArgvW(GetCommandLineW(), &n);
    for (int i = 1; av && i < n; i++) {
        std::wstring a = av[i]; if (a.empty() || (a[0] != L'/' && a[0] != L'-')) continue;
        while (!a.empty() && (a[0] == L'/' || a[0] == L'-')) a.erase(0, 1);
        std::wstring k = Lower(a);
        if (k == L"s" || k == L"silent" || k == L"quiet") g_silent = true;
        else if (k == L"uninstall") g_uninstall = true;
        else if (k == L"purge") g_o.purge = true;
        else if (k == L"nodesktop") g_noDesktop = true;
        else if (k == L"noautostart") g_noAutostart = true;
        else if (k == L"noassoc") g_noAssoc = true;
        else if (k == L"firewall") g_flagFirewall = true;
        else if (k == L"launch") g_flagLaunch = true;
    }
    if (av) LocalFree(av);
    if (_wcsicmp(FileOf(Life_ExePath()).c_str(), LIFE_UNINSTALLER) == 0) g_uninstall = true; // double-clicked "Uninstall BITTI.exe"
}
static std::wstring ArgDir() { // NSIS-style /D=... : rest of the raw command line
    std::wstring cl = GetCommandLineW(); std::wstring lc = Lower(cl);
    size_t p = lc.find(L" /d="); if (p == std::wstring::npos) p = lc.find(L" -d="); if (p == std::wstring::npos) return L"";
    std::wstring d = cl.substr(p + 4);
    while (!d.empty() && (iswspace(d.back()) || d.back() == L'"' || d.back() == L'\\')) d.pop_back();
    while (!d.empty() && (d[0] == L'"' || iswspace(d[0]))) d.erase(0, 1);
    wchar_t full[MAX_PATH * 2]; if (!d.empty() && GetFullPathNameW(d.c_str(), MAX_PATH * 2, full, nullptr)) d = full;
    return d;
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int) {
    InitializeCriticalSection(&g_cs);
    SetCurrentDirectoryW(SysDir().c_str()); // never hold the install folder open
    ParseArgs();
    HANDLE one = CreateMutexW(nullptr, TRUE, L"Local\\BITTI_Setup_v1");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND w = FindWindowW(L"BITTISetupWnd", nullptr)) { ShowWindow(w, SW_RESTORE); SetForegroundWindow(w); }
        return 3;
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Log(L"---- %ls %ls %ls", g_uninstall ? L"uninstall" : L"install", g_silent ? L"silent" : L"ui", GetCommandLineW());
    DetectExisting();
    if (g_uninstall && !g_existDir.empty()) g_o.dir = g_existDir;
    if (!g_uninstall) { std::wstring d = ArgDir(); if (!d.empty() && !g_exist) g_o.dir = d; }
    int rc;
    if (g_silent) {
        std::wstring err; bool ok = g_uninstall ? DoUninstall(err) : DoInstall(err);
        if (!ok) Log(L"FAILED: %ls", err.c_str());
        if (ok && !g_uninstall && g_o.launch) LaunchApp(g_o.dir + L"\\" LIFE_EXE_NAME, false);
        else if (ok && !g_uninstall && g_wasRunning) LaunchApp(g_o.dir + L"\\" LIFE_EXE_NAME, true);
        rc = ok ? 0 : 1;
    } else rc = RunUI(hi);
    CoUninitialize();
    if (one) { ReleaseMutex(one); CloseHandle(one); }
    SpawnSelfDelete();
    Log(L"exit %d", rc);
    return rc;
}
