// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// gui_lifecycle.cpp - see gui_lifecycle.h for contracts.
// Links against stock DLLs only: kernel32, user32, advapi32, shell32, ole32.
#include "gui_lifecycle.h"
#include <shlobj.h>
#include <shellapi.h>
#include <knownfolders.h>
#include <cwchar>
#include <cwctype>

namespace lifex {

static std::wstring Lower(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }

bool RefersTo(const std::wstring& value, const std::wstring& exe) {
    if (value.empty() || exe.empty()) return false;
    return Lower(value).find(Lower(exe)) != std::wstring::npos;
}

bool FileExists(const std::wstring& p) { DWORD a = GetFileAttributesW(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }
bool DirExists(const std::wstring& p) { DWORD a = GetFileAttributesW(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY); }

std::wstring KnownFolder(const GUID& id) {
    PWSTR p = nullptr; std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) r = p;
    if (p) CoTaskMemFree(p);
    return r;
}

std::wstring RegGetStr(HKEY root, const std::wstring& key, const wchar_t* name) {
    HKEY k; if (RegOpenKeyExW(root, key.c_str(), 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return L"";
    DWORD type = 0, cb = 0; std::wstring r;
    if (RegQueryValueExW(k, name, nullptr, &type, nullptr, &cb) == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && cb >= sizeof(wchar_t)) {
        std::vector<wchar_t> buf(cb / sizeof(wchar_t) + 1, 0);
        if (RegQueryValueExW(k, name, nullptr, &type, (BYTE*)buf.data(), &cb) == ERROR_SUCCESS) r = buf.data();
    }
    RegCloseKey(k); return r;
}
bool RegSetStr(HKEY root, const std::wstring& key, const wchar_t* name, const std::wstring& val) {
    HKEY k; if (RegCreateKeyExW(root, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
    LONG r = RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)val.c_str(), (DWORD)((val.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(k); return r == ERROR_SUCCESS;
}
bool RegSetDword(HKEY root, const std::wstring& key, const wchar_t* name, DWORD val) {
    HKEY k; if (RegCreateKeyExW(root, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
    LONG r = RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE*)&val, sizeof val);
    RegCloseKey(k); return r == ERROR_SUCCESS;
}
static bool RegSetNone(HKEY root, const std::wstring& key, const wchar_t* name) {
    HKEY k; if (RegCreateKeyExW(root, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
    LONG r = RegSetValueExW(k, name, 0, REG_NONE, nullptr, 0);
    RegCloseKey(k); return r == ERROR_SUCCESS;
}
static void RegDelValue(HKEY root, const std::wstring& key, const wchar_t* name) {
    HKEY k; if (RegOpenKeyExW(root, key.c_str(), 0, KEY_SET_VALUE, &k) == ERROR_SUCCESS) { RegDeleteValueW(k, name); RegCloseKey(k); }
}
static bool RegKeyExists(HKEY root, const std::wstring& key) {
    HKEY k; if (RegOpenKeyExW(root, key.c_str(), 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return false; RegCloseKey(k); return true;
}
static void RegDelTree(HKEY root, const std::wstring& key) { RegDeleteTreeW(root, key.c_str()); RegDeleteKeyW(root, key.c_str()); }

static const std::wstring kClasses = L"Software\\Classes\\";

// ---------------------------------------------------------------- autostart
std::wstring RunValue() { return RegGetStr(HKEY_CURRENT_USER, LIFE_RUN_KEY, LIFE_RUN_VALUE); }

// exe path inside a Run value like "\"C:\x\BITTI.exe\" --autostart"
static std::wstring ExeOfCommand(const std::wstring& v) {
    if (v.empty()) return L"";
    if (v[0] == L'"') { size_t e = v.find(L'"', 1); return e == std::wstring::npos ? v.substr(1) : v.substr(1, e - 1); }
    size_t e = Lower(v).find(L".exe"); return e == std::wstring::npos ? v : v.substr(0, e + 4);
}

void SetAutostart(const std::wstring& exe, bool on) {
    if (on) RegSetStr(HKEY_CURRENT_USER, LIFE_RUN_KEY, LIFE_RUN_VALUE, L"\"" + exe + L"\" " LIFE_AUTOSTART_ARG);
    else {
        std::wstring v = RunValue();
        if (!v.empty() && (RefersTo(v, exe) || !FileExists(ExeOfCommand(v)))) RegDelValue(HKEY_CURRENT_USER, LIFE_RUN_KEY, LIFE_RUN_VALUE);
    }
}
bool AutostartPointsTo(const std::wstring& exe) { return RefersTo(RunValue(), exe); }

// ---------------------------------------------------------------- file types
static std::wstring CommandOf(const std::wstring& classKey) { return RegGetStr(HKEY_CURRENT_USER, kClasses + classKey + L"\\shell\\open\\command", nullptr); }

void RegisterFileTypes(const std::wstring& exe) {
    HKEY H = HKEY_CURRENT_USER;
    const std::wstring cmd = L"\"" + exe + L"\" \"%1\"", icon = L"\"" + exe + L"\",0";
    // ProgID for .torrent
    std::wstring p = kClasses + LIFE_PROGID_TORRENT;
    RegSetStr(H, p, nullptr, L"BitTorrent file"); RegSetStr(H, p, L"FriendlyTypeName", L"BitTorrent file"); RegSetStr(H, p, L"AppUserModelID", LIFE_AUMID);
    RegSetStr(H, p + L"\\DefaultIcon", nullptr, icon); RegSetStr(H, p + L"\\shell", nullptr, L"open");
    RegSetStr(H, p + L"\\shell\\open\\command", nullptr, cmd);
    // ProgID for magnet (used by Capabilities\URLAssociations)
    p = kClasses + LIFE_PROGID_MAGNET;
    RegSetStr(H, p, nullptr, L"URL:Magnet link"); RegSetStr(H, p, L"URL Protocol", L""); RegSetStr(H, p, L"AppUserModelID", LIFE_AUMID);
    RegSetStr(H, p + L"\\DefaultIcon", nullptr, icon); RegSetStr(H, p + L"\\shell\\open\\command", nullptr, cmd);
    // .torrent extension
    p = kClasses + L".torrent";
    RegSetStr(H, p, nullptr, LIFE_PROGID_TORRENT); RegSetStr(H, p, L"Content Type", L"application/x-bittorrent");
    RegSetNone(H, p + L"\\OpenWithProgids", LIFE_PROGID_TORRENT);
    // magnet: URL protocol. Wipe first: another client's leftover shell\open\ddeexec would hijack our command.
    p = kClasses + L"magnet";
    RegDelTree(H, p);
    RegSetStr(H, p, nullptr, L"URL:Magnet link"); RegSetStr(H, p, L"URL Protocol", L"");
    RegSetStr(H, p + L"\\DefaultIcon", nullptr, icon); RegSetStr(H, p + L"\\shell\\open\\command", nullptr, cmd);
    // Open-with entry
    p = kClasses + L"Applications\\" LIFE_EXE_NAME;
    RegSetStr(H, p, L"FriendlyAppName", LIFE_APP_NAME); RegSetStr(H, p + L"\\DefaultIcon", nullptr, icon);
    RegSetStr(H, p + L"\\shell\\open\\command", nullptr, cmd); RegSetNone(H, p + L"\\SupportedTypes", L".torrent");
    // Default Apps (Settings) registration
    p = LIFE_CAPS_KEY;
    RegSetStr(H, p, L"ApplicationName", LIFE_APP_NAME);
    RegSetStr(H, p, L"ApplicationDescription", L"BITTI - a fast, private BitTorrent client");
    RegSetStr(H, p, L"ApplicationIcon", icon);
    RegSetStr(H, p + L"\\FileAssociations", L".torrent", LIFE_PROGID_TORRENT);
    RegSetStr(H, p + L"\\URLAssociations", L"magnet", LIFE_PROGID_MAGNET);
    RegSetStr(H, L"Software\\RegisteredApplications", LIFE_APP_NAME, LIFE_CAPS_KEY);
    // Explorer right-click verbs (per-user): create a torrent from any file/folder, and get a file's SHA-256
    RegSetStr(H, kClasses + L"*\\shell\\BITTI.hash", nullptr, L"Get SHA-256 hash (BITTI)"); RegSetStr(H, kClasses + L"*\\shell\\BITTI.hash", L"Icon", icon);
    RegSetStr(H, kClasses + L"*\\shell\\BITTI.hash\\command", nullptr, L"\"" + exe + L"\" --hash \"%1\"");
    for (const wchar_t* cls : { L"*", L"Directory" }) {
        std::wstring k = kClasses + cls + L"\\shell\\BITTI.create";
        RegSetStr(H, k, nullptr, L"Create torrent with BITTI"); RegSetStr(H, k, L"Icon", icon); RegSetStr(H, k + L"\\command", nullptr, L"\"" + exe + L"\" --create \"%1\"");
    }
    // Explorer right-click on a .torrent: verify its data / inspect it without adding it to the list
    for (auto verb : { std::make_pair(L"BITTI.verify", std::make_pair(L"Verify data with BITTI", L"--verify")), std::make_pair(L"BITTI.inspect", std::make_pair(L"Inspect torrent with BITTI", L"--inspect")) }) {
        std::wstring k = kClasses + L"SystemFileAssociations\\.torrent\\shell\\" + verb.first;
        RegSetStr(H, k, nullptr, verb.second.first); RegSetStr(H, k, L"Icon", icon); RegSetStr(H, k + L"\\command", nullptr, L"\"" + exe + L"\" " + verb.second.second + L" \"%1\"");
    }
    // legacy name of this app (builds shipped as "Tessera")
    RegDelTree(H, kClasses + L"Tessera.torrent");
    RegDelValue(H, kClasses + L".torrent\\OpenWithProgids", L"Tessera.torrent");
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

void UnregisterFileTypes(const std::wstring& exe) {
    HKEY H = HKEY_CURRENT_USER;
    for (const wchar_t* k : { L"*\\shell\\BITTI.hash", L"*\\shell\\BITTI.create", L"Directory\\shell\\BITTI.create", L"SystemFileAssociations\\.torrent\\shell\\BITTI.verify", L"SystemFileAssociations\\.torrent\\shell\\BITTI.inspect" })
        if (RefersTo(RegGetStr(H, kClasses + k + L"\\command", nullptr), exe)) RegDelTree(H, kClasses + k);
    const wchar_t* progids[] = { LIFE_PROGID_TORRENT, LIFE_PROGID_MAGNET, L"Applications\\" LIFE_EXE_NAME };
    for (auto pid : progids) if (RefersTo(CommandOf(pid), exe)) RegDelTree(H, kClasses + pid);
    if (!RegKeyExists(H, kClasses + LIFE_PROGID_TORRENT)) {
        if (RegGetStr(H, kClasses + L".torrent", nullptr) == LIFE_PROGID_TORRENT) RegDelValue(H, kClasses + L".torrent", nullptr);
        RegDelValue(H, kClasses + L".torrent\\OpenWithProgids", LIFE_PROGID_TORRENT);
    }
    if (RefersTo(CommandOf(L"magnet"), exe)) RegDelTree(H, kClasses + L"magnet");
    if (RefersTo(RegGetStr(H, LIFE_CAPS_KEY, L"ApplicationIcon"), exe)) {
        RegDelTree(H, LIFE_CAPS_KEY);
        RegDelValue(H, L"Software\\RegisteredApplications", LIFE_APP_NAME);
        RegDeleteKeyW(H, L"Software\\BITTI"); // only succeeds if it has no subkeys left
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

bool FileTypesRegistered(const std::wstring& exe) {
    return RegGetStr(HKEY_CURRENT_USER, kClasses + L".torrent", nullptr) == LIFE_PROGID_TORRENT && RefersTo(CommandOf(LIFE_PROGID_TORRENT), exe);
}

// ---------------------------------------------------------------- firewall
static std::wstring SysDir() { wchar_t b[MAX_PATH]; UINT n = GetSystemDirectoryW(b, MAX_PATH); return n ? std::wstring(b, n) : L"C:\\Windows\\System32"; }

// Runs file+params elevated (one UAC prompt), hidden, waits. Returns process exit code, or -1 on
// decline/failure to start.
static long RunElevated(const std::wstring& file, const std::wstring& params, HWND owner, DWORD timeoutMs) {
    SHELLEXECUTEINFOW se = {}; se.cbSize = sizeof se;
    se.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    se.hwnd = owner; se.lpVerb = L"runas"; se.lpFile = file.c_str(); se.lpParameters = params.c_str();
    std::wstring sd = SysDir(); se.lpDirectory = sd.c_str(); se.nShow = SW_HIDE;
    if (!ShellExecuteExW(&se) || !se.hProcess) return -1;  // ERROR_CANCELLED when the user says No
    long code = -1;
    if (WaitForSingleObject(se.hProcess, timeoutMs) == WAIT_OBJECT_0) { DWORD c = 1; GetExitCodeProcess(se.hProcess, &c); code = (long)c; }
    CloseHandle(se.hProcess); return code;
}

bool AddFirewallRule(const std::wstring& exe, HWND owner) {
    // One elevated PowerShell = one prompt: drop any old rule of this name (the path may have changed), then add ours; netsh inside the same prompt if the cmdlets are missing.
    std::wstring q; for (wchar_t c : exe) { q += c; if (c == L'\'') q += c; } // single quotes are doubled inside a PowerShell literal
    std::wstring cmd = L"-NoLogo -NoProfile -NonInteractive -WindowStyle Hidden -Command \"$n='" LIFE_FIREWALL_RULE L"'; $p='" + q + L"'; try { Remove-NetFirewallRule -DisplayName $n -ErrorAction SilentlyContinue; "
        L"New-NetFirewallRule -DisplayName $n -Description 'BITTI incoming peer connections' -Direction Inbound -Action Allow -Program $p -Profile Private,Public -ErrorAction Stop | Out-Null; exit 0 } "
        L"catch { netsh advfirewall firewall add rule name=$n dir=in action=allow program=$p enable=yes profile=private,public protocol=any | Out-Null; exit $LASTEXITCODE }\"";
    return RunElevated(SysDir() + L"\\WindowsPowerShell\\v1.0\\powershell.exe", cmd, owner, 60000) == 0;
}

bool FirewallRuleExists() {
    std::wstring app = SysDir() + L"\\netsh.exe";
    std::wstring cl = L"\"" + app + L"\" advfirewall firewall show rule name=\"" LIFE_FIREWALL_RULE L"\"";
    std::vector<wchar_t> buf(cl.begin(), cl.end()); buf.push_back(0);
    STARTUPINFOW si = {}; si.cb = sizeof si; si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = {};
    std::wstring sd = SysDir();
    if (!CreateProcessW(app.c_str(), buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, sd.c_str(), &si, &pi)) return false;
    DWORD code = 1;
    if (WaitForSingleObject(pi.hProcess, 15000) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
    else TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return code == 0; // netsh: 0 = rule found, 1 = "No rules match the specified criteria."
}

bool RemoveFirewallRule(HWND owner) {
    if (!FirewallRuleExists()) return true;
    return RunElevated(SysDir() + L"\\netsh.exe", L"advfirewall firewall delete rule name=\"" LIFE_FIREWALL_RULE L"\"", owner, 60000) == 0;
}

} // namespace lifex

using namespace lifex;

// ================================================================ public API
std::wstring Life_ExePath() {
    std::vector<wchar_t> b(MAX_PATH);
    for (;;) { DWORD n = GetModuleFileNameW(nullptr, b.data(), (DWORD)b.size()); if (n < b.size() - 1) return std::wstring(b.data(), n); b.resize(b.size() * 2); if (b.size() > 32768) return L""; }
}

void Life_SetAppUserModelId() {
    typedef HRESULT (WINAPI *SetId)(PCWSTR);
    HMODULE s = LoadLibraryExW(L"shell32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!s) return;
    if (auto f = (SetId)(void*)GetProcAddress(s, "SetCurrentProcessExplicitAppUserModelID")) f(LIFE_AUMID);
    // keep shell32 loaded (the app links it anyway)
}

bool Life_IsAutostartLaunch(const wchar_t* cmdline) {
    if (!cmdline) return false;
    int n = 0; LPWSTR* av = CommandLineToArgvW(cmdline, &n); if (!av) return false;
    bool r = false; for (int i = 1; i < n; i++) if (_wcsicmp(av[i], LIFE_AUTOSTART_ARG) == 0) r = true;
    LocalFree(av); return r;
}

UINT Life_QuitForUpdateMsg() { static UINT m = RegisterWindowMessageW(LIFE_QUIT_MSG_NAME); return m; }

void Life_RegisterAutostart(bool on) { SetAutostart(Life_ExePath(), on); }
bool Life_AutostartEnabled() { return AutostartPointsTo(Life_ExePath()); }
void Life_RepairAutostart() {
    // migrate the pre-rename "Tessera" Run entry, keeping the user's choice
    std::wstring old = RegGetStr(HKEY_CURRENT_USER, LIFE_RUN_KEY, L"Tessera");
    if (!old.empty()) { RegDelValue(HKEY_CURRENT_USER, LIFE_RUN_KEY, L"Tessera"); if (RunValue().empty()) SetAutostart(Life_ExePath(), true); }
    std::wstring v = RunValue(); if (v.empty()) return;
    std::wstring target = ExeOfCommand(v);
    if (!FileExists(target)) SetAutostart(Life_ExePath(), true);
}

void Life_RegisterFileTypes() { RegisterFileTypes(Life_ExePath()); }
void Life_UnregisterFileTypes() { UnregisterFileTypes(Life_ExePath()); }
bool Life_FileTypesRegistered() { return FileTypesRegistered(Life_ExePath()); }
void Life_OpenDefaultAppsSettings() {
    if ((INT_PTR)ShellExecuteW(nullptr, L"open", L"ms-settings:defaultapps?registeredAppUser=" LIFE_APP_NAME, nullptr, nullptr, SW_SHOWNORMAL) <= 32)
        ShellExecuteW(nullptr, L"open", L"ms-settings:defaultapps", nullptr, nullptr, SW_SHOWNORMAL);
}

static std::wstring NormPath(const std::wstring& p) {
    wchar_t full[MAX_PATH * 4]; DWORD n = GetFullPathNameW(p.c_str(), MAX_PATH * 4, full, nullptr);
    std::wstring r = (n && n < MAX_PATH * 4) ? std::wstring(full, n) : p;
    wchar_t lng[MAX_PATH * 4]; n = GetLongPathNameW(r.c_str(), lng, MAX_PATH * 4);
    if (n && n < MAX_PATH * 4) r.assign(lng, n);
    while (r.size() > 3 && (r.back() == L'\\' || r.back() == L'/')) r.pop_back();
    return Lower(r);
}

bool Life_IsInstalled(std::wstring* installDir) {
    std::wstring d = RegGetStr(HKEY_CURRENT_USER, LIFE_UNINSTALL_KEY, L"InstallLocation");
    while (!d.empty() && (d.back() == L'\\' || d.back() == L'"')) d.pop_back();
    if (!d.empty() && d[0] == L'"') d.erase(0, 1);
    if (d.empty() || !FileExists(d + L"\\" LIFE_EXE_NAME)) return false;
    if (installDir) *installDir = d;
    return true;
}
bool Life_RunningAsPortable() {
    std::wstring d; if (!Life_IsInstalled(&d)) return true;
    return NormPath(d + L"\\" LIFE_EXE_NAME) != NormPath(Life_ExePath());
}

std::wstring Life_DataDir() { std::wstring r = KnownFolder(FOLDERID_RoamingAppData); return r.empty() ? r : r + L"\\" LIFE_APP_NAME; }

static bool CopyTree(const std::wstring& src, const std::wstring& dst) {
    CreateDirectoryW(dst.c_str(), nullptr);
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((src + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return true;
    bool ok = true;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        std::wstring s = src + L"\\" + fd.cFileName, d = dst + L"\\" + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue; // never follow junctions
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ok = CopyTree(s, d) && ok;
        else if (!CopyFileW(s.c_str(), d.c_str(), TRUE) && GetLastError() != ERROR_FILE_EXISTS) ok = false;
    } while (FindNextFileW(h, &fd));
    FindClose(h); return ok;
}

bool Life_MigrateDataDir() {
    std::wstring root = KnownFolder(FOLDERID_RoamingAppData); if (root.empty()) return false;
    std::wstring oldD = root + L"\\Tessera", newD = root + L"\\" LIFE_APP_NAME;
    if (!DirExists(oldD)) return false;
    if (DirExists(newD)) {
        if (FileExists(newD + L"\\settings.dat")) return false;      // BITTI already has its own data
        RemoveDirectoryW((newD + L"\\torrents").c_str());              // drop an empty skeleton, if that's all it is
        RemoveDirectoryW(newD.c_str());
    }
    if (!DirExists(newD) && MoveFileExW(oldD.c_str(), newD.c_str(), 0)) return true; // same volume: atomic rename
    return CopyTree(oldD, newD); // Tessera still running / files locked: copy, leave the original untouched
}

bool Life_AddFirewallRule() { return AddFirewallRule(Life_ExePath(), nullptr); }
bool Life_FirewallRuleExists() { return FirewallRuleExists(); }

#ifndef LIFE_NO_ENGINE
// ================================================================ autostart session policy
static bool IsComplete(const TorrentSnap& t) { return t.hasMeta && t.progress >= 0.99999; }

int Life_PendingDownloads(const std::vector<TorrentSnap>& list) {
    int n = 0;
    for (const auto& t : list) {
        switch (t.state) {
        case TS_PAUSED: case TS_ERROR: case TS_SEEDING: case TS_DONE: break;   // user-paused / broken / finished
        case TS_DOWNLOADING: case TS_METADATA: n++; break;
        default: if (!IsComplete(t)) n++; break;                                // queued / checking an unfinished torrent
        }
    }
    return n;
}
int Life_AutostartDecision(const std::vector<TorrentSnap>& list) { return Life_PendingDownloads(list) > 0 ? 1 : 0; }

static struct { bool autostart = false, shown = false, started = false, ballooned = false, quitSent = false; ULONGLONG quitAt = 0; } S;

void Life_SessionBegin(const wchar_t* cmdline) { S = {}; S.autostart = Life_IsAutostartLaunch(cmdline); }
void Life_SessionNoteWindowShown() { S.shown = true; }
bool Life_SessionIsHiddenAutostart() { return S.autostart && !S.shown; }

LifeTick Life_SessionTick(const std::vector<TorrentSnap>& list) {
    LifeTick r = { LIFE_TICK_NONE, 0 };
    if (!S.autostart || S.shown || S.quitSent) return r;
    ULONGLONG now = GetTickCount64();
    r.pending = Life_PendingDownloads(list);
    if (r.pending > 0) {
        S.quitAt = 0;
        if (!S.ballooned) { S.ballooned = true; r.action = LIFE_TICK_BALLOON; }
    } else {
        // nothing to do: 4 s grace at boot; 8 s after the last download finished so its
        // "Download complete" notification is not torn down with the tray icon
        if (!S.quitAt) S.quitAt = now + (S.ballooned ? 8000 : 4000);
        if (now >= S.quitAt) { S.quitSent = true; r.action = LIFE_TICK_QUIT; }
    }
    S.started = true;
    return r;
}
#endif
