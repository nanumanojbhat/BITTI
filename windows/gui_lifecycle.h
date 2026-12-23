// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// gui_lifecycle.h - BITTI app lifecycle: identity, autostart, shell registration, install detection,
// data-dir migration, quit-for-update, firewall rule. Self-contained (Win32 + engine.h types only).
//
// The SAME file is compiled into BITTI-Setup.exe with LIFE_NO_ENGINE defined, so the installer and
// the app always write/remove exactly the same registry keys. Keep it that way: change keys here only.
#pragma once
#ifndef UNICODE
#define UNICODE
#endif
#include <windows.h>
#include <string>
#include <vector>
#ifndef LIFE_NO_ENGINE
#include "engine.h"   // TorrentSnap / TState
#endif

// ---------------------------------------------------------------- identity (shared with the installer)
#define LIFE_APP_NAME        L"BITTI"
#define LIFE_PUBLISHER       L"Manoj Bhat"
#define LIFE_AUMID           L"ManojBhat.BITTI"         // also stamped on the Start-menu shortcut
#define LIFE_WINDOW_CLASS    L"BITTIMain"                    // main window class the app MUST register
#define LIFE_MUTEX_NAME      L"Local\\BITTI_singleton_v1"    // single-instance mutex the app MUST create
#define LIFE_QUIT_MSG_NAME   L"BITTI_QuitForUpdate"          // RegisterWindowMessageW name (see below)
#define LIFE_QUIT_MAGIC      0x42495454u                     // 'BITT' in wParam of the quit message
#define LIFE_EXE_NAME        L"BITTI.exe"
#define LIFE_UNINSTALLER     L"Uninstall BITTI.exe"
#define LIFE_AUTOSTART_ARG   L"--autostart"
#define LIFE_UNINSTALL_KEY   L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\BITTI"
#define LIFE_RUN_KEY         L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define LIFE_RUN_VALUE       L"BITTI"
#define LIFE_PROGID_TORRENT  L"BITTI.torrent"
#define LIFE_PROGID_MAGNET   L"BITTI.magnet"
#define LIFE_CAPS_KEY        L"Software\\BITTI\\Capabilities"
#define LIFE_FIREWALL_RULE   L"BITTI"

// ---------------------------------------------------------------- process identity
// Call FIRST in wWinMain (before any window is created). Resolved dynamically from shell32.
void Life_SetAppUserModelId();
// Full path of the running exe.
std::wstring Life_ExePath();
// True if the command line contains --autostart (as a separate argument).
bool Life_IsAutostartLaunch(const wchar_t* cmdline);

// ---------------------------------------------------------------- quit-for-update
// RegisterWindowMessageW(L"BITTI_QuitForUpdate"). The installer/uninstaller POSTs this to the window of
// class "BITTIMain" with wParam = LIFE_QUIT_MAGIC, lParam = 0. On receipt the app must quit for real
// (save state, stop the engine, remove tray icon) - NOT minimise to tray. It waits up to 10 s, then
// terminates the process. Returns 0 only if registration failed (never in practice).
UINT Life_QuitForUpdateMsg();

// ---------------------------------------------------------------- autostart (HKCU\...\Run "BITTI")
// on: writes  "\"<this exe>\" --autostart" ; off: removes the value (only if it points at this exe,
// or if its target file no longer exists).
void Life_RegisterAutostart(bool on);
// True if the Run value exists AND points at this exe.
bool Life_AutostartEnabled();
// If a Run value "BITTI" exists but its exe no longer exists (user moved/deleted the old copy),
// re-point it at this exe. Call once at startup. Never creates the value from nothing.
void Life_RepairAutostart();

// ---------------------------------------------------------------- .torrent / magnet registration
// Writes HKCU\Software\Classes (BITTI.torrent, BITTI.magnet, .torrent, magnet, Applications\BITTI.exe),
// Software\BITTI\Capabilities + RegisteredApplications, removes legacy "Tessera.torrent", then
// SHChangeNotify(SHCNE_ASSOCCHANGED). Uses the CURRENT exe path.
void Life_RegisterFileTypes();
// Removes every key/value above that points at the current exe (leaves other apps' entries alone).
void Life_UnregisterFileTypes();
// True if HKCU .torrent -> BITTI.torrent and that ProgID's command points at this exe.
// (Windows' UserChoice can still override this; see Life_OpenDefaultAppsSettings.)
bool Life_FileTypesRegistered();
// Opens Settings > Default apps on BITTI's page (Win11), falling back to the generic page.
void Life_OpenDefaultAppsSettings();

// ---------------------------------------------------------------- install detection
// Reads HKCU\...\Uninstall\BITTI\InstallLocation; true if it exists and contains BITTI.exe.
bool Life_IsInstalled(std::wstring* installDir);
// True if this exe is NOT the installed copy (no install, or running from elsewhere).
bool Life_RunningAsPortable();

// ---------------------------------------------------------------- data directory
// %APPDATA%\BITTI (Roaming). Does not create it.
std::wstring Life_DataDir();
// If %APPDATA%\Tessera exists and %APPDATA%\BITTI does not (or holds no settings.dat), moves the
// former to the latter (rename; falls back to a recursive copy if Tessera is running / files locked).
// Returns true if a migration happened. Call BEFORE MakeDirs(g_appDir) / eng::Start.
bool Life_MigrateDataDir();

// ---------------------------------------------------------------- firewall (the only admin step)
// One UAC prompt: elevated hidden cmd runs "netsh advfirewall firewall delete rule name=BITTI" then
// "add rule ... program=<exe> dir=in action=allow profile=private,public". Blocks until done
// (call from a worker thread if the UI must stay live). false = user declined UAC or netsh failed.
bool Life_AddFirewallRule();
// Non-elevated check: netsh "show rule name=BITTI" exit code 0.
bool Life_FirewallRuleExists();

// ---------------------------------------------------------------- exe-parameterised variants
// (used by the installer, which registers a path that is not its own)
namespace lifex {
    bool RefersTo(const std::wstring& value, const std::wstring& exe);    // case-insensitive containment
    std::wstring RunValue();                                             // current Run value or ""
    void SetAutostart(const std::wstring& exe, bool on);
    bool AutostartPointsTo(const std::wstring& exe);
    void RegisterFileTypes(const std::wstring& exe);
    void UnregisterFileTypes(const std::wstring& exe);
    bool FileTypesRegistered(const std::wstring& exe);
    bool AddFirewallRule(const std::wstring& exe, HWND owner);           // elevated, one prompt
    bool RemoveFirewallRule(HWND owner);                                 // elevates only if rule exists
    bool FirewallRuleExists();
    std::wstring RegGetStr(HKEY root, const std::wstring& key, const wchar_t* name);
    bool RegSetStr(HKEY root, const std::wstring& key, const wchar_t* name, const std::wstring& val);
    bool RegSetDword(HKEY root, const std::wstring& key, const wchar_t* name, DWORD val);
    std::wstring KnownFolder(const GUID& id);
    bool FileExists(const std::wstring& p);
    bool DirExists(const std::wstring& p);
}

#ifndef LIFE_NO_ENGINE
// ---------------------------------------------------------------- autostart session policy
// Number of torrents that still need downloading: not TS_PAUSED / TS_ERROR, and either in
// TS_DOWNLOADING / TS_METADATA, or TS_QUEUED / TS_CHECKING / anything else while not complete
// (complete = hasMeta && progress >= 1). Seeding/done torrents never count.
int Life_PendingDownloads(const std::vector<TorrentSnap>& list);
// 0 = nothing unfinished -> exit quietly; 1 = unfinished downloads -> stay in tray and resume.
int Life_AutostartDecision(const std::vector<TorrentSnap>& list);

// Stateful helper that implements the whole boot policy. Call Life_SessionBegin once in wWinMain,
// Life_SessionNoteWindowShown whenever the window becomes visible (A_SHOW, WM_COPYDATA, normal start),
// and Life_SessionTick after every RefreshAll. It only ever acts in an autostart session whose window
// was never shown.
enum { LIFE_TICK_NONE = 0, LIFE_TICK_BALLOON = 1, LIFE_TICK_QUIT = 2 };
struct LifeTick { int action; int pending; };
void Life_SessionBegin(const wchar_t* cmdline);
void Life_SessionNoteWindowShown();
bool Life_SessionIsHiddenAutostart();   // autostart && window never shown
LifeTick Life_SessionTick(const std::vector<TorrentSnap>& list);
#endif
