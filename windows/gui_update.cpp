// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// gui_update.cpp - in-app update: look once a day (or on request), download on click, check SHA-256, hand over to the silent installer
#include "gui.h"
#include "gui_lifecycle.h"
#include <ctime>
static const UINT WM_UPDATE_DONE = WM_APP + 15;
struct UpdJob { bool manual = false, get = false, ok = false; UpdateInfo u; std::wstring text, file; };
static bool g_updBusy = false; static UpdateInfo g_upd;

// the Microsoft Store copy is updated by the Store; replacing it from here would break the package
static bool FromStore() { static const bool r = [] { typedef LONG (WINAPI* F)(UINT32*, PWSTR); F f = (F)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetCurrentPackageFullName"); UINT32 n = 0; return f && f(&n, nullptr) == ERROR_INSUFFICIENT_BUFFER; }(); return r; }

static DWORD WINAPI UpdWorker(LPVOID a) {
    UpdJob* j = (UpdJob*)a;
    if (!j->get) j->ok = eng::UpdateLookup(APP_UPDATE_A, "windows", j->u, j->text);
    else {
        std::string body;
        if (j->u.url.compare(0, strlen(APP_RELEASES_A), APP_RELEASES_A) != 0) j->text = L"The update points outside the BITTI release page. Nothing was installed";
        else if (eng::UpdateDownload(j->u, body, j->text)) {
            wchar_t tmp[MAX_PATH]; GetTempPathW(MAX_PATH, tmp); j->file = std::wstring(tmp) + L"BITTI-Setup-" + std::to_wstring(GetTickCount64()) + L".exe";
            HANDLE h = CreateFileW(j->file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr); DWORD wr = 0;
            if (h != INVALID_HANDLE_VALUE) { j->ok = WriteFile(h, body.data(), (DWORD)body.size(), &wr, nullptr) && wr == body.size(); CloseHandle(h); }
            if (!j->ok) j->text = L"Could not save the update to the temporary folder";
        }
    }
    if (!PostMessageW(g_hwnd, WM_UPDATE_DONE, 0, (LPARAM)j)) delete j;
    return 0;
}
static void UpdStart(UpdJob* j) { HANDLE h = CreateThread(nullptr, 0, UpdWorker, j, 0, nullptr); if (h) { CloseHandle(h); g_updBusy = true; } else delete j; }
static void UpdInstall() {
    if (g_updBusy || !g_upd.available) return;
    if (Life_RunningAsPortable()) { ShellExecuteW(nullptr, L"open", FromUtf8(APP_RELEASES_A "latest").c_str(), nullptr, nullptr, SW_SHOWNORMAL); return; }
    UpdJob* j = new UpdJob; j->get = true; j->u = g_upd; UpdStart(j); ShowToast(L"Downloading BITTI " + FromUtf8(g_upd.version) + L"\x2026", L"", nullptr, 120000);
}
void UpdateCheckNow() { if (g_updBusy) return; if (FromStore()) { ShowToast(L"The Microsoft Store keeps this copy up to date"); return; } UpdJob* j = new UpdJob; j->manual = true; UpdStart(j); ShowToast(L"Looking for an update\x2026", L"", nullptr, 30000); }
void UpdateDaily() { // called on every refresh; the network is touched at most once in 24 hours
    static unsigned long long born = GetTickCount64(), last = 0; unsigned long long now = GetTickCount64();
    if (now - born < 45000 || (last && now - last < 3600000) || g_updBusy || FromStore()) return;
    last = now; Settings s = eng::GetSettings(); if (!s.XBool("auto_update", true) || s.XBool("offline", false)) return;
    int day = (int)(time(nullptr) / 86400); if (s.XInt("update_day", 0) == day) return;
    s.XSet("update_day", day); eng::SetSettings(s); UpdStart(new UpdJob);
}
bool UpdateMessage(UINT m, LPARAM l) {
    if (m != WM_UPDATE_DONE) return false;
    UpdJob* j = (UpdJob*)l; g_updBusy = false; if (!j) return true;
    if (j->get) {
        if (j->ok) { // the installer closes BITTI, replaces it and starts it again; downloads continue where they were
            HINSTANCE r = ShellExecuteW(nullptr, L"open", j->file.c_str(), L"/S /launch", nullptr, SW_SHOWNORMAL);
            if ((INT_PTR)r <= 32) ShowToast(L"Windows did not start the update", L"", nullptr, 8000);
        } else ShowToast(j->text + L".", L"", nullptr, 9000);
    } else if (j->ok && j->u.available) { g_upd = j->u; ShowToast(L"BITTI " + FromUtf8(j->u.version) + L" is ready", L"Update now", [] { UpdInstall(); }, 30000); }
    else if (j->manual) ShowToast(j->ok ? L"You have the latest version" : L"Could not check for updates. " + j->text + L".", L"", nullptr, 6000);
    delete j; return true;
}
