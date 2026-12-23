// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// gui_main.cpp - BITTI main window: layout, list, details, input, tray, taskbar, shell integration
#include "gui.h"
#include "gui_lifecycle.h"
#include <shobjidl.h>
#include <ole2.h>
#include <dwmapi.h>
#include <windowsx.h>
#include <commctrl.h>

AppState G;
HWND g_hwnd = nullptr; HINSTANCE g_inst = nullptr;
std::vector<PendingAdd> g_addQueue;
static std::wstring g_appDir;
static UINT WM_TASKBARCREATED = 0, WM_TASKBARBTN = 0;
static ITaskbarList3* g_taskbar = nullptr;
static NOTIFYICONDATAW g_nid = {};
static const UINT WM_TRAY = WM_APP + 1;
static const UINT_PTR T_REFRESH = 1, T_ANIM = 2, T_TIP = 3, T_NCLEAVE = 4;
static bool g_animOn = false;
static bool g_startMax = false;
static bool g_thumbAdded = false, g_thumbAlt = false; static HICON g_thumbIcons[3] = {};
static const UINT THUMB_PAUSE = 0xE101, THUMB_RESUME = 0xE102, THUMB_ALT = 0xE103;

// layout constants (DIP)
static const float TITLE = 46, SIDEBAR = 224, TOOL = 58, HEAD = 32, ROW = 78, STATUS = 30, TABS = 42;

float Dip(float px) { return px / D::scale; }
float Px(float dip) { return dip * D::scale; }
void Invalidate() { if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE); }
static void StartAnim() { if (!g_animOn) { g_animOn = true; SetTimer(g_hwnd, T_ANIM, 16, nullptr); } }
static void AddHit(const RectF& r, int kind, int a = 0, int b = 0, const std::wstring& tip = L"") { G.hits.push_back({r, kind, a, b, tip}); }
static bool IsHot(int kind, int a, int b = INT32_MIN) {
    if (G.hot < 0 || G.hot >= (int)G.hits.size()) return false;
    const Hit& h = G.hits[G.hot]; return h.kind == kind && h.a == a && (b == INT32_MIN || h.b == b);
}
static int HitAt(float x, float y) {
    bool modal = ModalActive();
    for (int i = (int)G.hits.size() - 1; i >= 0; i--) {
        if (modal && (size_t)i < G.modalHitStart) break;
        if (G.hits[i].r.in(x, y)) return i;
    }
    return -1;
}

// ================================================================ helpers
static const TorrentSnap* FindSnap(int id) { for (auto& t : G.list) if (t.id == id) return &t; return nullptr; }
std::vector<int> SelectedIds() { std::vector<int> v; for (int id : G.sel) if (FindSnap(id)) v.push_back(id); return v; }
static bool IsRemoving(int id) { for (auto& r : G.removing) if (r.id == id) return true; return false; }
bool IsMagnetText(const std::wstring& s) { return s.size() > 20 && _wcsnicmp(s.c_str(), L"magnet:?", 8) == 0 && s.find(L"btih:") != std::wstring::npos; }

static void ClipboardSet(const std::wstring& s);
void ClipboardSetText(const std::wstring& s) { ClipboardSet(s); }
static void ClipboardSet(const std::wstring& s) {
    if (!OpenClipboard(g_hwnd)) return; EmptyClipboard();
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * sizeof(wchar_t));
    if (g) { memcpy(GlobalLock(g), s.c_str(), (s.size() + 1) * sizeof(wchar_t)); GlobalUnlock(g); SetClipboardData(CF_UNICODETEXT, g); }
    CloseClipboard();
}
static std::wstring ClipboardGet() {
    std::wstring s; if (!OpenClipboard(g_hwnd)) return s;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) { if (auto p = (const wchar_t*)GlobalLock(h)) { s = p; GlobalUnlock(h); } }
    CloseClipboard(); return s;
}
static std::wstring MagnetName(const std::wstring& m) {
    size_t p = m.find(L"dn="); if (p != std::wstring::npos) { size_t e = m.find(L'&', p); return FromUtf8(UrlDecode(ToUtf8(m.substr(p + 3, e == std::wstring::npos ? std::wstring::npos : e - p - 3)))); }
    size_t h = m.find(L"btih:"); if (h != std::wstring::npos) return m.substr(h + 5, 40);
    return L"magnet link";
}
static std::wstring MagnetHash(const std::wstring& m) {
    size_t h = m.find(L"btih:"); if (h == std::wstring::npos) return L"";
    std::wstring x = m.substr(h + 5); size_t e = x.find(L'&'); if (e != std::wstring::npos) x = x.substr(0, e);
    if (x.size() == 32) { bytes b; if (FromBase32(ToUtf8(x), b) && b.size() == 20) return FromUtf8(ToHex(b)); }
    for (auto& c : x) c = towlower(c); return x;
}

void ShowToast(const std::wstring& text, const std::wstring& action, std::function<void()> fn, int ms) {
    G.toast.text = text; G.toast.action = action; G.toast.fn = fn; G.toast.action2.clear(); G.toast.fn2 = nullptr; G.toast.until = GetTickCount64() + ms; Invalidate();
}

void ShowToast2(const std::wstring& text, const std::wstring& action, std::function<void()> fn, const std::wstring& action2, std::function<void()> fn2, int ms) {
    ShowToast(text, action, fn, ms); G.toast.action2 = action2; G.toast.fn2 = fn2;
}

std::wstring PickFolder(const std::wstring& start) {
    std::wstring out; IFileOpenDialog* d = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) {
        DWORD o; d->GetOptions(&o); d->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        IShellItem* si = nullptr; if (!start.empty() && SUCCEEDED(SHCreateItemFromParsingName(start.c_str(), nullptr, IID_PPV_ARGS(&si)))) { d->SetFolder(si); si->Release(); }
        if (SUCCEEDED(d->Show(g_hwnd))) { IShellItem* r = nullptr; if (SUCCEEDED(d->GetResult(&r))) { PWSTR p = nullptr; if (SUCCEEDED(r->GetDisplayName(SIGDN_FILESYSPATH, &p))) { out = p; CoTaskMemFree(p); } r->Release(); } }
        d->Release();
    }
    return out;
}

std::wstring StateText(const TorrentSnap& t, UINT32* color) {
    UINT32 c = C::text2; std::wstring s; wchar_t b[64];
    if (t.moving) { swprintf(b, 64, L"Moving data %.0f%%", t.moveProgress * 100); if (color) *color = C::check; return b; }
    switch (t.state) {
    case TS_PAUSED: if (t.hasMeta && t.progress >= 1) { s = L"Seeding paused"; c = C::paused; } else if (eng::DataLimitReached() && !t.moving) { s = L"Data limit reached"; c = C::warn; } else { s = L"Paused"; c = C::paused; } break;
    case TS_QUEUED: if (t.waitingOnOther) { s = L"Waiting for \x201C" + t.startAfterName.substr(0, 28) + L"\x201D"; } else if (eng::DataLimitReached()) s = L"Data limit reached"; else { swprintf(b, 64, L"Queued \x00B7 #%d", t.queuePos + 1); s = b; } c = C::warn; break;
    case TS_CHECKING: swprintf(b, 64, L"Checking %.0f%%", t.checkProgress * 100); s = b; c = C::check; break;
    case TS_METADATA: s = t.peers + t.seeds ? L"Fetching metadata" : L"Finding peers\x2026"; c = C::accent; break;
    case TS_DOWNLOADING: if (t.dlRate > 0) s = L"Downloading"; else if (t.peers + t.seeds == 0) s = t.knownPeers > 0 ? L"Connecting to peers" : L"Searching for peers"; else s = L"Stalled"; c = t.dlRate > 0 ? C::accent : C::warn; if (t.forceStart) s += L" \x00B7 forced"; break;
    case TS_SEEDING: s = L"Seeding"; c = C::seed; break;
    case TS_ERROR: s = L"Error"; c = C::err; break;
    case TS_DONE: s = L"Completed"; c = C::seed; break;
    }
    if (color) *color = c; return s;
}
static wchar_t StateGlyph(const TorrentSnap& t) {
    switch (t.state) {
    case TS_PAUSED: return t.hasMeta && t.progress >= 1 ? IC::Check : IC::Pause;
    case TS_QUEUED: return IC::Clock; case TS_CHECKING: return IC::Refresh; case TS_METADATA: return IC::Magnet;
    case TS_DOWNLOADING: return IC::Down; case TS_SEEDING: return IC::Up; case TS_ERROR: return IC::Warning; case TS_DONE: return IC::Check;
    }
    return IC::Down;
}

// ================================================================ filtering & sorting
static const wchar_t* FilterNames[] = { L"All torrents", L"Downloading", L"Seeding", L"Completed", L"Paused", L"Errored" };
static const wchar_t FilterIcons[] = { IC::Library, IC::Down, IC::Up, IC::Done, IC::Pause, IC::Warning };
static bool MatchFilter(const TorrentSnap& t, int f) {
    switch (f) {
    case 1: return t.state == TS_DOWNLOADING || t.state == TS_METADATA || t.state == TS_QUEUED || t.state == TS_CHECKING;
    case 2: return t.state == TS_SEEDING;
    case 3: return t.hasMeta && t.progress >= 1;
    case 4: return t.state == TS_PAUSED || t.state == TS_DONE;
    case 5: return t.state == TS_ERROR;
    }
    return true;
}
// torrent-list column ids (also the sort keys; 0..7 match the original fixed layout so saved sort orders still apply)
enum { CID_NAME = 0, CID_SIZE, CID_STATUS, CID_DOWN, CID_UP, CID_ETA, CID_PEERS, CID_RATIO, CID_ADDED, CID_CATEGORY, CID_UPLOADED, CID_SWARM, CID_AVAIL, CID_COUNT };
static const uint32_t DEFAULT_COLS = 0x7D; // size and ratio are already in the row text
static void RebuildView() {
    G.view.clear();
    std::wstring q = G.search; for (auto& c : q) c = towlower(c);
    // a search looks through every torrent, whatever filter or category is selected
    for (int i = 0; i < (int)G.list.size(); i++) {
        const TorrentSnap& t = G.list[i];
        if (IsRemoving(t.id)) continue;
        if (q.empty()) {
            if (!MatchFilter(t, G.filter)) continue;
            if (!G.category.empty() && t.category != G.category) continue;
        } else {
            std::wstring n = t.name; for (auto& c : n) c = towlower(c);
            std::wstring cat = t.category; for (auto& c : cat) c = towlower(c);
            if (n.find(q) == std::wstring::npos && t.hashHex.find(q) == std::wstring::npos && cat.find(q) == std::wstring::npos) continue;
        }
        G.view.push_back(i);
    }
    auto& L = G.list; int col = G.sortCol; bool desc = G.sortDesc;
    std::stable_sort(G.view.begin(), G.view.end(), [&](int a, int b) {
        const TorrentSnap &x = L[a], &y = L[b]; int c = 0;
        switch (col) {
        case 0: c = _wcsicmp(x.name.c_str(), y.name.c_str()); break;
        case 1: c = x.wantedSize < y.wantedSize ? -1 : x.wantedSize > y.wantedSize; break;
        case 2: c = (int)x.state - (int)y.state; break;
        case 3: c = x.dlRate < y.dlRate ? -1 : x.dlRate > y.dlRate; break;
        case 4: c = x.ulRate < y.ulRate ? -1 : x.ulRate > y.ulRate; break;
        case 5: { int64_t ea = x.eta < 0 ? INT64_MAX : x.eta, eb = y.eta < 0 ? INT64_MAX : y.eta; c = ea < eb ? -1 : ea > eb; } break;
        case 6: c = (x.peers + x.seeds) - (y.peers + y.seeds); break;
        case 7: c = x.ratio < y.ratio ? -1 : x.ratio > y.ratio; break;
        case CID_ADDED: c = x.addedTime < y.addedTime ? -1 : x.addedTime > y.addedTime; break;
        case CID_CATEGORY: c = _wcsicmp(x.category.c_str(), y.category.c_str()); break;
        case CID_UPLOADED: c = x.uploaded < y.uploaded ? -1 : x.uploaded > y.uploaded; break;
        case CID_SWARM: c = x.swarmSeeds != y.swarmSeeds ? (x.swarmSeeds < y.swarmSeeds ? -1 : 1) : (x.swarmPeers < y.swarmPeers ? -1 : x.swarmPeers > y.swarmPeers); break;
        case CID_AVAIL: c = x.availability < y.availability ? -1 : x.availability > y.availability; break;
        default: c = x.queuePos - y.queuePos; break;
        }
        return desc ? c > 0 : c < 0;
    });
}

// ================================================================ refresh from engine
static void RefreshDetail() {
    int id = G.focus; if (id <= 0 || !FindSnap(id)) { G.detailId = 0; return; }
    if (G.detailId != id) { G.detailScroll = 0; G.detailId = id; }
    if (!G.detailOpen) return;
    switch (G.tab) {
    case 1: eng::GetFiles(id, G.files); break;
    case 2: eng::GetPeers(id, G.peers); break;
    case 3: eng::GetTrackers(id, G.trackers); break;
    case 4: eng::GetPieces(id, G.pieces); break;
    }
}
static void UpdateTaskbarAndPower() {
    int64_t want = 0, done = 0; bool dl = false, anyPausedDl = false;
    for (auto& t : G.list) {
        if (t.state == TS_DOWNLOADING || t.state == TS_METADATA) { dl = true; want += t.wantedSize; done += t.wantedDone; }
        if (t.state == TS_ERROR) anyPausedDl = true;
    }
    if (g_taskbar) {
        if (dl && want > 0) { g_taskbar->SetProgressState(g_hwnd, anyPausedDl ? TBPF_ERROR : TBPF_NORMAL); g_taskbar->SetProgressValue(g_hwnd, (ULONGLONG)(done / 1024), (ULONGLONG)(want / 1024)); }
        else g_taskbar->SetProgressState(g_hwnd, TBPF_NOPROGRESS);
    }
    SetThreadExecutionState(G.set.preventSleep && dl ? (ES_CONTINUOUS | ES_SYSTEM_REQUIRED) : ES_CONTINUOUS);
    // "when everything is done" action
    static bool pendingDone = false;
    if (G.wasDownloading && !dl && G.set.doneAction != 0 && eng::AllDownloadsFinished()) pendingDone = true;
    if (dl) pendingDone = false;
    if (pendingDone && !ModalActive()) { pendingDone = false; OpenModal(M_DONE_COUNTDOWN); }
    G.wasDownloading = dl;
}
static void ShowPathInExplorer(const std::wstring& p);
static void OpenPathItem(const std::wstring& p);
static void UpdateTray() {
    if (!G.trayAdded) return;
    wchar_t tip[128]; std::wstring d = FormatRate(G.stats.dlRate), u = FormatRate(G.stats.ulRate);
    swprintf(tip, 128, APP_NAME_W L"\n\x2193 %ls   \x2191 %ls", d.empty() ? L"0 B/s" : d.c_str(), u.empty() ? L"0 B/s" : u.c_str());
    g_nid.uFlags = NIF_TIP; wcsncpy(g_nid.szTip, tip, 127); Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}
static void Balloon(const std::wstring& title, const std::wstring& text);
void NotifyBalloon(const std::wstring& title, const std::wstring& text) { Balloon(title, text); }
static void Balloon(const std::wstring& title, const std::wstring& text) {
    if (!G.trayAdded || !G.set.notify) return;
    g_nid.uFlags = NIF_INFO; g_nid.dwInfoFlags = NIIF_USER | NIIF_LARGE_ICON;
    wcsncpy(g_nid.szInfoTitle, title.substr(0, 63).c_str(), 63); g_nid.szInfoTitle[63] = 0;
    wcsncpy(g_nid.szInfo, text.substr(0, 255).c_str(), 255); g_nid.szInfo[255] = 0;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}
static void ThumbButtons(bool add) {
    if (!g_taskbar || !g_hwnd) return;
    int sz = GetSystemMetrics(SM_CXSMICON);
    for (int i = 0; i < 3; i++) if (!g_thumbIcons[i]) g_thumbIcons[i] = MakeGlyphIcon(i, sz);
    bool alt = eng::AltSpeedActive();
    static const UINT ids[3] = { THUMB_PAUSE, THUMB_RESUME, THUMB_ALT };
    const wchar_t* tips[3] = { L"Pause all", L"Resume all", alt ? L"Alternative speed is on \x2014 click to turn off" : L"Alternative speed limits" };
    THUMBBUTTON b[3] = {};
    for (int i = 0; i < 3; i++) { b[i].dwMask = (THUMBBUTTONMASK)(THB_ICON | THB_TOOLTIP | THB_FLAGS); b[i].iId = ids[i]; b[i].hIcon = g_thumbIcons[i]; wcsncpy(b[i].szTip, tips[i], 259); b[i].dwFlags = THBF_ENABLED; }
    HRESULT hr = add ? g_taskbar->ThumbBarAddButtons(g_hwnd, 3, b) : g_taskbar->ThumbBarUpdateButtons(g_hwnd, 3, b);
    if (add && FAILED(hr)) hr = g_taskbar->ThumbBarUpdateButtons(g_hwnd, 3, b); // already added for this taskbar button
    if (SUCCEEDED(hr)) { g_thumbAdded = true; g_thumbAlt = alt; }
}
// Windows 10/11 ignores registry-only defaults: once per launch (and at most once per day) tell the user if BITTI is not really the default
static void DefaultAppDailyCheck() {
    static bool done = false; static unsigned long long born = GetTickCount64();
    if (done || GetTickCount64() - born < 4000 || !g_hwnd || !IsWindowVisible(g_hwnd) || IsIconic(g_hwnd) || ModalActive()) return;
    done = true;
    bool mg = false, tf = false; try { mg = DefaultIsBitti(true); tf = DefaultIsBitti(false); } catch (...) { return; }
    if (mg && tf) return;
    SYSTEMTIME st; GetLocalTime(&st); int today = st.wYear * 10000 + st.wMonth * 100 + st.wDay;
    Settings s = eng::GetSettings(); if (s.XInt("defapp_day", 0) != 0) return; // said once; never nag
    s.XSet("defapp_day", today); eng::SetSettings(s);
    std::wstring what = !mg && !tf ? L"magnet links and .torrent files" : (!mg ? L"magnet links" : L".torrent files");
    ShowToast(APP_NAME_W L" is not your default for " + what + L" yet \x2014 links from Chrome won't open it", L"Default Apps", [] { Life_RegisterFileTypes(); Life_OpenDefaultAppsSettings(); }, 9000);
}
static void RefreshAll() {
    static bool busy = false; if (busy) return; busy = true;
    struct Done { ~Done() { busy = false; } } done_;
    eng::GetList(G.list); G.stats = eng::GetStats(); G.set = eng::GetSettings();
    eng::GetHistory(G.histDl, G.histUl);
    StatsTick(); SparkSample();
    // pending removals
    unsigned long long now = GetTickCount64();
    if (!G.toast.text.empty() && now > G.toast.until) G.toast = Toast();
    for (size_t i = 0; i < G.removing.size();) { if (now >= G.removing[i].until) { eng::Remove(G.removing[i].id, G.removing[i].del); G.removing.erase(G.removing.begin() + i); } else i++; }
    for (auto it = G.sel.begin(); it != G.sel.end();) { if (!FindSnap(*it)) it = G.sel.erase(it); else ++it; }
    if (G.focus > 0 && !FindSnap(G.focus)) G.focus = G.sel.empty() ? -1 : *G.sel.begin();
    RebuildView(); RefreshDetail();
    std::wstring a, b;
    while (eng::PopEvent(a, b)) {
        if (a == L"Download complete") {
            StatsOnCompleted(); Balloon(L"Download complete", b); for (auto& t : G.list) if (t.name == b) G.flash[t.id] = now; StartAnim();
            if (G.set.XBool("done_toast", true)) { // per-torrent pop-up with Open / Show in folder
                std::wstring path; for (auto& t : G.list) if (t.name == b) { path = t.savePath; break; }
                if (!path.empty()) ShowToast2(b + L" finished", L"Open", [path]() { OpenPathItem(path); }, L"Show in folder", [path]() { ShowPathInExplorer(path); }, 10000);
                else ShowToast(b + L" finished", L"", nullptr, 6000);
            }
        }
        else if (a == L"Metadata received") {}
    }
    // play-now watcher: open the main file once enough of its start has arrived
    std::vector<std::pair<std::wstring, std::wstring>> toOpen;
    for (auto it = G.play.begin(); it != G.play.end();) {
        std::vector<FileSnap> fs; eng::GetFiles(it->first, fs); const TorrentSnap* t = FindSnap(it->first);
        if (!t) { it = G.play.erase(it); continue; }
        if (fs.empty()) { ++it; continue; }
        int best = -1; for (int i = 0; i < (int)fs.size(); i++) if (fs[i].prio > 0 && (best < 0 || fs[i].size > fs[best].size)) best = i;
        if (best < 0) { it = G.play.erase(it); continue; }
        int64_t need = std::min<int64_t>(fs[best].size, std::max<int64_t>(fs[best].size / 50, 12LL * 1024 * 1024));
        if (fs[best].done >= need) {
            DWORD at = GetFileAttributesW(t->savePath.c_str());
            bool dir = at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_DIRECTORY);
            toOpen.push_back({dir ? t->savePath + L"\\" + fs[best].path : t->savePath, fs[best].path});
            it = G.play.erase(it);
        } else ++it;
    }
    for (auto& o : toOpen) { ShowToast(L"Opening " + o.second + L" \x2014 the rest keeps downloading in order"); ShellExecuteW(nullptr, L"open", o.first.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }
    static unsigned long long lastDisk = 0;
    if (now - lastDisk > 3000) { lastDisk = now; ULARGE_INTEGER fb; if (GetDiskFreeSpaceExW(G.set.downloadDir.c_str(), &fb, nullptr, nullptr)) G.freeSpace = (int64_t)fb.QuadPart; else G.freeSpace = -1; UpdateTray(); }
    UpdateTaskbarAndPower();
    DefaultAppDailyCheck(); UpdateDaily();
    rss::Tick();
    if (g_thumbAdded && g_thumbAlt != eng::AltSpeedActive()) ThumbButtons(false);
    for (auto& t : G.list) { float target = (float)(t.state == TS_CHECKING ? t.checkProgress : t.progress); auto it = G.anim.find(t.id); if (it == G.anim.end()) G.anim[t.id] = target; else if (fabsf(it->second - target) > 0.0005f) StartAnim(); }
    ModalTick();
    if (Life_SessionIsHiddenAutostart()) {
        LifeTick lt = Life_SessionTick(G.list);
        if (lt.action == LIFE_TICK_BALLOON) {
            wchar_t bb[128]; swprintf(bb, 128, L"Resuming %d download%ls", lt.pending, lt.pending == 1 ? L"" : L"s");
            Balloon(bb, L"BITTI started with Windows to finish them. It closes by itself when they're done.");
        } else if (lt.action == LIFE_TICK_QUIT && ModalKindNow() != M_DONE_COUNTDOWN)
            PostMessageW(g_hwnd, WM_APP + 9, 0, 0);
    }
    Invalidate();
}

// ================================================================ adding
static void ParcelOpen(const std::wstring& path);
void AddFromPath(const std::wstring& path) {
    if (path.size() > 12 && _wcsicmp(path.c_str() + path.size() - 12, L".bittiparcel") == 0) { ParcelOpen(path); return; }
    bytes data; if (!ReadWholeFile(path, data)) { ShowToast(L"Cannot read " + path); return; }
    PendingAdd pa; std::wstring err;
    if (!eng::PeekTorrent(data, pa.name, pa.files, err, &pa.hash)) { ShowToast(L"Not a valid torrent: " + err); return; }
    for (auto& t : G.list) if (t.hashHex == pa.hash) { std::wstring e2; eng::AddTorrentData(data, L"", true, e2); ShowToast(L"Already in your list \x2014 trackers merged"); G.sel = {t.id}; G.focus = t.id; return; }
    pa.data = data; pa.path = path; pa.prio.assign(pa.files.size(), 1);
    if (G.set.askOnAdd) { g_addQueue.push_back(pa); if (!ModalActive()) OpenModal(M_ADD); }
    else { int id = eng::AddTorrentData(data, G.set.downloadDir, G.set.startPaused, err); if (id) ShowToast(L"Added " + pa.name); else ShowToast(err); RefreshAll(); }
}
void AddFromMagnet(const std::string& uri) {
    std::wstring w = FromUtf8(uri), h = MagnetHash(w);
    for (auto& t : G.list) if (!h.empty() && t.hashHex == h) { std::wstring e; eng::AddMagnet(uri, L"", true, e); ShowToast(L"Already in your list"); G.sel = {t.id}; G.focus = t.id; return; }
    if (G.set.askOnAdd) { PendingAdd pa; pa.isMagnet = true; pa.magnet = uri; pa.name = MagnetName(w); pa.hash = h; g_addQueue.push_back(pa); if (!ModalActive()) OpenModal(M_ADD); }
    else { std::wstring err; int id = eng::AddMagnet(uri, G.set.downloadDir, G.set.startPaused, err); ShowToast(id ? L"Added " + MagnetName(w) : err); RefreshAll(); }
}
static void HandleArg(const std::wstring& a) {
    if (a.empty()) return;
    if (_wcsnicmp(a.c_str(), L"magnet:", 7) == 0) AddFromMagnet(ToUtf8(a));
    else if (GetFileAttributesW(a.c_str()) != INVALID_FILE_ATTRIBUTES) AddFromPath(a);
}
// Explorer "Get SHA-256 hash" verb: hash on a worker thread, then show + copy the result
static const UINT WM_HASH_DONE = WM_APP + 12;
struct HashJob { std::wstring path, result; };
static DWORD WINAPI HashWorker(LPVOID a) {
    HashJob* j = (HashJob*)a; std::string hex; size_t sl = j->path.find_last_of(L"\\/"); std::wstring nm = sl == std::wstring::npos ? j->path : j->path.substr(sl + 1);
    if (eng::HashFile(j->path, hex)) j->result = nm + L"\nSHA-256  " + FromUtf8(hex); else j->result = L"Couldn\x2019t read " + nm;
    if (!PostMessageW(g_hwnd, WM_HASH_DONE, 0, (LPARAM)j)) delete j; return 0;
}
static void StartHash(const std::wstring& path) {
    HashJob* j = new HashJob; j->path = path; HANDLE h = CreateThread(nullptr, 0, HashWorker, j, 0, nullptr);
    if (h) { CloseHandle(h); ShowToast(L"Hashing the file\x2026"); } else delete j;
}
static void HandleCommandLine(const wchar_t* cmd) {
    int n = 0; LPWSTR* av = CommandLineToArgvW(cmd, &n); if (!av) return;
    for (int i = 1; i < n; i++) {
        if (_wcsicmp(av[i], L"--create") == 0 && i + 1 < n) { ModalCreateFor(av[++i]); continue; }
        if (_wcsicmp(av[i], L"--hash") == 0 && i + 1 < n) { StartHash(av[++i]); continue; }
        if ((_wcsicmp(av[i], L"--verify") == 0 || _wcsicmp(av[i], L"--inspect") == 0) && i + 1 < n) { ModalToolsFor(av[++i]); continue; }
        if (wcsncmp(av[i], L"--", 2)) HandleArg(av[i]);
    }
    LocalFree(av);
}

void SetDefaultApp() {
    Life_RegisterFileTypes();
    ShowToast(L"BITTI now handles .torrent files and magnet links. If Windows asks once, choose BITTI.", L"Default Apps", [] { Life_OpenDefaultAppsSettings(); }, 6000);
}

// ================================================================ actions
static void OpenFolderOf(const TorrentSnap& t) {
    std::wstring p = t.savePath;
    if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"/select,\"" + p + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
    else { std::wstring dir = p.substr(0, p.find_last_of(L'\\')); ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }
}
static void ShowPathInExplorer(const std::wstring& p) {
    if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"/select,\"" + p + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
    else { std::wstring dir = p.substr(0, p.find_last_of(L'\\')); ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }
}
static void OpenPathItem(const std::wstring& p) { // a single file opens itself, a folder torrent opens its folder
    DWORD at = GetFileAttributesW(p.c_str());
    if (at != INVALID_FILE_ATTRIBUTES && !(at & FILE_ATTRIBUTE_DIRECTORY)) ShellExecuteW(nullptr, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    else ShowPathInExplorer(p);
}
void SoftRemove(const std::vector<int>& ids) {
    if (ids.empty()) return;
    unsigned long long until = GetTickCount64() + 5000; { std::wstring w; for (int id : ids) if (eng::LastCopyWarning(id, w)) { until += 4000; break; } }
    for (int id : ids) G.removing.push_back({id, false, until});
    std::vector<int> undo = ids;
    wchar_t b[80]; swprintf(b, 80, ids.size() == 1 ? L"Removed 1 torrent" : L"Removed %d torrents", (int)ids.size());
    std::wstring lc, msg = b; for (int id : ids) if (eng::LastCopyWarning(id, lc)) { msg += L". " + lc; break; }
    ShowToast(msg, L"Undo", [undo]() { for (int id : undo) for (size_t i = 0; i < G.removing.size(); i++) if (G.removing[i].id == id) { G.removing.erase(G.removing.begin() + i); break; } RebuildView(); G.sel = std::set<int>(undo.begin(), undo.end()); G.focus = undo[0]; RefreshDetail(); }, lc.empty() ? 5000 : 9000);
    int firstIdx = -1; for (int vi = 0; vi < (int)G.view.size(); vi++) if (std::find(ids.begin(), ids.end(), G.list[G.view[vi]].id) != ids.end()) { firstIdx = vi; break; }
    G.sel.clear(); RebuildView();
    if (firstIdx >= 0 && !G.view.empty()) { int ni = std::min(firstIdx, (int)G.view.size() - 1); G.focus = G.list[G.view[ni]].id; G.sel = {G.focus}; } else G.focus = -1;
    RefreshDetail(); Invalidate();
}
static void ContextMenu(int x, int y);
static void SaveWindow();
static void ColumnMenu(int x, int y);
static void AddMenu(int x, int y) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, A_OPEN_FILE, L"Open .torrent file\x2026\tCtrl+O");
    AppendMenuW(m, MF_STRING, A_ADD_MAGNET, L"Add magnet link\x2026\tCtrl+U");
    AppendMenuW(m, MF_STRING, A_PASTE, L"Paste from clipboard\tCtrl+V");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, A_CREATE, L"Create new torrent\x2026\tCtrl+N");
    POINT p = {x, y}; ClientToScreen(g_hwnd, &p);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, g_hwnd, nullptr);
    DestroyMenu(m); if (cmd) DoAction(cmd);
}

static void PowerAction(int what) {
    if (what == 3) { G.quitting = true; DestroyWindow(g_hwnd); return; }
    HANDLE tok; if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok)) {
        TOKEN_PRIVILEGES tp = {}; LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid); tp.PrivilegeCount = 1; tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        AdjustTokenPrivileges(tok, FALSE, &tp, 0, nullptr, nullptr); CloseHandle(tok);
    }
    if (what == 4) { if (HMODULE pp = LoadLibraryW(L"powrprof.dll")) { typedef BOOLEAN (WINAPI *SS)(BOOLEAN, BOOLEAN, BOOLEAN); if (auto f = (SS)GetProcAddress(pp, "SetSuspendState")) f(TRUE, FALSE, FALSE); } return; }
    if (what == 5) { LockWorkStation(); return; }
    if (what == 6) { G.quitting = true; DestroyWindow(g_hwnd); ExitWindowsEx(EWX_REBOOT, SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_FLAG_PLANNED); return; }
    if (what == 1) { if (HMODULE pp = LoadLibraryW(L"powrprof.dll")) { typedef BOOLEAN (WINAPI *SS)(BOOLEAN, BOOLEAN, BOOLEAN); if (auto f = (SS)GetProcAddress(pp, "SetSuspendState")) f(FALSE, FALSE, FALSE); } }
    else if (what == 2) { G.quitting = true; DestroyWindow(g_hwnd); ExitWindowsEx(EWX_SHUTDOWN | EWX_POWEROFF, SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_FLAG_PLANNED); }
}
void RunDoneAction() { PowerAction(G.set.doneAction); }

static bool IsMediaExt(const std::wstring& n) {
    size_t d = n.rfind(L'.'); if (d == std::wstring::npos) return false; std::wstring e = n.substr(d + 1); for (auto& c : e) c = towlower(c);
    static const wchar_t* m[] = { L"mp4", L"mkv", L"avi", L"mov", L"webm", L"m4v", L"ts", L"mpg", L"mpeg", L"wmv", L"flv", L"mp3", L"flac", L"m4a", L"ogg", L"opus", L"wav", L"aac" };
    for (auto x : m) if (e == x) return true; return false;
}
static int PickStreamFile(int id) {
    std::vector<FileSnap> fs; eng::GetFiles(id, fs); int best = -1; bool bestMedia = false; int64_t bs = -1;
    for (int i = 0; i < (int)fs.size(); i++) { bool media = IsMediaExt(fs[i].path); if (fs[i].prio == 0) continue; if ((media && !bestMedia) || (media == bestMedia && fs[i].size > bs)) { best = i; bestMedia = media; bs = fs[i].size; } }
    return best;
}


// parcels: swap missing pieces as a file. Disk work runs on a worker, the result comes back as a toast
static const UINT WM_PARCEL_DONE = WM_APP + 14;
struct ParcelJob { bool make = false; std::string need; std::wstring path, text; };
static DWORD WINAPI ParcelWorker(LPVOID a) {
    ParcelJob* j = (ParcelJob*)a; std::wstring err;
    if (j->make) { int n = eng::ParcelExport(j->need, j->path, 2LL << 30, err); j->text = n > 0 ? L"Parcel ready with " + std::to_wstring(n) + (n == 1 ? L" piece" : L" pieces") + L". Send the file to the person who asked." : err; }
    else { int id = 0, n = eng::ParcelImport(j->path, id, err); j->text = n > 0 ? std::to_wstring(n) + (n == 1 ? L" missing piece added" : L" missing pieces added") + L" and verified." + (err.empty() ? L"" : L" " + err + L".") : n == 0 ? (err.empty() ? L"You already have every piece in this parcel." : err + L".") : err + L"."; }
    if (!PostMessageW(g_hwnd, WM_PARCEL_DONE, 0, (LPARAM)j)) delete j; return 0;
}
static void ParcelStart(ParcelJob* j) { HANDLE h = CreateThread(nullptr, 0, ParcelWorker, j, 0, nullptr); if (h) { CloseHandle(h); ShowToast(j->make ? L"Making the parcel\x2026" : L"Checking the parcel\x2026", L"", nullptr, 60000); } else delete j; }
static void ParcelOpen(const std::wstring& path) { ParcelJob* j = new ParcelJob; j->path = path; ParcelStart(j); }
static void ParcelDialog(bool make) {
    std::string need; if (make) { need = ToUtf8(ClipboardGet()); if (need.find("bitti-need:1:") == std::string::npos) { ShowToast(L"First copy the need list the other person sent you. It starts with bitti-need."); return; } }
    wchar_t buf[MAX_PATH * 2] = L""; if (make) wcscpy(buf, L"pieces.bittiparcel"); OPENFILENAMEW of = { sizeof of }; of.hwndOwner = g_hwnd; of.lpstrFilter = L"BITTI parcel (*.bittiparcel)\0*.bittiparcel\0"; of.lpstrFile = buf; of.nMaxFile = MAX_PATH * 2; of.lpstrDefExt = L"bittiparcel";
    of.Flags = make ? OFN_EXPLORER | OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST : OFN_EXPLORER | OFN_FILEMUSTEXIST; if (!(make ? GetSaveFileNameW(&of) : GetOpenFileNameW(&of))) return;
    ParcelJob* j = new ParcelJob; j->make = make; j->need = need; j->path = buf; ParcelStart(j);
}
void DoAction(int act, int param) {
    std::vector<int> ids = SelectedIds();
    const TorrentSnap* f = FindSnap(G.focus);
    if (act >= A_FILTER_BASE && act < A_FILTER_BASE + 6) { G.rssView = false; G.filter = act - A_FILTER_BASE; G.category.clear(); G.listScroll = 0; if (!G.search.empty()) SetWindowTextW(G.searchBox, L""); RebuildView(); Invalidate(); return; }
    if (act >= 2000 && act < 2100) { // set category from menu
        std::set<std::wstring> cats; for (auto& t : G.list) if (!t.category.empty()) cats.insert(t.category);
        int i = act - 2000; std::wstring c; int k = 1; for (auto& x : cats) { if (k++ == i) c = x; }
        for (int id : ids) eng::SetCategory(id, i == 0 ? L"" : c); RefreshAll(); return;
    }
    switch (act) {
    case A_NEED_COPY: if (f) { std::wstring e; std::string n = eng::ParcelNeed(f->id, e); if (n.empty()) ShowToast(e); else { ClipboardSet(FromUtf8(n)); ShowToast(L"Copied. Send it to someone who has this file; they can make a parcel with only those pieces.", L"", nullptr, 7000); } } return;
    case A_PARCEL_MAKE: ParcelDialog(true); return;
    case A_PARCEL_IMPORT: ParcelDialog(false); return;
    case A_OPEN_FILE: {
        std::vector<wchar_t> buf(65536, 0);
        OPENFILENAMEW of = { sizeof of }; of.hwndOwner = g_hwnd; of.lpstrFilter = L"Torrent files (*.torrent)\0*.torrent\0All files\0*.*\0"; of.lpstrFile = buf.data(); of.nMaxFile = (DWORD)buf.size();
        of.Flags = OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_FILEMUSTEXIST;
        if (GetOpenFileNameW(&of)) {
            std::wstring dir = buf.data(); const wchar_t* p = buf.data() + dir.size() + 1;
            if (!*p) AddFromPath(dir); else while (*p) { AddFromPath(dir + L"\\" + p); p += wcslen(p) + 1; }
        }
    } break;
    case A_ADD_MAGNET: OpenModal(M_MAGNET); break;
    case A_CREATE: OpenModal(M_CREATE); break;
    case A_SETTINGS: OpenModal(M_SETTINGS); break;
    case A_UPDATE: UpdateCheckNow(); break;
    case A_ABOUT: OpenModal(M_ABOUT); break;
    case A_SHORTCUTS: OpenModal(M_SHORTCUTS); break;
    case A_PALETTE: OpenModal(M_PALETTE); break;
    case A_RESUME: for (int id : ids) eng::Resume(id); break;
    case A_PAUSE: for (int id : ids) eng::Pause(id); break;
    case A_TOGGLE: {
        bool anyActive = false; for (int id : ids) if (auto t = FindSnap(id)) if (t->state != TS_PAUSED && t->state != TS_DONE && t->state != TS_ERROR) anyActive = true;
        for (int id : ids) anyActive ? eng::Pause(id) : eng::Resume(id);
    } break;
    case A_REMOVE: if (!ids.empty()) OpenRemoveModal(false); break;
    case A_REMOVE_DATA: if (!ids.empty()) OpenRemoveModal(true); break;
    case A_OPEN_FOLDER: if (f) OpenFolderOf(*f); break;
    case A_OPEN_ITEM: if (f) { if (f->hasMeta && f->progress >= 1 && GetFileAttributesW(f->savePath.c_str()) != INVALID_FILE_ATTRIBUTES && !(GetFileAttributesW(f->savePath.c_str()) & FILE_ATTRIBUTE_DIRECTORY)) ShellExecuteW(nullptr, L"open", f->savePath.c_str(), nullptr, nullptr, SW_SHOWNORMAL); else OpenFolderOf(*f); } break;
    case A_QUP: for (int id : ids) eng::MoveQueue(id, -1); break;
    case A_QDOWN: for (auto it = ids.rbegin(); it != ids.rend(); ++it) eng::MoveQueue(*it, 1); break;
    case A_QTOP: for (auto it = ids.rbegin(); it != ids.rend(); ++it) eng::MoveQueue(*it, -1000); break;
    case A_QBOTTOM: for (int id : ids) eng::MoveQueue(id, 1000); break;
    case A_RECHECK: for (int id : ids) eng::Recheck(id); ShowToast(L"Verifying data\x2026"); break;
    case A_REANNOUNCE: for (int id : ids) eng::FindMorePeers(id); ShowToast(L"Searching trackers, DHT and local network for more peers"); break;
    case A_MOVE: if (f && f->hasMeta) { int fid = f->id; std::wstring start = f->savePath; f = nullptr;
        std::wstring dir = PickFolder(start.substr(0, start.find_last_of(L'\\')));
        if (!dir.empty()) ShowToast(eng::MoveStorage(fid, dir) ? L"Moving data\x2026" : L"Could not start moving the data"); } break;
    case A_COPY_MAGNET: { std::wstring all; for (int id : ids) { if (!all.empty()) all += L"\r\n"; all += FromUtf8(eng::GetMagnet(id)); } ClipboardSet(all); G.lastClipOffered = all; ShowToast(L"Magnet link copied"); } break;
    case A_COPY_HASH: if (f) { ClipboardSet(f->hashHex); ShowToast(L"Info-hash copied"); } break;
    case A_EXPORT: if (f && f->hasMeta) {
        int fid = f->id; f = nullptr;
        wchar_t buf[MAX_PATH] = {}; std::wstring n = SanitizeComponent(FindSnap(fid)->name) + L".torrent"; wcsncpy(buf, n.c_str(), MAX_PATH - 1);
        OPENFILENAMEW of = { sizeof of }; of.hwndOwner = g_hwnd; of.lpstrFilter = L"Torrent files (*.torrent)\0*.torrent\0"; of.lpstrFile = buf; of.nMaxFile = MAX_PATH; of.lpstrDefExt = L"torrent"; of.Flags = OFN_OVERWRITEPROMPT;
        if (GetSaveFileNameW(&of)) ShowToast(eng::ExportTorrent(fid, buf) ? L"Saved .torrent file" : L"Could not save the file");
    } break;
    case A_SEQUENTIAL: if (f) { bool on = !f->sequential; for (int id : ids) eng::SetSequential(id, on); ShowToast(on ? L"Sequential download on \x2014 pieces arrive in order" : L"Sequential download off"); } break;
    case A_SUPERSEED: if (f) { bool on = !f->superSeed; for (int id : ids) eng::SetSuperSeed(id, on); ShowToast(on ? L"Super seeding on \x2014 for when you have the only full copy" : L"Super seeding off"); } break;
    case A_FORCE: if (f) { bool on = !f->forceStart; for (int id : ids) eng::SetForceStart(id, on); ShowToast(on ? L"Force started \x2014 skips the queue" : L"Back in the queue"); } break;
    case A_OPTIONS: if (f) OpenModal(M_OPTIONS, f->id); break;
    case A_ADD_TRACKERS: if (f) OpenModal(M_TRACKERS, f->id); break;
    case A_PLAY: if (f) { eng::SetSequential(f->id, true); eng::Resume(f->id); G.play[f->id] = 0; ShowToast(L"Buffering \x2014 the file opens as soon as its start has arrived"); } break;
    case A_PAUSE_ALL: eng::PauseAll(); ShowToast(L"Paused everything"); break;
    case A_RESUME_ALL: eng::ResumeAll(); ShowToast(L"Resumed everything"); break;
    case A_ALT_SPEED: { Settings s = eng::GetSettings(); s.altSpeed = !s.altSpeed; eng::SetSettings(s); wchar_t b[128]; swprintf(b, 128, L"Alternative speed limits %ls (\x2193 %d KB/s, \x2191 %d KB/s)", s.altSpeed ? L"on" : L"off", s.altDlLimit, s.altUlLimit); ShowToast(s.altSpeed ? b : L"Alternative speed limits off"); } break;
    case A_SELECT_ALL: G.sel.clear(); for (int i : G.view) G.sel.insert(G.list[i].id); if (!G.view.empty() && G.focus < 0) G.focus = G.list[G.view[0]].id; break;
    case A_FIND: SetFocus(G.searchBox); SendMessageW(G.searchBox, EM_SETSEL, 0, -1); break;
    case A_TOGGLE_DETAILS: G.detailOpen = !G.detailOpen; break;
    case A_MIN: ShowWindow(g_hwnd, SW_MINIMIZE); break;
    case A_MAX: ShowWindow(g_hwnd, IsZoomed(g_hwnd) ? SW_RESTORE : SW_MAXIMIZE); break;
    case A_CLOSE: if (G.set.trayOnClose && G.trayAdded) { ShowWindow(g_hwnd, SW_HIDE); static bool told = false; if (!told) { told = true; Balloon(APP_NAME_W L" is still running", L"Downloads continue in the background. Right-click the tray icon to quit."); } } else { G.quitting = true; DestroyWindow(g_hwnd); } break;
    case A_QUIT: G.quitting = true; DestroyWindow(g_hwnd); break;
    case A_ADD_MENU: AddMenu(param >> 16, param & 0xFFFF); break;
    case A_PASTE: {
        std::vector<std::wstring> files; // files copied in Explorer arrive as CF_HDROP
        if (IsClipboardFormatAvailable(CF_HDROP) && OpenClipboard(g_hwnd)) {
            if (HANDLE hd = GetClipboardData(CF_HDROP)) { HDROP d = (HDROP)hd; UINT k = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0);
                for (UINT i = 0; i < k && i < 500; i++) { UINT len = DragQueryFileW(d, i, nullptr, 0); std::wstring pth(len, 0); if (len) DragQueryFileW(d, i, &pth[0], len + 1); if (!pth.empty()) files.push_back(pth); } }
            CloseClipboard();
        }
        if (!files.empty()) {
            int nt = 0; for (auto& f2 : files) if (f2.size() > 8 && _wcsicmp(f2.c_str() + f2.size() - 8, L".torrent") == 0) { AddFromPath(f2); nt++; }
            if (!nt) ShowToast(L"Only .torrent files can be pasted here");
            break;
        }
        std::wstring c = ClipboardGet(); int n = 0; size_t s = 0;
        while (s < c.size()) { size_t e = c.find_first_of(L"\r\n", s); std::wstring line = c.substr(s, e == std::wstring::npos ? std::wstring::npos : e - s); s = e == std::wstring::npos ? c.size() : e + 1;
            while (!line.empty() && iswspace(line.back())) line.pop_back(); while (!line.empty() && iswspace(line[0])) line.erase(0, 1);
            if (line.size() >= 2 && line[0] == L'"' && line.back() == L'"') line = line.substr(1, line.size() - 2);
            if (IsMagnetText(line)) { AddFromMagnet(ToUtf8(line)); n++; }
            else if (line.size() == 40 && line.find_first_not_of(L"0123456789abcdefABCDEF") == std::wstring::npos) { AddFromMagnet("magnet:?xt=urn:btih:" + ToUtf8(line)); n++; }
            else if (line.size() > 8 && _wcsicmp(line.c_str() + line.size() - 8, L".torrent") == 0) { AddFromPath(line); n++; }
        }
        if (!n) ShowToast(L"No magnet link, info-hash or .torrent path in the clipboard");
        G.clipMagnet.clear();
    } break;
    case A_SHOW: { bool first = Life_SessionIsHiddenAutostart() || !IsWindowVisible(g_hwnd); Life_SessionNoteWindowShown(); ShowWindow(g_hwnd, IsIconic(g_hwnd) ? SW_RESTORE : (first && g_startMax && !IsWindowVisible(g_hwnd) ? SW_SHOWMAXIMIZED : SW_SHOW)); } SetForegroundWindow(g_hwnd); break;
    case A_BANNER_ADD: { std::string m = ToUtf8(G.clipMagnet); G.lastClipOffered = G.clipMagnet; G.clipMagnet.clear(); AddFromMagnet(m); } break;
    case A_BANNER_DISMISS: G.lastClipOffered = G.clipMagnet; G.clipMagnet.clear(); break;
    case A_TOAST_ACTION: { auto fn = param == 1 ? G.toast.fn2 : G.toast.fn; if (fn) { G.toast = Toast(); fn(); } } break;
    case A_DEFAULT_APP: SetDefaultApp(); break;
    case A_RSS_VIEW: if (!G.rssView) { G.rssView = true; if (!G.search.empty()) SetWindowTextW(G.searchBox, L""); } break;
    case A_RSS_ADD_FEED: OpenModal(M_RSS_FEED, 0); break;
    case A_RSS_RULES: OpenModal(M_RSS_RULES, 0); break;
    case A_RSS_REFRESH:
        if (rss::Feeds().empty()) ShowToast(L"No RSS feeds yet", L"Add feed", []() { OpenModal(M_RSS_FEED, 0); });
        else { int fid = G.rssView ? rss::SelectedFeed() : 0; rss::Refresh(fid); ShowToast(fid ? L"Refreshing the feed\x2026" : L"Refreshing all feeds\x2026", L"", nullptr, 2500); }
        break;
    case A_STATS: OpenModal(M_STATS, 0); break;
    case A_STREAM: if (f) {
        if (!f->hasMeta) { ShowToast(L"Waiting for the torrent's file list \x2014 try again in a moment"); break; }
        int fi = PickStreamFile(f->id); if (fi < 0) { ShowToast(L"No file to stream"); break; }
        std::wstring e; eng::Resume(f->id);
        if (eng::StreamOpenPlayer(f->id, fi, e)) ShowToast(L"Streaming \x2014 playback starts as the first pieces arrive; seeking jumps ahead"); else ShowToast(e.empty() ? L"Could not start streaming" : e);
    } break;
    case A_COPY_STREAM: if (f && f->hasMeta) { int fi = PickStreamFile(f->id); std::string u = fi >= 0 ? eng::StreamUrl(f->id, fi) : ""; if (u.empty()) ShowToast(L"No stream link available"); else { ClipboardSetText(FromUtf8(u)); eng::SetSequential(f->id, true); ShowToast(L"Stream link copied \x2014 paste it into VLC (Media \x203A Open Network Stream)"); } } break;
    case A_SEARCH: OpenModal(M_SEARCH, 0); break;
    case A_TOOLS: OpenModal(M_TOOLS, 0); break;
    case A_HAND_ARIA2: case A_HAND_WT: if (f) { std::wstring e; int w = act == A_HAND_ARIA2 ? 0 : 1; if (eng::ExternalEngineAdd(w, f->id, e)) ShowToast(std::wstring(L"Handed to ") + (w ? L"WebTorrent" : L"aria2") + L" \x2014 BITTI paused its own copy"); else ShowToast(e); } break;

    case A_FIX_ERROR: if (const TorrentSnap* t = FindSnap(param)) {
        int id = t->id; bool meta = t->hasMeta;
        eng::Resume(id); if (meta) eng::Recheck(id); // resume clears the error, the check then confirms what is on disk
        ShowToast(meta ? L"Verifying the data \x2014 it resumes on its own afterwards" : L"Retrying \x2014 fetching metadata again");
    } break;
    case A_COLUMNS: { POINT p; GetCursorPos(&p); ScreenToClient(g_hwnd, &p); ColumnMenu(p.x, p.y); } break;
    }
    RefreshAll();
}

static void ContextMenu(int x, int y) {
    const TorrentSnap* f = FindSnap(G.focus); if (!f) return;
    HMENU m = CreatePopupMenu(); int fid = f->id;
    if (f->state == TS_ERROR) { AppendMenuW(m, MF_STRING, A_FIX_ERROR, L"Fix: verify data and resume"); AppendMenuW(m, MF_SEPARATOR, 0, nullptr); }
    bool active = f->state != TS_PAUSED && f->state != TS_DONE && f->state != TS_ERROR;
    AppendMenuW(m, MF_STRING, active ? A_PAUSE : A_RESUME, active ? L"Pause\tSpace" : L"Resume\tSpace");
    AppendMenuW(m, MF_STRING | (f->forceStart ? MF_CHECKED : 0), A_FORCE, L"Force start");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, A_OPEN_ITEM, L"Open\tEnter");
    AppendMenuW(m, MF_STRING, A_OPEN_FOLDER, L"Show in folder");
    AppendMenuW(m, MF_STRING, A_PLAY, L"Play now (stream in order)");
    AppendMenuW(m, MF_STRING | (f->hasMeta ? 0 : MF_GRAYED), A_STREAM, L"Stream in player (VLC)");
    AppendMenuW(m, MF_STRING | (f->hasMeta ? 0 : MF_GRAYED), A_COPY_STREAM, L"Copy stream link");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (f->sequential ? MF_CHECKED : 0), A_SEQUENTIAL, L"Sequential download");
    AppendMenuW(m, MF_STRING | (f->superSeed ? MF_CHECKED : 0), A_SUPERSEED, L"Super seeding (I have the only full copy)");
    AppendMenuW(m, MF_STRING, A_OPTIONS, L"Speed limits & options\x2026");
    HMENU cm = CreatePopupMenu(); std::set<std::wstring> cats; for (auto& t : G.list) if (!t.category.empty()) cats.insert(t.category);
    AppendMenuW(cm, MF_STRING | (f->category.empty() ? MF_CHECKED : 0), 2000, L"None");
    int k = 1; for (auto& c : cats) AppendMenuW(cm, MF_STRING | (f->category == c ? MF_CHECKED : 0), 2000 + k++, c.c_str());
    AppendMenuW(cm, MF_SEPARATOR, 0, nullptr); AppendMenuW(cm, MF_STRING, A_OPTIONS, L"New category\x2026");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)cm, L"Category");
    HMENU qm = CreatePopupMenu();
    AppendMenuW(qm, MF_STRING, A_QTOP, L"Move to top"); AppendMenuW(qm, MF_STRING, A_QUP, L"Move up\tCtrl+\x2191"); AppendMenuW(qm, MF_STRING, A_QDOWN, L"Move down\tCtrl+\x2193"); AppendMenuW(qm, MF_STRING, A_QBOTTOM, L"Move to bottom");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)qm, L"Queue");
    HMENU am = CreatePopupMenu(); std::vector<int> afterIds; // dependency chain: start only after another torrent finishes
    AppendMenuW(am, MF_STRING | (f->startAfter == 0 ? MF_CHECKED : 0), 4000, L"Don\x2019t wait (start normally)");
    for (auto& o : G.list) if (o.id != f->id && !(o.hasMeta && o.progress >= 1 && o.state != TS_ERROR && f->startAfter != o.id)) { if (afterIds.size() >= 30) break; afterIds.push_back(o.id); std::wstring nm = o.name.empty() ? L"(fetching name)" : o.name; if (nm.size() > 48) nm = nm.substr(0, 47) + L"\x2026"; AppendMenuW(am, MF_STRING | (f->startAfter == o.id ? MF_CHECKED : 0), 4001 + (UINT)afterIds.size() - 1, nm.c_str()); }
    AppendMenuW(m, MF_POPUP, (UINT_PTR)am, L"Start after\x2026");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, A_COPY_MAGNET, L"Copy magnet link\tCtrl+C");
    AppendMenuW(m, MF_STRING, A_COPY_HASH, L"Copy info-hash");
    AppendMenuW(m, MF_STRING | (f->hasMeta ? 0 : MF_GRAYED), A_EXPORT, L"Save .torrent file\x2026");
    AppendMenuW(m, MF_STRING, A_ADD_TRACKERS, L"Add trackers\x2026");
    AppendMenuW(m, MF_STRING, A_REANNOUNCE, L"Find more peers now\tF5");
    AppendMenuW(m, MF_STRING | (f->hasMeta && !f->moving ? 0 : MF_GRAYED), A_MOVE, L"Move data to\x2026");
    AppendMenuW(m, MF_STRING | (f->hasMeta ? 0 : MF_GRAYED), A_RECHECK, L"Verify local data");
    { HMENU xm = CreatePopupMenu(); AppendMenuW(xm, MF_STRING | (eng::ExternalEngineAvailable(0) ? 0 : MF_GRAYED), A_HAND_ARIA2, L"aria2"); AppendMenuW(xm, MF_STRING | (eng::ExternalEngineAvailable(1) ? 0 : MF_GRAYED), A_HAND_WT, L"WebTorrent"); AppendMenuW(m, MF_POPUP | (f->hasMeta ? 0 : MF_GRAYED), (UINT_PTR)xm, L"Hand over to\x2026"); }
    { HMENU pm = CreatePopupMenu(); bool un = f->hasMeta && f->progress < 1 && !f->isPrivate; AppendMenuW(pm, MF_STRING | (un ? 0 : MF_GRAYED), A_NEED_COPY, L"Copy what I still need"); AppendMenuW(pm, MF_STRING, A_PARCEL_MAKE, L"Make a parcel for someone\x2026"); AppendMenuW(pm, MF_STRING, A_PARCEL_IMPORT, L"Open a parcel I received\x2026"); AppendMenuW(m, MF_POPUP, (UINT_PTR)pm, L"Missing pieces"); }
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, A_REMOVE, L"Remove\tDel");
    AppendMenuW(m, MF_STRING, A_REMOVE_DATA, L"Remove and recycle files\x2026\tShift+Del");
    POINT p = {x, y}; ClientToScreen(g_hwnd, &p);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, g_hwnd, nullptr);
    DestroyMenu(m);
    if (cmd >= 4000 && cmd < 4100) {
        int after = cmd == 4000 ? 0 : ((cmd - 4001) < (int)afterIds.size() ? afterIds[cmd - 4001] : -1);
        if (after >= 0) { bool ok = true; for (int id : G.sel.empty() ? std::set<int>{fid} : G.sel) ok = eng::SetStartAfter(id, after) && ok; ShowToast(after == 0 ? L"Will start normally" : (ok ? L"Will start after the chosen torrent finishes" : L"That would create a loop \x2014 pick another torrent")); RefreshAll(); }
        return;
    }
    if (cmd) DoAction(cmd, cmd == A_FIX_ERROR ? fid : 0);
}

// ================================================================ drawing: title bar
static void DrawButtonIcon(const RectF& r, wchar_t g, int act, const std::wstring& tip, bool enabled = true, UINT32 col = C::text2, bool active = false) {
    bool hot = IsHot(H_BTN, act) && enabled;
    if (active) D::FillR(r, 7, C::accent, 0.16f); else if (hot) D::FillR(r, 7, 0xFFFFFF, 0.07f);
    D::Icon(g, r, active ? C::accent : (hot ? C::text : col), 15, enabled ? 1.f : 0.3f);
    if (enabled) AddHit(r, H_BTN, act, 0, tip);
}
static void DrawTitle(float W) {
    D::Fill(R(0, 0, W, TITLE), C::canvas);
    D::Logo(RW(16, 12, 22, 22));
    D::Text(APP_NAME_W, RW(46, 0, 100, TITLE), C::text, 15, 600);
    // search field (the EDIT child sits inside)
    float sw = std::min(420.f, W - 640); if (sw < 180) sw = std::max(140.f, W - 520);
    float sx = (W - sw) / 2; RectF sr = RW(sx, 8, sw, 30);
    bool focused = GetFocus() == G.searchBox;
    D::FillR(sr, 8, C::field); D::StrokeR(sr, 8, focused ? C::accent : C::border, 1, focused ? 0.9f : 1.f);
    D::Icon(IC::Search, RW(sx + 6, 8, 26, 30), C::faint, 13);
    if (!focused && G.searchBox && GetWindowTextLengthW(G.searchBox) == 0) D::Text(G.rssView ? L"Search feed items" : L"Search all torrents", RW(sx + 34, 8, sw - 90, 30), C::faint, 13);
    D::Text(L"Ctrl+K", RW(sx + sw - 62, 8, 54, 30), C::faint, 11, 500, D::RIGHT);
    if (G.searchBox && !ModalActive()) {
        int x = (int)Px(sx + 34), y = (int)Px(8 + 7), w = (int)Px(sw - 100), h = (int)Px(17);
        RECT cur; GetWindowRect(G.searchBox, &cur); MapWindowPoints(nullptr, g_hwnd, (POINT*)&cur, 2);
        if (cur.left != x || cur.top != y || cur.right - cur.left != w) SetWindowPos(G.searchBox, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
        if (!IsWindowVisible(G.searchBox)) ShowWindow(G.searchBox, SW_SHOWNA);
    }
    AddHit(sr, H_BTN, A_FIND, 0, L"");
    // right side
    float x = W - 46 * 3;
    RectF addR = RW(x - 116, 8, 92, 30);
    bool hot = IsHot(H_BTN, A_ADD_MENU);
    D::GradR(addR, 8, C::accent, hot ? 0x6E8CFF : C::accent, true);
    D::Icon(IC::Add, RW(addR.l + 8, addR.t, 20, 30), 0xFFFFFF, 12);
    D::Text(L"Add", RW(addR.l + 30, addR.t, 40, 30), 0xFFFFFF, 13, 600);
    D::Icon(IC::ChevDown, RW(addR.r - 24, addR.t, 18, 30), 0xFFFFFF, 9, 0.8f);
    AddHit(addR, H_BTN, A_ADD_MENU, 0, L"Add a torrent (Ctrl+O, Ctrl+V)");
    DrawButtonIcon(RW(x - 20, 9, 30, 28), IC::Settings, A_SETTINGS, L"Settings (Ctrl+,)");
    // window controls
    struct { wchar_t g; int a; } wc[3] = { {IC::Min, A_MIN}, {IsZoomed(g_hwnd) ? IC::Restore : IC::Max, A_MAX}, {IC::Close, A_CLOSE} };
    for (int i = 0; i < 3; i++) {
        RectF r = RW(x + 46 * i, 0, 46, TITLE - 6); bool h = IsHot(H_BTN, wc[i].a) || (wc[i].a == A_MAX && G.ncHotMax);
        bool pressed = wc[i].a == A_MAX && G.ncDownMax;
        if (h) D::Fill(r, wc[i].a == A_CLOSE ? 0xC42B1C : 0xFFFFFF, wc[i].a == A_CLOSE ? 1.f : (pressed ? 0.12f : 0.07f));
        D::Icon(wc[i].g, r, h && wc[i].a == A_CLOSE ? 0xFFFFFF : C::text2, 10);
        AddHit(r, H_BTN, wc[i].a);
    }
}

// ================================================================ drawing: sidebar
static void DrawSidebar(float top, float bottom) {
    D::Fill(R(0, top, SIDEBAR, bottom), C::sidebar);
    D::Line(SIDEBAR - 0.5f, top, SIDEBAR - 0.5f, bottom, C::border);
    float y = top + 14;
    D::Text(L"Library", RW(20, y, 150, 18), C::faint, 12, 600); y += 24;
    for (int f = 0; f < 6; f++) {
        int count = 0; for (auto& t : G.list) if (!IsRemoving(t.id) && MatchFilter(t, f)) count++;
        if (f == 5 && count == 0) continue;
        RectF r = RW(10, y, SIDEBAR - 20, 34); bool selF = G.filter == f && G.category.empty() && !G.rssView && G.search.empty(); bool hot = IsHot(H_FILTER, f);
        if (selF) D::FillR(r, 8, C::sel); else if (hot) D::FillR(r, 8, C::hover);
        D::Icon(FilterIcons[f], RW(r.l + 6, r.t, 28, 34), selF ? C::accent : (f == 5 ? C::err : C::text2), 14);
        D::Text(FilterNames[f], RW(r.l + 38, r.t, 120, 34), selF ? C::text : 0xC6CCDA, 13, selF ? 600 : 400);
        if (count) { wchar_t b[16]; swprintf(b, 16, L"%d", count); D::Text(b, RW(r.r - 46, r.t, 36, 34), selF ? C::text2 : C::faint, 12, 500, D::RIGHT); }
        AddHit(r, H_FILTER, f); y += 36;
    }
    // feeds (kept inside LIBRARY so categories still fit at the minimum window height)
    {
        D::Line(22, y + 3.5f, SIDEBAR - 22, y + 3.5f, C::border); y += 8;
        RectF r = RW(10, y, SIDEBAR - 20, 34); bool on = G.rssView, hot = IsHot(H_FILTER, 100);
        if (on) D::FillR(r, 8, C::sel); else if (hot) D::FillR(r, 8, C::hover);
        D::Icon(IC::Feed, RW(r.l + 6, r.t, 28, 34), on ? C::accent : C::text2, 14);
        D::Text(L"RSS", RW(r.l + 38, r.t, 110, 34), on ? C::text : 0xC6CCDA, 13, on ? 600 : 400);
        int fresh = rss::NewMatches(), feeds = (int)rss::Feeds().size(); wchar_t b[16];
        if (fresh) { swprintf(b, 16, L"%d", fresh); float bw = std::max(22.f, D::TextW(b, 11, 700) + 12); RectF pill = RW(r.r - 10 - bw, r.t + 8, bw, 18); D::FillR(pill, 9, C::accent, 0.9f); D::Text(b, pill, 0xFFFFFF, 11, 700, D::CENTER); }
        else if (feeds) { swprintf(b, 16, L"%d", feeds); D::Text(b, RW(r.r - 46, r.t, 36, 34), on ? C::text2 : C::faint, 12, 500, D::RIGHT); }
        AddHit(r, H_FILTER, 100, 0, fresh ? L"New items matched your rules" : L"RSS feeds and auto-download rules"); y += 36;
    }
    std::map<std::wstring, int> cats; for (auto& t : G.list) if (!t.category.empty() && !IsRemoving(t.id)) cats[t.category]++;
    if (!cats.empty()) {
        y += 14; D::Text(L"Categories", RW(20, y, 150, 18), C::faint, 12, 600); y += 24;
        int idx = 0;
        for (auto& kv : cats) {
            if (y > bottom - 230) break;
            RectF r = RW(10, y, SIDEBAR - 20, 32); bool selC = G.category == kv.first && !G.rssView && G.search.empty(); bool hot = IsHot(H_CAT, idx);
            if (selC) D::FillR(r, 8, C::sel); else if (hot) D::FillR(r, 8, C::hover);
            static const UINT32 dots[] = { C::accent, C::seed, C::warn, C::check, 0x4CC9F0, C::err };
            D::Circle(r.l + 20, r.t + 16, 4, dots[idx % 6]);
            D::Text(kv.first, RW(r.l + 38, r.t, 120, 32), selC ? C::text : 0xC6CCDA, 13, selC ? 600 : 400);
            wchar_t b[16]; swprintf(b, 16, L"%d", kv.second); D::Text(b, RW(r.r - 46, r.t, 36, 32), C::faint, 12, 500, D::RIGHT);
            AddHit(r, H_CAT, idx); y += 34; idx++;
        }
    }
    // speed card
    RectF card = RW(12, bottom - 176, SIDEBAR - 24, 164);
    D::FillR(card, 12, C::panel); D::Text(L"Speed", RW(card.l + 14, card.t + 10, 120, 18), C::faint, 12, 600);
    std::wstring d = FormatRate(G.stats.dlRate), u = FormatRate(G.stats.ulRate);
    D::Icon(IC::Down, RW(card.l + 10, card.t + 32, 20, 26), C::accent, 12);
    D::Text(d.empty() ? L"0 B/s" : d, RW(card.l + 30, card.t + 32, 160, 26), C::text, 17, 600);
    D::Icon(IC::Up, RW(card.l + 10, card.t + 58, 20, 22), C::seed, 11);
    D::Text(u.empty() ? L"0 B/s" : u, RW(card.l + 30, card.t + 58, 160, 22), C::text2, 13, 500);
    float mx = 1; size_t n = G.histDl.size(); size_t from = n > 120 ? n - 120 : 0;
    std::vector<float> vd(G.histDl.begin() + from, G.histDl.end()), vu(G.histUl.begin() + std::min(from, G.histUl.size()), G.histUl.end());
    for (float v : vd) mx = std::max(mx, v); for (float v : vu) mx = std::max(mx, v);
    RectF gr = RW(card.l + 12, card.t + 84, card.w() - 24, 36);
    D::Line(gr.l, gr.b, gr.r, gr.b, C::border);
    D::Area(vu, gr, mx * 1.1f, C::seed, true); D::Area(vu, gr, mx * 1.1f, C::seed, false);
    D::Area(vd, gr, mx * 1.1f, C::accent, true); D::Area(vd, gr, mx * 1.1f, C::accent, false);
    bool alt = eng::AltSpeedActive();
    RectF ab = RW(card.l + 10, card.b - 36, card.w() - 20, 28); bool ah = IsHot(H_BTN, A_ALT_SPEED);
    D::FillR(ab, 7, alt ? C::warn : 0xFFFFFF, alt ? 0.16f : (ah ? 0.08f : 0.04f));
    D::Icon(IC::Speed, RW(ab.l + 6, ab.t, 22, 28), alt ? C::warn : C::text2, 13);
    D::Text(alt ? L"Alt speed on" : L"Alt speed", RW(ab.l + 32, ab.t, 120, 28), alt ? C::warn : C::text2, 12, 600);
    if (G.set.schedEnabled) D::Icon(IC::Clock, RW(ab.r - 26, ab.t, 22, 28), C::faint, 11);
    AddHit(ab, H_BTN, A_ALT_SPEED, 0, L"Toggle alternative speed limits (Ctrl+T)");
}

// ================================================================ drawing: list
struct Col { int id; const wchar_t* name; float w; int align; const wchar_t* menu; const wchar_t* tip; };
static const Col kCols[] = {
    {CID_NAME, L"Name", 0, 0, L"Name", L""}, {CID_SIZE, L"Size", 84, 2, L"Size", L""}, {CID_STATUS, L"Status", 150, 0, L"Status", L""},
    {CID_DOWN, L"Down", 92, 2, L"Download speed", L""}, {CID_UP, L"Up", 88, 2, L"Upload speed", L""}, {CID_ETA, L"Left", 78, 2, L"Time left", L""},
    {CID_PEERS, L"Peers", 76, 2, L"Connected seeds \x00B7 peers", L"Seeds \x00B7 peers you are connected to"},
    {CID_SWARM, L"Swarm", 96, 2, L"Seeds \x00B7 peers in swarm", L"Seeds \x00B7 peers in the whole swarm, as reported by trackers"},
    {CID_RATIO, L"Ratio", 62, 2, L"Share ratio", L""}, {CID_UPLOADED, L"Uploaded", 92, 2, L"Uploaded", L"Total uploaded"},
    {CID_AVAIL, L"Copies", 70, 2, L"Availability", L"Distributed copies among connected peers"},
    {CID_CATEGORY, L"Category", 112, 0, L"Category", L""}, {CID_ADDED, L"Added", 118, 2, L"Date added", L""} };
static std::vector<Col> Columns(float avail) {
    std::vector<Col> c; for (auto& k : kCols) if (k.id == CID_NAME || ((G.colMask >> k.id) & 1)) c.push_back(k);
    float fixed = 0; for (auto& x : c) fixed += x.w;
    while (c.size() > 1 && avail - fixed < 260) { fixed -= c.back().w; c.pop_back(); }
    c[0].w = std::max(200.f, avail - fixed);
    return c;
}
static std::wstring ShortDate(int64_t unix) {
    if (unix <= 0) return L"\x2014";
    FILETIME ft; ULARGE_INTEGER u; u.QuadPart = ((uint64_t)unix + 11644473600ULL) * 10000000ULL; ft.dwLowDateTime = u.LowPart; ft.dwHighDateTime = u.HighPart;
    FILETIME lf; FileTimeToLocalFileTime(&ft, &lf); SYSTEMTIME st; FileTimeToSystemTime(&lf, &st);
    static const wchar_t* mon[] = { L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun", L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec" };
    wchar_t b[48]; swprintf(b, 48, L"%d %ls %d", st.wDay, mon[(st.wMonth + 11) % 12], st.wYear); return b;
}
float* ScrollVar(int which) { return which == 0 ? &G.listScroll : which == 1 ? &G.detailScroll : &G.rssScroll; }
void DrawVScroll(int which, const RectF& track, float contentH, float scroll) {
    if (which < 0 || which > 2) return;
    G.sbTrack[which] = track; G.sbContent[which] = contentH;
    float h = track.h(); if (contentH <= h || h <= 0) return;
    float maxS = contentH - h, th = std::max(30.f, h * h / contentH), ty = track.t + (h - th) * std::max(0.f, std::min(1.f, scroll / maxS));
    bool hot = IsHot(H_SCROLL, which) || G.dragScroll == which + 1; float bw = hot ? 6.f : 4.f;
    D::FillR(RW(track.r - 4 - bw, ty, bw, th), bw / 2, 0xFFFFFF, hot ? 0.35f : 0.16f);
    AddHit(track, H_SCROLL, which);
}
static void ColumnMenu(int x, int y) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING | MF_CHECKED | MF_GRAYED, 3000, L"Name");
    for (auto& k : kCols) if (k.id != CID_NAME) AppendMenuW(m, MF_STRING | (((G.colMask >> k.id) & 1) ? MF_CHECKED : 0), 3000 + k.id, k.menu);
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 3099, L"Reset to default columns");
    POINT p = {x, y}; ClientToScreen(g_hwnd, &p);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, g_hwnd, nullptr);
    DestroyMenu(m);
    if (cmd == 3099) G.colMask = DEFAULT_COLS;
    else if (cmd > 3000 && cmd < 3000 + CID_COUNT) G.colMask ^= 1u << (cmd - 3000);
    else return;
    G.colMask |= 1u << CID_NAME;
    if (G.sortCol > 0 && !((G.colMask >> G.sortCol) & 1)) { G.sortCol = -1; G.sortDesc = false; } // sorted column was hidden
    RebuildView(); SaveWindow(); Invalidate();
}

static UINT32 Lighten(UINT32 c) { UINT32 r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255; r += (255 - r) / 6; g += (255 - g) / 6; b += (255 - b) / 6; return (r << 16) | (g << 8) | b; }
static void DrawProgress(const RectF& r, float p, UINT32 col, bool dim) {
    D::FillR(r, r.h() / 2, C::track);
    if (p > 0) { RectF f = R(r.l, r.t, r.l + std::max(r.h(), r.w() * std::min(1.f, p)), r.b); if (dim) D::FillR(f, r.h() / 2, C::paused, 0.6f); else D::GradR(f, r.h() / 2, col, Lighten(col)); }
}
std::wstring DateStr(int64_t unix) {
    if (unix <= 0) return L"\x2014";
    FILETIME ft; ULARGE_INTEGER u; u.QuadPart = ((uint64_t)unix + 11644473600ULL) * 10000000ULL; ft.dwLowDateTime = u.LowPart; ft.dwHighDateTime = u.HighPart;
    FILETIME lf; FileTimeToLocalFileTime(&ft, &lf); SYSTEMTIME st; FileTimeToSystemTime(&lf, &st);
    static const wchar_t* mon[] = { L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun", L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec" };
    wchar_t b[64]; swprintf(b, 64, L"%d %ls %d, %02d:%02d", st.wDay, mon[(st.wMonth + 11) % 12], st.wYear, st.wHour, st.wMinute); return b;
}

static void DrawEmpty(const RectF& area) {
    float cx = (area.l + area.r) / 2, cy = (area.t + area.b) / 2 - 20;
    bool none = G.list.empty();
    if (none) {
        D::Logo(RW(cx - 28, cy - 90, 56, 56));
        D::Text(L"Drop a .torrent file or paste a magnet link", RW(area.l, cy - 22, area.w(), 28), C::text, 17, 600, D::CENTER);
        D::Text(L"BITTI picks up links from your clipboard automatically. Everything stays on your PC.", RW(area.l, cy + 6, area.w(), 22), C::text2, 13, 400, D::CENTER);
        RectF b1 = RW(cx - 158, cy + 44, 150, 36), b2 = RW(cx + 8, cy + 44, 150, 36);
        bool h1 = IsHot(H_BTN, A_OPEN_FILE), h2 = IsHot(H_BTN, A_ADD_MAGNET);
        D::GradR(b1, 9, C::accent, h1 ? 0x6E8CFF : C::accent); D::Icon(IC::Folder, RW(b1.l + 12, b1.t, 22, 36), 0xFFFFFF, 13); D::Text(L"Open file", RW(b1.l + 38, b1.t, 100, 36), 0xFFFFFF, 13, 600);
        D::FillR(b2, 9, h2 ? C::raised : C::panel); D::StrokeR(b2, 9, C::border2); D::Icon(IC::Link, RW(b2.l + 12, b2.t, 22, 36), C::text, 13); D::Text(L"Paste magnet", RW(b2.l + 38, b2.t, 110, 36), C::text, 13, 600);
        AddHit(b1, H_BTN, A_OPEN_FILE); AddHit(b2, H_BTN, A_ADD_MAGNET);
        D::Text(L"Ctrl+O  open    \x00B7    Ctrl+V  paste    \x00B7    Ctrl+N  create    \x00B7    ?  all shortcuts", RW(area.l, cy + 98, area.w(), 20), C::faint, 12, 400, D::CENTER);
    } else {
        static const wchar_t* msg[] = { L"Nothing matches", L"Nothing downloading right now", L"Nothing seeding yet", L"No completed torrents yet", L"Nothing paused", L"No errors \x2014 all good" };
        D::Icon(G.search.empty() ? FilterIcons[G.filter] : IC::Search, RW(cx - 30, cy - 50, 60, 40), C::faint, 26);
        D::Text(G.search.empty() ? msg[G.filter] : L"No torrent matches “" + G.search + L"”", RW(area.l, cy, area.w(), 26), C::text2, 15, 500, D::CENTER);
    }
}

// ================================================================ list row model (matches the Android app's rows)
static std::wstring AnyW(const std::wstring& x) { return x; }
static std::wstring AnyW(const std::string& x) { return FromUtf8(x); }
// the engine may add a "why no peers" text to TorrentSnap; read it only if the member exists (detected at compile time)
template<class T> static auto ReasonA(const T& t, int) -> decltype(AnyW(t.noPeersReason)) { return AnyW(t.noPeersReason); }
template<class T> static std::wstring ReasonA(const T&, long) { return L""; }
template<class T> static auto ReasonB(const T& t, int) -> decltype(AnyW(t.noPeerReason)) { return AnyW(t.noPeerReason); }
template<class T> static std::wstring ReasonB(const T&, long) { return L""; }
static std::wstring ExtNoPeersReason(const TorrentSnap& t) { std::wstring r = ReasonA(t, 0); if (r.empty()) r = ReasonB(t, 0); return r; }

static std::wstring RowSize(int64_t b) {
    wchar_t buf[48]; double d = (double)b;
    if (b < 1024) swprintf(buf, 48, L"%lld B", (long long)b);
    else if (b < 1024LL * 1024) swprintf(buf, 48, L"%.0f KB", d / 1024.0);
    else if (b < 1024LL * 1024 * 1024) { double m = d / 1048576.0; swprintf(buf, 48, m >= 100 ? L"%.0f MB" : L"%.1f MB", m); }
    else if (b < 1024LL * 1024 * 1024 * 1024) swprintf(buf, 48, L"%.2f GB", d / 1073741824.0);
    else swprintf(buf, 48, L"%.2f TB", d / 1099511627776.0);
    return buf;
}
static std::wstring RowRate(double r) { return r < 1 ? L"0 KB/s" : RowSize((int64_t)r) + L"/s"; }
static std::wstring CountWord(int n, const wchar_t* one, const wchar_t* many) { return std::to_wstring(n) + L" " + (n == 1 ? one : many); }
struct RowInfo { std::wstring l1, l2; bool map = false; UINT32 l2c = C::text2, barCol = C::dl; bool barDim = false; };
static RowInfo MakeRow(const TorrentSnap& t, bool complete, const std::wstring& status) {
    RowInfo r; std::wstring sep = L" \x00B7 ";
    std::wstring sizes = t.hasMeta ? RowSize(t.wantedDone) + L" of " + RowSize(t.wantedSize) : L"Waiting for metadata";
    std::wstring peers = CountWord(t.seeds, L"seed", L"seeds") + sep + CountWord(t.peers, L"peer", L"peers");
    bool live = t.state == TS_DOWNLOADING || t.state == TS_METADATA; r.map = !complete && !t.map.empty();
    if (t.moving) { r.l1 = status; r.barCol = C::check; return r; }
    if (t.state == TS_ERROR) { // reason in red, words as well as colour
        r.barCol = C::err; r.l1 = sizes + sep + L"Error";
        r.l2 = t.error.empty() ? L"Error \x2014 select the torrent for details, or press Fix" : L"Error: " + t.error; r.l2c = C::err; return r;
    }
    if (!t.waitWhy.empty()) { r.barDim = true; r.l1 = sizes; r.l2 = t.waitWhy; r.l2c = C::warn; return r; }
    if (t.reality >= 3 && t.state == TS_PAUSED) { r.barDim = true; r.l1 = sizes + sep + L"Stopped"; r.l2 = t.realityText + L" Resume only if you trust it."; r.l2c = C::err; return r; }
    if (complete) {
        r.barCol = C::seed; r.barDim = false;
        std::wstring tot = RowSize(t.wantedSize);
        if (t.state == TS_SEEDING) {
            r.l1 = tot + sep + L"Seeding"; if (t.ulRate >= 1) r.l1 += sep + L"\x2191 " + RowRate(t.ulRate);
            wchar_t rb[24]; swprintf(rb, 24, L"%.2f", t.ratio); r.l1 += sep + L"Ratio " + rb; // ratio only while seeding
            r.l2 = peers;
        } else {
            r.l1 = tot + sep + status; // "Completed" / "Seeding paused"
            if (t.completedTime) r.l2 = L"Finished " + DateStr(t.completedTime);
        }
        if (!t.category.empty()) r.l2 += (r.l2.empty() ? L"" : sep) + t.category;
        return r;
    }
    if (t.state == TS_PAUSED) { r.barDim = true; r.l1 = sizes + sep + L"Paused"; return r; }
    if (t.state == TS_QUEUED) { r.barDim = true; r.l1 = sizes + sep + status; return r; }
    if (t.state == TS_CHECKING) { r.barCol = C::check; r.l1 = sizes + sep + status; return r; }
    // downloading / fetching metadata
    r.l1 = sizes;
    if (t.state == TS_METADATA) r.l1 += sep + status; else if (t.dlRate >= 1) {
        r.l1 += sep + L"\x2193 " + RowRate(t.dlRate); if (t.eta >= 0 && t.eta < 86400LL * 100) r.l1 += sep + FormatEta(t.eta) + L" left";
    } else r.l1 += sep + status;
    if (t.peers + t.seeds > 0) {
        if (t.missNobody > 0 && t.reach >= 0) { wchar_t fb[96]; swprintf(fb, 96, L"Can reach %.1f%%. %d %ls with nobody here", floor(t.reach * 1000) / 10, t.missNobody, t.missNobody == 1 ? L"piece is" : L"pieces are"); r.l2 = fb; r.l2c = C::warn; }
        else if (t.dlRate < 1 && live) { r.l2 = L"Stalled \x2014 connected to " + peers + L", but no data is arriving"; r.l2c = C::warn; }
        else if (t.reality == 2) { r.l2 = t.realityText; r.l2c = C::warn; }
        else r.l2 = t.reach >= 1 ? peers + sep + L"can finish" : peers;
    } else { // no peers: say why, in words
        std::wstring why = ExtNoPeersReason(t);
        if (why.empty()) {
            if (t.knownPeers > 0) why = L"No connections yet \x2014 trying " + CountWord(t.knownPeers, L"known peer", L"known peers");
            else if (t.trackersTotal > 0 && t.trackersWorking == 0 && G.stats.dhtNodes == 0) why = L"No peers found \x2014 trackers and DHT are not responding yet";
            else if (t.isPrivate && t.trackersWorking == 0) why = L"No peers found \x2014 the private tracker is not responding";
            else why = L"No peers found yet \x2014 searching trackers, DHT and the local network";
        }
        r.l2 = why; r.l2c = C::warn;
    }
    return r;
}

static void DrawList(const RectF& area) {
    D::Fill(area, C::list);
    std::vector<Col> cols = Columns(area.w() - 24);
    // header
    RectF hr = RW(area.l, area.t, area.w(), HEAD);
    D::Line(area.l, hr.b - 0.5f, area.r, hr.b - 0.5f, C::border);
    float x = area.l + 12;
    for (size_t i = 0; i < cols.size(); i++) {
        int id = cols[i].id; RectF c = RW(x, hr.t, cols[i].w, HEAD); bool hot = IsHot(H_HEAD, id);
        std::wstring label = cols[i].name; if (G.sortCol == id) label += G.sortDesc ? L" \x2193" : L" \x2191";
        D::Text(label, (i == 0 ? c.inset(32, 0) : c.inset(8, 0)), hot || G.sortCol == id ? C::text2 : C::faint, 11, 600, cols[i].align == 2 ? D::RIGHT : D::LEFT);
        std::wstring tip = cols[i].tip; if (tip.empty() && i == 0) tip = L"Click to sort \x00B7 right-click to choose columns";
        AddHit(c, H_HEAD, id, 0, tip); x += cols[i].w;
    }
    RectF body = R(area.l, hr.b, area.r, area.b);
    G.listTop = body.t; G.listBottom = body.b;
    if (G.view.empty()) { DrawEmpty(body); return; }
    float total = G.view.size() * ROW; G.listContentH = total;
    float maxScroll = std::max(0.f, total - body.h()); G.listScroll = std::max(0.f, std::min(G.listScroll, maxScroll));
    D::PushClip(body);
    int first = (int)(G.listScroll / ROW); unsigned long long now = GetTickCount64();
    for (int vi = first; vi < (int)G.view.size(); vi++) {
        float y = body.t + vi * ROW - G.listScroll; if (y > body.b) break;
        const TorrentSnap& t = G.list[G.view[vi]];
        RectF row = RW(area.l + 6, y + 2, area.w() - 12, ROW - 4);
        bool selected = G.sel.count(t.id) > 0, hot = IsHot(H_ROW, t.id);
        if (selected) { D::FillR(row, 8, C::sel); }
        else if (hot) D::FillR(row, 8, C::hover);
        auto fl = G.flash.find(t.id); if (fl != G.flash.end()) { float a = 1.f - (now - fl->second) / 1500.f; if (a > 0) D::FillR(row, 8, C::seed, 0.18f * a); } // pruned by the animation timer
        if (G.focus == t.id && G.kbdNav && GetFocus() == g_hwnd && !ModalActive()) D::StrokeR(row, 8, C::accent, 1.f, 0.6f); // keyboard focus ring
        if (Isect(row, body).h() > 0) AddHit(Isect(row, body), H_ROW, t.id);
        UINT32 sc; std::wstring st = StateText(t, &sc);
        float cx = area.l + 12;
        // name cell (Android-parity: title, bar + percent, detail line, small grey peers/reason line)
        RectF ib = RW(cx + 2, y + 14, 28, 28);
        D::FillR(ib, 8, sc, 0.14f); D::Icon(StateGlyph(t), ib, sc, 13);
        float nameW = cols[0].w - 48;
        float p = G.anim.count(t.id) ? G.anim[t.id] : (float)t.progress;
        bool complete = t.hasMeta && t.progress >= 1 && t.state != TS_CHECKING;
        RowInfo ri = MakeRow(t, complete, st);
        D::Text(t.name, RW(cx + 40, y + 8, nameW, 20), C::text, 13.5f, 600);
        float bw = std::max(60.f, nameW - 60);
        if (ri.map) D::PieceBar(RW(cx + 40, y + 31, bw, 8), t.map, ri.barCol, ri.barDim); else DrawProgress(RW(cx + 40, y + 33, bw, 4), complete ? 1.f : p, ri.barCol, ri.barDim);
        wchar_t pb[16]; swprintf(pb, 16, L"%.0f%%", (complete ? 1.f : p) * 100);
        D::Text(pb, RW(cx + 40 + bw + 6, y + 27, 48, 16), complete ? C::seed : C::text2, 11.5f, 600, D::RIGHT);
        D::Text(ri.l1, RW(cx + 40, y + 42, nameW, 16), C::text2, 12, 400);
        if (!ri.l2.empty()) D::Text(ri.l2, RW(cx + 40, y + 59, nameW, 15), ri.l2c, 11, ri.l2c == C::text2 ? 400 : 500, D::LEFT, ri.l2c == C::text2 ? 0.75f : 1.f);
        cx += cols[0].w;
        for (size_t i = 1; i < cols.size(); i++) {
            const Col& k = cols[i];
            auto txt = [&](const std::wstring& s, UINT32 c, int weight = 400) { D::Text(s, RW(cx + 8, y, k.w - 16, ROW), c, 12.5f, weight, k.align == 2 ? D::RIGHT : D::LEFT); };
            switch (k.id) {
            case CID_SIZE: txt(t.hasMeta ? FormatSize(t.wantedSize) : L"\x2014", C::text2); break;
            case CID_STATUS: {
                D::Circle(cx + 12, y + ROW / 2, 3.5f, sc);
                std::wstring stx = st; if (t.state == TS_METADATA && t.checkProgress > 0) { wchar_t b[16]; swprintf(b, 16, L" %.0f%%", t.checkProgress * 100); stx += b; }
                float pillW = 0;
                if (t.state == TS_ERROR) { // one-click repair: verify the data, then carry on
                    pillW = 46; RectF pill = RW(cx + k.w - pillW - 8, y + ROW / 2 - 11, pillW, 22); bool ph = IsHot(H_FIX, t.id);
                    AddHit(Isect(RW(cx, y + 2, k.w - pillW - 10, ROW - 4), body), H_ROW, t.id, 1, t.error.empty() ? L"Error" : t.error);
                    D::FillR(pill, 11, C::err, ph ? 0.34f : 0.18f); D::StrokeR(pill, 11, C::err, 1, ph ? 0.8f : 0.45f);
                    D::Text(L"Fix", pill, ph ? 0xFFFFFF : C::err, 11.5f, 700, D::CENTER);
                    AddHit(Isect(pill, body), H_FIX, t.id, 0, L"Verify the data and resume");
                }
                D::Text(stx, RW(cx + 22, y, k.w - 26 - (pillW ? pillW + 10 : 0), ROW), sc == C::text2 ? C::text2 : sc, 12.5f, 500);
            } break;
            case CID_DOWN: { std::wstring dr = FormatRate(t.dlRate); txt(dr.empty() ? L"\x2014" : dr, dr.empty() ? C::faint : C::accent, dr.empty() ? 400 : 600); } break;
            case CID_UP: { std::wstring ur = FormatRate(t.ulRate); txt(ur.empty() ? L"\x2014" : ur, ur.empty() ? C::faint : C::seed, ur.empty() ? 400 : 600); } break;
            case CID_ETA: txt((t.eta >= 0 && !complete) ? FormatEta(t.eta) : L"\x2014", t.eta >= 0 ? C::text2 : C::faint); break;
            case CID_PEERS: { wchar_t pb[32]; swprintf(pb, 32, L"%d \x00B7 %d", t.seeds, t.peers); txt(t.seeds + t.peers ? pb : L"\x2014", t.seeds + t.peers ? C::text2 : C::faint); } break;
            case CID_SWARM: {
                wchar_t pb[48]; bool any = t.swarmSeeds >= 0 || t.swarmPeers >= 0;
                swprintf(pb, 48, L"%ls \x00B7 %ls", t.swarmSeeds >= 0 ? std::to_wstring(t.swarmSeeds).c_str() : L"?", t.swarmPeers >= 0 ? std::to_wstring(t.swarmPeers).c_str() : L"?");
                txt(any ? pb : L"\x2014", any ? C::text2 : C::faint);
            } break;
            case CID_RATIO: { wchar_t rb[16]; swprintf(rb, 16, L"%.2f", t.ratio); txt(rb, t.ratio >= 1 ? C::seed : C::text2); } break;
            case CID_UPLOADED: txt(t.uploaded > 0 ? FormatSize(t.uploaded) : L"\x2014", t.uploaded > 0 ? C::text2 : C::faint); break;
            case CID_AVAIL: { wchar_t ab[16]; swprintf(ab, 16, L"%.2f", t.availability); bool known = t.hasMeta && t.state != TS_PAUSED && t.state != TS_DONE && t.state != TS_QUEUED; txt(known ? ab : L"\x2014", !known ? C::faint : (t.availability >= 1 ? C::text2 : C::warn)); } break;
            case CID_CATEGORY: txt(t.category.empty() ? L"\x2014" : t.category, t.category.empty() ? C::faint : C::text2); break;
            case CID_ADDED: txt(ShortDate(t.addedTime), C::text2); break;
            }
            cx += k.w;
        }
    }
    D::PopClip();
    if (maxScroll > 0) DrawVScroll(0, RW(area.r - 12, body.t, 12, body.h()), total, G.listScroll);
}

// ================================================================ drawing: details
static void InfoRow(float x, float y, float w, const std::wstring& k, const std::wstring& v, UINT32 vc = C::text, int link = 0) {
    D::Text(k, RW(x, y, 120, 22), C::faint, 12);
    bool hot = link && IsHot(H_LINK, link);
    D::Text(v, RW(x + 124, y, w - 128, 22), hot ? C::accent : vc, 12.5f, link ? 500 : 400);
    if (link) AddHit(RW(x + 124, y, std::min(w - 128, D::TextW(v, 12.5f, 500) + 4), 22), H_LINK, link);
}
static void TableHead(float x, float y, const std::vector<std::pair<std::wstring, float>>& cols, const std::vector<int>& align) {
    float cx = x; for (size_t i = 0; i < cols.size(); i++) { D::Text(cols[i].first, RW(cx + 6, y, cols[i].second - 12, 26), C::faint, 11, 600, align[i] == 2 ? D::RIGHT : D::LEFT); cx += cols[i].second; }
}

static void DrawDetails(const RectF& area) {
    D::Fill(area, C::canvas);
    D::Line(area.l, area.t + 0.5f, area.r, area.t + 0.5f, C::border);
    AddHit(RW(area.l, area.t - 3, area.w(), 7), H_SPLIT, 0);
    static const wchar_t* tabs[] = { L"Overview", L"Files", L"Peers", L"Trackers", L"Pieces", L"Speed" };
    float x = area.l + 18;
    for (int i = 0; i < 6; i++) {
        float w = D::TextW(tabs[i], 13, 600) + 24; RectF r = RW(x, area.t + 4, w, TABS - 4); bool act = G.tab == i, hot = IsHot(H_TAB, i);
        D::Text(tabs[i], r, act ? C::text : (hot ? C::text2 : C::faint), 13, 600, D::CENTER);
        if (act) D::FillR(RW(r.l + 10, r.b - 3, r.w() - 20, 2.5f), 1.2f, C::accent);
        AddHit(r, H_TAB, i); x += w + 2;
    }
    const TorrentSnap* t = FindSnap(G.detailId);
    if (t) D::Text(t->name, RW(x + 20, area.t + 4, area.r - x - 70, TABS - 4), C::faint, 12, 400, D::RIGHT);
    DrawButtonIcon(RW(area.r - 42, area.t + 9, 28, 26), IC::ChevDown, A_TOGGLE_DETAILS, L"Hide details (Ctrl+D)");
    RectF body = R(area.l, area.t + TABS, area.r, area.b);
    G.detailTop = body.t; G.detailBottom = body.b;
    D::Line(area.l, body.t - 0.5f, area.r, body.t - 0.5f, C::border, 1, 0.6f);
    if (!t) { D::Text(L"Select a torrent to see its details", body, C::faint, 13, 400, D::CENTER); return; }
    D::PushClip(body);
    float y0 = body.t + 14 - G.detailScroll, L = body.l + 18, W = body.w() - 36; float contentH = 0;
    if (G.tab == 0) {
        std::wstring ratio; { wchar_t b[32]; swprintf(b, 32, L"%.2f", t->ratio); ratio = b; }
        wchar_t av[32]; swprintf(av, 32, L"%.2f", t->availability);
        struct { std::wstring l, v, s; UINT32 c; } cards[6] = {
            {L"Downloaded", FormatSize(std::max<int64_t>(t->downloaded, t->completedBytes)), FormatRate(t->dlRate), C::text}, {L"Uploaded", FormatSize(t->uploaded), FormatRate(t->ulRate), C::text},
            {L"Ratio", ratio, t->ratio >= 1 ? L"Giving back" : L"", t->ratio >= 1 ? C::seed : C::text}, {L"Copies in reach", t->hasMeta ? av : L"\x2014", L"", t->availability >= 1 || !t->hasMeta ? C::text : C::warn},
            {L"Time left", t->eta >= 0 ? FormatEta(t->eta) : L"\x2014", L"", C::text}, {L"Active", FormatEta(t->activeSecs), L"", C::text} };
        bool open = t->hasMeta && t->progress < 1 && !t->map.empty(); float y = y0;
        if (open) { // the finish line: what is here, what is on its way, what nobody has
            D::PieceBar(RW(L, y, W, 20), t->map, C::dl, t->state != TS_DOWNLOADING); y += 30;
            std::wstring ft = !t->waitWhy.empty() ? t->waitWhy + L"." : t->state == TS_DOWNLOADING ? (t->finishText.empty() ? L"No peer is connected yet, so it is not known whether this can finish." : t->finishText) : L"Paused. Resume to see whether connected peers can finish this.";
            bool bad = t->missNobody > 0 || !t->waitWhy.empty(); D::Circle(L + 5, y + 10, 4, bad ? C::warn : t->reach >= 1 ? C::seed : C::faint); D::Text(ft, RW(L + 18, y, W - 18, 20), bad ? C::warn : C::text, 13.5f, 600); y += 34;
        }
        if (t->reality >= 2) { D::Icon(IC::Warning, RW(L - 2, y, 18, 20), t->reality >= 3 ? C::err : C::warn, 13); D::Text(t->realityText, RW(L + 20, y, W - 20, 20), t->reality >= 3 ? C::err : C::warn, 13, 600); y += 30; }
        float sw = W / 6; for (int i = 0; i < 6; i++) { float sx = L + i * sw; D::Text(cards[i].l, RW(sx, y, sw - 8, 16), C::faint, 12); D::Text(cards[i].v, RW(sx, y + 17, sw - 8, 26), cards[i].c, 18, 600); D::Text(cards[i].s, RW(sx, y + 43, sw - 8, 16), C::text2, 12); }
        y += 70;
        { // speed over the last two minutes, and beside it the measured reason it is not faster
            bool doc = t->state == TS_DOWNLOADING && t->progress < 1; float gw = doc && W > 640 ? W * 0.56f : W;
            std::vector<float> sd, su; SparkGet(t->id, sd, su); RectF card = RW(L, y, gw, 112); D::FillR(card, 12, C::panel);
            float peakD = 0, peakU = 0; for (float v : sd) peakD = std::max(peakD, v); for (float v : su) peakU = std::max(peakU, v);
            float mx = std::max(1024.f, std::max(peakD, peakU)) * 1.15f; std::wstring dn = FormatRate(t->dlRate), up = FormatRate(t->ulRate), pk = FormatRate(peakD);
            D::Text(L"Speed, last 2 minutes", RW(card.l + 14, card.t + 10, 180, 18), C::faint, 12, 600);
            D::Text(L"\x2193 " + (dn.empty() ? L"0 B/s" : dn) + L"   \x2191 " + (up.empty() ? L"0 B/s" : up) + (pk.empty() || gw < 460 ? L"" : L"   best " + pk), RW(card.l + 190, card.t + 9, card.w() - 204, 20), C::text2, 12, 500, D::RIGHT);
            RectF gr = RW(card.l + 14, card.t + 38, card.w() - 28, card.h() - 50); D::Line(gr.l, gr.b, gr.r, gr.b, C::border);
            if (peakD <= 0 && peakU <= 0) D::Text(L"No transfer in the last two minutes", gr, C::faint, 12, 400, D::CENTER);
            else { D::Area(su, gr, mx, C::seed, true); D::Area(su, gr, mx, C::seed, false); D::Area(sd, gr, mx, C::dl, true); D::Area(sd, gr, mx, C::dl, false); }
            if (doc && W > 640) {
                RectF dc = R(card.r + 12, card.t, L + W, card.b); D::FillR(dc, 12, C::panel); D::Text(L"Why not faster?", RW(dc.l + 14, dc.t + 10, dc.w() - 28, 18), C::faint, 12, 600);
                SpeedDoctor d; eng::GetSpeedDoctor(t->id, d); float bx = dc.l + 14, bw = dc.w() - 28; D::FillR(RW(bx, dc.t + 38, bw, 6), 3, C::track);
                int sum = 0; for (auto& q : d.shares) sum += q.second; for (auto& q : d.shares) { float qw = bw * q.second / std::max(1, sum); UINT32 qc = q.first == "limit" || q.first == "disk" ? C::warn : q.first == "remote" ? C::dl : q.first == "choked" ? C::check : C::faint; if (qw > 2) D::FillR(RW(bx, dc.t + 38, qw - 1.5f, 6), 3, qc); bx += qw; }
                D::Text(d.text, RW(dc.l + 14, dc.t + 52, dc.w() - 28, 54), C::text, 12.5f, 400, D::LEFT, 1.f, true);
            }
            y += 124;
        }
        if (!t->diary.empty()) { D::Icon(IC::Clock, RW(L - 2, y, 18, 20), C::text2, 13); D::Text(t->diary, RW(L + 20, y, W - 20, 20), C::text2, 13); y += 30; }
        float half = W / 2 - 10;
        wchar_t pcs[96]; swprintf(pcs, 96, L"%d \x00D7 %ls  (have %d)", t->numPieces, FormatSize(t->pieceLen).c_str(), t->havePieces);
        InfoRow(L, y, half, L"Saved to", t->savePath, C::text, 1);
        InfoRow(L + half + 20, y, half, L"Info-hash", t->hashHex, C::text, 2); y += 24;
        InfoRow(L, y, half, L"Size", t->hasMeta ? FormatSize(t->wantedSize) + (t->wantedSize != t->totalSize ? L" selected of " + FormatSize(t->totalSize) : L"") : L"Waiting for metadata");
        InfoRow(L + half + 20, y, half, L"Pieces", t->hasMeta ? pcs : L"\x2014"); y += 24;
        InfoRow(L, y, half, L"Added", DateStr(t->addedTime));
        InfoRow(L + half + 20, y, half, L"Completed", DateStr(t->completedTime)); y += 24;
        UINT32 sc; std::wstring st = StateText(*t, &sc);
        InfoRow(L, y, half, L"Status", t->error.empty() ? st : t->error, t->error.empty() ? sc : C::err);
        std::wstring opts = std::wstring(t->isPrivate ? L"Private" : L"Public") + (t->sequential ? L" \x00B7 sequential" : L"") + (t->superNow ? L" \x00B7 super seeding" : L"") + (t->forceStart ? L" \x00B7 forced" : L"");
        if (t->dlLimit || t->ulLimit) { wchar_t b[64]; swprintf(b, 64, L" \x00B7 limit \x2193%d \x2191%d KB/s", t->dlLimit, t->ulLimit); opts += b; }
        InfoRow(L + half + 20, y, half, L"Mode", opts); y += 24;
        { wchar_t src[256]; swprintf(src, 256, L"%d of %d trackers working \x00B7 %d peers known, %d tried%ls \x00B7 DHT %d nodes%ls",
              t->trackersWorking, t->trackersTotal, t->knownPeers, t->triedPeers, t->webSeeds ? (L" \x00B7 " + std::to_wstring(t->webSeeds) + L" web seed" + (t->webSeeds == 1 ? L"" : L"s")).c_str() : L"",
              G.stats.dhtNodes, t->connectable || G.stats.portStatus == L"Reachable" ? L" \x00B7 port reachable" : L" \x00B7 port not reachable yet");
          InfoRow(L, y, W, L"Sources", src, (t->trackersWorking == 0 && t->knownPeers == 0 && t->hasMeta) ? C::warn : C::text); y += 24; }
        if (!t->category.empty() || !t->createdBy.empty()) { InfoRow(L, y, half, L"Category", t->category.empty() ? L"\x2014" : t->category); InfoRow(L + half + 20, y, half, L"Created by", t->createdBy.empty() ? L"\x2014" : t->createdBy); y += 24; }
        if (!t->comment.empty()) { InfoRow(L, y, W, L"Comment", t->comment); y += 24; }
        contentH = y - y0 + 20;
    } else if (G.tab == 1) {
        std::vector<std::pair<std::wstring, float>> cols = { {L"", 34}, {L"Name", std::max(200.f, W - 34 - 90 - 220 - 90)}, {L"Size", 90}, {L"Progress", 220}, {L"Priority", 90} };
        TableHead(L, y0 - 6, cols, {0, 0, 2, 0, 0}); float y = y0 + 22;
        if (G.files.empty()) D::Text(t->hasMeta ? L"No files" : L"The file list appears as soon as metadata arrives from peers", RW(L, y + 10, W, 24), C::faint, 13);
        int first = std::max(0, (int)((body.t - y) / 30) - 1);
        for (int i = first; i < (int)G.files.size(); i++) {
            float ry = y + i * 30; if (ry > body.b) break; if (ry + 30 < body.t) continue;
            const FileSnap& f = G.files[i]; RectF row = RW(L - 6, ry, W + 12, 30);
            if (IsHot(H_FILEROW, i) || IsHot(H_FILECHK, i) || IsHot(H_FILEPRIO, i)) D::FillR(row, 6, C::hover);
            AddHit(row, H_FILEROW, i);
            RectF cb = RW(L + 8, ry + 7, 16, 16); bool on = f.prio > 0;
            if (on) { D::FillR(cb, 4, C::accent); D::Icon(IC::Check, cb, 0xFFFFFF, 10); } else D::StrokeR(cb, 4, C::border2, 1.5f);
            AddHit(RW(L, ry, 32, 30), H_FILECHK, i);
            float cx = L + 34;
            size_t sl = f.path.find_last_of(L'\\'); std::wstring nm = sl == std::wstring::npos ? f.path : f.path.substr(sl + 1), dir = sl == std::wstring::npos ? L"" : f.path.substr(0, sl + 1);
            float dw = std::min(D::TextW(dir, 12.5f), cols[1].second * 0.45f);
            if (!dir.empty()) D::Text(dir, RW(cx + 6, ry, dw, 30), C::faint, 12.5f);
            float vw = 0; if (on && f.verdict == 3) { std::wstring vt = std::to_wstring(f.missing) + (f.missing == 1 ? L" piece with nobody" : L" pieces with nobody"); vw = D::TextW(vt, 12, 600) + 14; D::Text(vt, RW(cx + cols[1].second - vw, ry, vw, 30), C::warn, 12, 600); }
            D::Text(nm, RW(cx + 6 + dw, ry, cols[1].second - 12 - dw - vw, 30), on ? C::text : C::faint, 12.5f, 500); cx += cols[1].second;
            D::Text(FormatSize(f.size), RW(cx + 6, ry, cols[2].second - 12, 30), C::text2, 12.5f, 400, D::RIGHT); cx += cols[2].second;
            float pr = f.size ? (float)f.done / f.size : 1.f;
            DrawProgress(RW(cx + 10, ry + 13, cols[3].second - 74, 4), pr, pr >= 1 ? C::seed : on && f.verdict == 3 ? C::warn : C::dl, !on);
            wchar_t pb[16]; swprintf(pb, 16, L"%.0f%%", pr * 100); D::Text(pb, RW(cx + cols[3].second - 58, ry, 50, 30), C::text2, 12, 500, D::RIGHT); cx += cols[3].second;
            const wchar_t* pn = f.prio == 0 ? L"Skip" : f.prio >= 2 ? L"High" : L"Normal";
            RectF pc = RW(cx + 6, ry + 5, 72, 20);
            D::FillR(pc, 10, f.prio >= 2 ? C::warn : (f.prio == 0 ? C::paused : C::accent), 0.15f);
            D::Text(pn, pc, f.prio >= 2 ? C::warn : (f.prio == 0 ? C::paused : C::accent), 11.5f, 600, D::CENTER);
            AddHit(pc, H_FILEPRIO, i, 0, L"Click to change priority");
        }
        contentH = 22 + G.files.size() * 30 + 30;
    } else if (G.tab == 2) {
        std::vector<std::pair<std::wstring, float>> cols = { {L"Address", 170}, {L"Client", std::max(150.f, W - 170 - 70 - 140 - 90 * 4)}, {L"Flags", 70}, {L"Progress", 140}, {L"Down", 90}, {L"Up", 90}, {L"Received", 90}, {L"Sent", 90} };
        TableHead(L, y0 - 6, cols, {0, 0, 0, 0, 2, 2, 2, 2}); float y = y0 + 22;
        if (G.peers.empty()) D::Text(t->state == TS_PAUSED ? L"Paused \x2014 no connections" : L"Looking for peers via trackers, DHT and peer exchange\x2026", RW(L, y + 10, W, 24), C::faint, 13);
        for (size_t i = 0; i < G.peers.size(); i++) {
            float ry = y + i * 28; if (ry > body.b) break; if (ry + 28 < body.t) continue;
            const PeerSnap& p = G.peers[i]; float cx = L;
            if (i % 2) D::FillR(RW(L - 6, ry, W + 12, 28), 5, 0xFFFFFF, 0.02f);
            D::Text(p.addr, RW(cx + 6, ry, cols[0].second - 12, 28), C::text, 12.5f); cx += cols[0].second;
            D::Text(p.client.empty() ? L"\x2014" : p.client, RW(cx + 6, ry, cols[1].second - 12, 28), C::text2, 12.5f); cx += cols[1].second;
            D::Text(p.flags, RW(cx + 6, ry, cols[2].second - 12, 28), C::faint, 12, 600); cx += cols[2].second;
            DrawProgress(RW(cx + 6, ry + 12, cols[3].second - 56, 4), (float)p.progress, p.progress >= 1 ? C::seed : C::accent, false);
            wchar_t pb[16]; swprintf(pb, 16, L"%.0f%%", p.progress * 100); D::Text(pb, RW(cx + cols[3].second - 46, ry, 40, 28), C::text2, 11.5f, 400, D::RIGHT); cx += cols[3].second;
            std::wstring d = FormatRate(p.dl), u = FormatRate(p.ul);
            D::Text(d.empty() ? L"\x2014" : d, RW(cx, ry, cols[4].second - 6, 28), d.empty() ? C::faint : C::accent, 12.5f, 500, D::RIGHT); cx += cols[4].second;
            D::Text(u.empty() ? L"\x2014" : u, RW(cx, ry, cols[5].second - 6, 28), u.empty() ? C::faint : C::seed, 12.5f, 500, D::RIGHT); cx += cols[5].second;
            D::Text(FormatSize(p.downloaded), RW(cx, ry, cols[6].second - 6, 28), C::text2, 12, 400, D::RIGHT); cx += cols[6].second;
            D::Text(FormatSize(p.uploaded), RW(cx, ry, cols[7].second - 6, 28), C::text2, 12, 400, D::RIGHT);
        }
        float ly = std::max(y + G.peers.size() * 28 + 10, y + 34);
        D::Text(L"D downloading from \x00B7 d interested \x00B7 U uploading to \x00B7 u they want \x00B7 I incoming \x00B7 S snubbed \x00B7 X peer exchange", RW(L, ly, W, 20), C::faint, 11);
        contentH = 22 + G.peers.size() * 28 + 60;
    } else if (G.tab == 3) {
        std::vector<std::pair<std::wstring, float>> cols = { {L"Tracker", std::max(220.f, W - 260 - 70 * 3 - 90)}, {L"Status", 260}, {L"Seeds", 70}, {L"Leechers", 70}, {L"Peers", 70}, {L"Next", 90} };
        TableHead(L, y0 - 6, cols, {0, 0, 2, 2, 2, 2}); float y = y0 + 22;
        RectF ab = RW(L + W - 130, y0 - 10, 130, 26); bool ah = IsHot(H_BTN, A_ADD_TRACKERS);
        D::FillR(ab, 7, ah ? C::raised : C::panel); D::StrokeR(ab, 7, C::border2); D::Icon(IC::Add, RW(ab.l + 6, ab.t, 20, 26), C::text2, 10); D::Text(L"Add trackers", RW(ab.l + 28, ab.t, 100, 26), C::text, 12, 600);
        AddHit(ab, H_BTN, A_ADD_TRACKERS);
        // DHT and PEX pseudo-rows like premium clients show
        std::vector<TrackerSnap> rows = G.trackers;
        TrackerSnap dht; dht.url = L"DHT (decentralised)"; dht.status = t->isPrivate ? L"Disabled \x2014 private torrent" : (G.set.dht ? L"Working \x00B7 " + std::to_wstring(G.stats.dhtNodes) + L" nodes" : L"Off in settings"); dht.working = G.set.dht && G.stats.dhtNodes > 0 && !t->isPrivate; dht.nextIn = -1;
        TrackerSnap pex; pex.url = L"Peer exchange"; pex.status = t->isPrivate ? L"Disabled \x2014 private torrent" : (G.set.pex ? L"Working" : L"Off in settings"); pex.working = G.set.pex && !t->isPrivate; pex.nextIn = -1;
        rows.insert(rows.begin(), pex); rows.insert(rows.begin(), dht);
        for (size_t i = 0; i < rows.size(); i++) {
            float ry = y + i * 28; const TrackerSnap& tr = rows[i]; float cx = L;
            if (i % 2) D::FillR(RW(L - 6, ry, W + 12, 28), 5, 0xFFFFFF, 0.02f);
            D::Circle(cx + 10, ry + 14, 3.5f, tr.working ? C::seed : (tr.status.find(L"Announcing") != std::wstring::npos || tr.status == L"Not contacted" ? C::faint : C::warn));
            D::Text(tr.url, RW(cx + 22, ry, cols[0].second - 28, 28), i < 2 ? C::text2 : C::text, 12.5f); cx += cols[0].second;
            D::Text(tr.status, RW(cx + 6, ry, cols[1].second - 12, 28), tr.working ? C::text2 : C::warn, 12); cx += cols[1].second;
            auto num = [&](int v, float w) { D::Text(v >= 0 ? std::to_wstring(v) : L"\x2014", RW(cx, ry, w - 6, 28), v >= 0 ? C::text2 : C::faint, 12.5f, 400, D::RIGHT); cx += w; };
            num(tr.seeds, cols[2].second); num(tr.leechers, cols[3].second); num(i < 2 ? -1 : tr.peersGot, cols[4].second);
            D::Text(tr.nextIn >= 0 ? FormatEta(tr.nextIn) : L"\x2014", RW(cx, ry, cols[5].second - 6, 28), C::faint, 12, 400, D::RIGHT);
        }
        contentH = 22 + rows.size() * 28 + 20;
    } else if (G.tab == 4) {
        if (G.pieces.empty()) D::Text(L"Piece map appears once metadata is available", RW(L, y0, W, 24), C::faint, 13);
        else {
            int n = (int)G.pieces.size(); float cell = 9, gap = 2; int perRow = std::max(1, (int)((W) / (cell + gap)));
            int maxCells = perRow * std::max(1, (int)((body.h() - 60) / (cell + gap)));
            int per = std::max(1, (n + maxCells - 1) / maxCells); int cells = (n + per - 1) / per;
            for (int c = 0; c < cells; c++) {
                int have = 0, part = 0, skip = 0, cnt = 0;
                for (int k = c * per; k < std::min(n, (c + 1) * per); k++) { cnt++; uint8_t v = G.pieces[k]; if (v == 2) have++; else if (v == 1) part++; else if (v == 3) skip++; }
                RectF r = RW(L + (c % perRow) * (cell + gap), y0 + (c / perRow) * (cell + gap), cell, cell);
                if (have == cnt) D::FillR(r, 2, C::seed); else if (skip == cnt) D::FillR(r, 2, C::border, 0.5f);
                else if (part > 0) D::FillR(r, 2, C::accent, 0.6f + 0.4f * (float)sin(GetTickCount64() / 250.0)), StartAnim();
                else if (have > 0) D::FillR(r, 2, C::seed, 0.25f + 0.6f * have / cnt); else D::FillR(r, 2, C::track);
            }
            float ly = y0 + ((cells + perRow - 1) / perRow) * (cell + gap) + 14;
            struct { UINT32 c; const wchar_t* t; } leg[4] = { {C::seed, L"Have"}, {C::accent, L"Downloading"}, {C::track, L"Missing"}, {C::border, L"Skipped"} };
            float lx = L; for (auto& l : leg) { D::FillR(RW(lx, ly + 5, 10, 10), 2, l.c); D::Text(l.t, RW(lx + 16, ly, 100, 20), C::text2, 12); lx += 110; }
            wchar_t b[96]; swprintf(b, 96, L"%d pieces%ls", n, per > 1 ? (L" \x00B7 each cell = " + std::to_wstring(per) + L" pieces").c_str() : L"");
            D::Text(b, RW(lx + 20, ly, W - lx, 20), C::faint, 12);
            contentH = ly - y0 + 30;
        }
    } else if (G.tab == 5) {
        RectF gr = RW(L, y0 + 30, W - 70, body.h() - 70);
        float mx = 1024; for (float v : G.histDl) mx = std::max(mx, v); for (float v : G.histUl) mx = std::max(mx, v); mx *= 1.15f;
        for (int i = 0; i <= 3; i++) { float gy = gr.t + gr.h() * i / 3.f; D::Line(gr.l, gy, gr.r, gy, C::border, 1, i == 3 ? 1.f : 0.5f); D::Text(FormatRate(mx * (3 - i) / 3.f), RW(gr.r + 6, gy - 9, 64, 18), C::faint, 11); }
        D::Area(G.histUl, gr, mx, C::seed, true); D::Area(G.histUl, gr, mx, C::seed, false);
        D::Area(G.histDl, gr, mx, C::accent, true); D::Area(G.histDl, gr, mx, C::accent, false);
        std::wstring d = FormatRate(G.stats.dlRate), u = FormatRate(G.stats.ulRate);
        D::Circle(L + 5, y0 + 9, 4, C::accent); D::Text(L"Download  " + (d.empty() ? L"0 B/s" : d), RW(L + 14, y0, 220, 18), C::text, 12.5f, 600);
        D::Circle(L + 245, y0 + 9, 4, C::seed); D::Text(L"Upload  " + (u.empty() ? L"0 B/s" : u), RW(L + 254, y0, 220, 18), C::text, 12.5f, 600);
        D::Text(L"All torrents \x00B7 last 5 minutes \x00B7 session \x2193 " + FormatSize(G.stats.sessDown) + L"  \x2191 " + FormatSize(G.stats.sessUp), RW(L + 480, y0, W - 480, 18), C::faint, 12, 400, D::RIGHT);
        // hover crosshair
        if (gr.in(G.mx, G.my) && !G.histDl.empty() && !ModalActive()) {
            int idx = (int)((G.mx - gr.l) / gr.w() * (G.histDl.size() - 1) + 0.5f); idx = std::max(0, std::min(idx, (int)G.histDl.size() - 1));
            float vx = gr.l + gr.w() * idx / std::max<size_t>(1, G.histDl.size() - 1);
            D::Line(vx, gr.t, vx, gr.b, C::text2, 1, 0.4f);
            std::wstring tip = L"\x2193 " + FormatSize((int64_t)G.histDl[idx]) + L"/s   \x2191 " + FormatSize((int64_t)(idx < (int)G.histUl.size() ? G.histUl[idx] : 0)) + L"/s   " + std::to_wstring((int)G.histDl.size() - 1 - idx) + L"s ago";
            float tw = D::TextW(tip, 12) + 20; RectF tr = RW(std::min(vx + 8, gr.r - tw), gr.t + 6, tw, 26);
            D::FillR(tr, 6, C::panel); D::StrokeR(tr, 6, C::border2); D::Text(tip, tr, C::text, 12, 500, D::CENTER);
        }
        contentH = 0;
    }
    D::PopClip();
    G.detailContentH = contentH;
    float maxS = std::max(0.f, contentH - body.h()); if (G.detailScroll > maxS) G.detailScroll = maxS;
    if (maxS > 0) DrawVScroll(1, R(area.r - 12, body.t, area.r, body.b), contentH, G.detailScroll);
}

// ================================================================ drawing: toolbar, banner, status, toast, tooltip
static void DrawToolbar(const RectF& r) {
    D::Fill(r, C::list);
    bool searching = !G.search.empty();
    std::wstring title = searching ? L"Search results" : (G.category.empty() ? FilterNames[G.filter] : G.category);
    D::Text(title, RW(r.l + 22, r.t, 400, r.h()), C::text, 19, 650);
    float tw = D::TextW(title, 19, 650);
    wchar_t b[32]; swprintf(b, 32, L"%d", (int)G.view.size()); D::Text(b, RW(r.l + 30 + tw, r.t + 2, 60, r.h()), C::faint, 14, 500);
    if (searching) { float nw = D::TextW(b, 14, 500); RectF chip = RW(r.l + 42 + tw + nw, r.t + 18, 128, 22); D::FillR(chip, 11, C::accent, 0.14f); D::Icon(IC::Search, RW(chip.l + 6, chip.t, 16, chip.h()), C::accent, 10); D::Text(L"in all torrents", RW(chip.l + 24, chip.t, chip.w() - 28, chip.h()), C::accent, 11.5f, 600); }
    bool any = !G.sel.empty();
    float x = r.r - 16 - 32;
    DrawButtonIcon(RW(x, r.t + 13, 32, 32), G.detailOpen ? IC::ChevDown : IC::ChevUp, A_TOGGLE_DETAILS, G.detailOpen ? L"Hide details (Ctrl+D)" : L"Show details (Ctrl+D)"); x -= 36;
    DrawButtonIcon(RW(x, r.t + 13, 32, 32), IC::Globe, A_SEARCH, L"Search open sources (Ctrl+Shift+F)"); x -= 46;
    D::Line(x + 38, r.t + 18, x + 38, r.b - 18, C::border);
    DrawButtonIcon(RW(x, r.t + 13, 32, 32), IC::ChevDown, A_QDOWN, L"Move down in queue (Ctrl+\x2193)", any); x -= 36;
    DrawButtonIcon(RW(x, r.t + 13, 32, 32), IC::ChevUp, A_QUP, L"Move up in queue (Ctrl+\x2191)", any); x -= 46;
    D::Line(x + 38, r.t + 18, x + 38, r.b - 18, C::border);
    DrawButtonIcon(RW(x, r.t + 13, 32, 32), IC::Stream, A_PLAY, L"Play now \x2014 stream while downloading", G.focus > 0); x -= 36;
    DrawButtonIcon(RW(x, r.t + 13, 32, 32), IC::Folder, A_OPEN_FOLDER, L"Show in folder (Enter)", G.focus > 0); x -= 46;
    D::Line(x + 38, r.t + 18, x + 38, r.b - 18, C::border);
    DrawButtonIcon(RW(x, r.t + 13, 32, 32), IC::Delete, A_REMOVE, L"Remove (Del) \x00B7 Shift+Del also recycles files", any); x -= 36;
    DrawButtonIcon(RW(x, r.t + 13, 32, 32), IC::Pause, A_PAUSE, L"Pause (Space)", any); x -= 36;
    DrawButtonIcon(RW(x, r.t + 13, 32, 32), IC::Play, A_RESUME, L"Resume (Space)", any);
}
static void DrawBanner(const RectF& r) {
    D::Fill(r, C::list);
    RectF b = r.inset(14, 6);
    D::FillR(b, 9, C::accent, 0.13f); D::StrokeR(b, 9, C::accent, 1, 0.35f);
    D::Icon(IC::Link, RW(b.l + 8, b.t, 26, b.h()), C::accent, 14);
    D::Text(L"Magnet link in your clipboard", RW(b.l + 38, b.t, 220, b.h()), C::text, 13, 600);
    D::Text(G.clipName, RW(b.l + 250, b.t, b.w() - 470, b.h()), C::text2, 13);
    RectF add = RW(b.r - 168, b.t + 6, 92, b.h() - 12), no = RW(b.r - 70, b.t + 6, 62, b.h() - 12);
    D::FillR(add, 7, C::accent, IsHot(H_BANNER, 1) ? 1.f : 0.85f); D::Text(L"Add it", add, 0xFFFFFF, 12.5f, 600, D::CENTER);
    D::FillR(no, 7, 0xFFFFFF, IsHot(H_BANNER, 2) ? 0.1f : 0.04f); D::Text(L"Dismiss", no, C::text2, 12.5f, 500, D::CENTER);
    AddHit(add, H_BANNER, 1); AddHit(no, H_BANNER, 2);
}
static void DrawStatus(float W, float H) {
    RectF r = R(0, H - STATUS, W, H);
    D::Fill(r, C::canvas); D::Line(0, r.t + 0.5f, W, r.t + 0.5f, C::border);
    float x = 14;
    auto item = [&](wchar_t ic, const std::wstring& s, UINT32 c) { D::Icon(ic, RW(x, r.t, 18, STATUS), c, 11); float w = D::TextW(s, 12); D::Text(s, RW(x + 20, r.t, w + 4, STATUS), C::text2, 12); x += w + 40; };
    item(IC::Globe, G.set.dht ? (L"DHT " + std::to_wstring(G.stats.dhtNodes) + L" nodes") : L"DHT off", G.stats.dhtNodes > 0 ? C::seed : C::faint);
    item(IC::Server, L"Port " + std::to_wstring(G.stats.port) + L" \x00B7 " + G.stats.portStatus, G.stats.portStatus == L"Reachable" ? C::seed : (G.stats.port ? C::warn : C::err));
    if (G.set.upnp) item(IC::Shield, G.stats.upnpStatus, G.stats.upnpStatus.find(L"mapped") != std::wstring::npos ? C::seed : C::faint);
    item(IC::People, std::to_wstring(G.stats.peers) + L" connections", C::text2);
    float rx = W - 14;
    std::wstring u = FormatRate(G.stats.ulRate), d = FormatRate(G.stats.dlRate);
    std::wstring sp = L"\x2193 " + (d.empty() ? L"0 B/s" : d) + L"    \x2191 " + (u.empty() ? L"0 B/s" : u);
    float w = D::TextW(sp, 12, 600); D::Text(sp, RW(rx - w, r.t, w, STATUS), C::text, 12, 600); rx -= w + 28;
    if (eng::AltSpeedActive()) { std::wstring a = L"Alt speed"; float aw = D::TextW(a, 12, 600); D::Text(a, RW(rx - aw, r.t, aw, STATUS), C::warn, 12, 600); D::Icon(IC::Speed, RW(rx - aw - 20, r.t, 18, STATUS), C::warn, 11); rx -= aw + 48; }
    if (G.freeSpace >= 0) { std::wstring f = FormatSize(G.freeSpace) + L" free"; float fw = D::TextW(f, 12); D::Text(f, RW(rx - fw, r.t, fw, STATUS), G.freeSpace < 2LL * 1024 * 1024 * 1024 ? C::warn : C::text2, 12); }
}
static void DrawToast(float W, float H) {
    unsigned long long now = GetTickCount64(); if (G.toast.text.empty() || now > G.toast.until) return; // expired toasts are cleared by the timers
    float tw = D::TextW(G.toast.text, 13, 500) + 40; float aw = G.toast.action.empty() ? 0 : D::TextW(G.toast.action, 13, 700) + 30;
    float aw2 = G.toast.action2.empty() ? 0 : D::TextW(G.toast.action2, 13, 700) + 30;
    float w = std::min(W - 40, tw + aw + aw2); RectF r = RW((W - w) / 2, H - STATUS - 66, w, 42);
    D::FillR(r.inset(-1), 11, 0x000000, 0.35f); D::FillR(r, 10, C::raised); D::StrokeR(r, 10, C::border2);
    D::Text(G.toast.text, RW(r.l + 18, r.t, tw - 24, r.h()), C::text, 13, 500);
    if (aw2) { RectF a = RW(r.r - aw2 - 6, r.t + 6, aw2, r.h() - 12); bool h = IsHot(H_TOAST, 1); D::FillR(a, 7, C::accent, h ? 0.3f : 0.16f); D::Text(G.toast.action2, a, C::accent, 13, 700, D::CENTER); AddHit(a, H_TOAST, 1); }
    if (aw) { RectF a = RW(r.r - aw - aw2 - 6, r.t + 6, aw, r.h() - 12); bool h = IsHot(H_TOAST, 0); D::FillR(a, 7, C::accent, h ? 0.3f : 0.16f); D::Text(G.toast.action, a, C::accent, 13, 700, D::CENTER); AddHit(a, H_TOAST, 0); }
    // countdown hairline
    float frac = (G.toast.until - now) / 5000.f; if (frac > 1) frac = 1;
    if (!G.toast.action.empty()) D::FillR(RW(r.l + 10, r.b - 3, (r.w() - 20) * frac, 2), 1, C::accent, 0.7f);
    SetTimer(g_hwnd, T_TIP, 100, nullptr);
}
static void DrawTooltip(float W, float H) {
    if (G.hot < 0 || G.hot >= (int)G.hits.size() || G.hits[G.hot].tip.empty() || G.down >= 0) return;
    if (GetTickCount64() - G.hoverStart < 550) { SetTimer(g_hwnd, T_TIP, 120, nullptr); return; }
    const std::wstring& t = G.hits[G.hot].tip; float w = D::TextW(t, 12) + 20;
    float x = std::min(G.mx + 12, W - w - 8), y = G.my + 22; if (y + 28 > H) y = G.my - 34;
    RectF r = RW(x, y, w, 26); D::FillR(r, 6, C::raised); D::StrokeR(r, 6, C::border2); D::Text(t, r, C::text, 12, 400, D::CENTER);
}
static void DrawDropOverlay(float W, float H) {
    D::Fill(R(0, 0, W, H), 0x000000, 0.55f);
    RectF r = R(40, 60, W - 40, H - 40);
    D::FillR(r, 18, C::accent, 0.08f);
    ID2D1StrokeStyle* ss = nullptr; float dashes[] = {4.f, 3.f};
    D::fac->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND, 10.f, D2D1_DASH_STYLE_CUSTOM, 0.f), dashes, 2, &ss);
    D::br->SetColor(D2D1::ColorF(C::accent, 0.9f)); D::rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.l, r.t, r.r, r.b), 18, 18), D::br, 2.f, ss); if (ss) ss->Release();
    D::Logo(RW(W / 2 - 30, H / 2 - 70, 60, 60));
    D::Text(L"Drop to add", RW(0, H / 2, W, 30), C::text, 20, 650, D::CENTER);
    D::Text(L".torrent files and magnet links", RW(0, H / 2 + 30, W, 22), C::text2, 13, 400, D::CENTER);
}

static void Paint() {
    D::EnsureTarget(g_hwnd); if (!D::rt) return;
    RECT rc; GetClientRect(g_hwnd, &rc);
    float W = Dip((float)rc.right), H = Dip((float)rc.bottom);
    int oldHotKind = -1, oldA = 0, oldB = 0; if (G.hot >= 0 && G.hot < (int)G.hits.size()) { oldHotKind = G.hits[G.hot].kind; oldA = G.hits[G.hot].a; oldB = G.hits[G.hot].b; }
    G.hits.clear();
    D::rt->BeginDraw(); D::rt->Clear(D2D1::ColorF(C::canvas));
    DrawTitle(W);
    DrawSidebar(TITLE, H - STATUS);
    float mainL = SIDEBAR, mainT = TITLE, mainB = H - STATUS;
    float y = mainT + TOOL;
    if (G.rssView) {
        rss::DrawToolbar(R(mainL, mainT, W, mainT + TOOL));
        if (!G.clipMagnet.empty()) { DrawBanner(R(mainL, y, W, y + 52)); y += 52; }
        G.listTop = G.listBottom = G.detailTop = G.detailBottom = 0; // the torrent list is not on screen
        rss::DrawBody(R(mainL, y, W, mainB));
    } else {
        DrawToolbar(R(mainL, mainT, W, mainT + TOOL));
        if (!G.clipMagnet.empty()) { DrawBanner(R(mainL, y, W, y + 52)); y += 52; }
        float detailH = G.detailOpen && G.detailId ? std::max(170.f, std::min(G.detailH, mainB - y - 160)) : 0;
        if (G.detailOpen && !G.detailId) detailH = std::min(140.f, std::max(0.f, mainB - y - 200));
        if (G.detailOpen && G.detailId) G.detailH = detailH; // keep stored height within what fits
        if (detailH <= 0) G.detailTop = G.detailBottom = 0;
        DrawList(R(mainL, y, W, mainB - detailH));
        if (detailH > 0) DrawDetails(R(mainL, mainB - detailH, W, mainB));
    }
    DrawStatus(W, H);
    D::Line(0, 0.5f, W, 0.5f, 0x262D3D, 1.f); // top edge highlight
    G.modalHitStart = G.hits.size();
    if (ModalActive()) DrawModal(W, H);
    DrawToast(W, H);
    if (G.dropping) DrawDropOverlay(W, H);
    // restore hot index into the new hit list
    G.hot = -1;
    if (oldHotKind >= 0) for (int i = (int)G.hits.size() - 1; i >= 0; i--) if (G.hits[i].kind == oldHotKind && G.hits[i].a == oldA && G.hits[i].b == oldB && G.hits[i].r.in(G.mx, G.my)) { G.hot = i; break; }
    if (G.hot < 0 && G.mx >= 0) G.hot = HitAt(G.mx, G.my);
    DrawTooltip(W, H);
    HRESULT hr = D::rt->EndDraw();
    if (hr == (HRESULT)D2DERR_RECREATE_TARGET) { D::Release(); Invalidate(); }
}

// ================================================================ input
static void EnsureVisible(int id) {
    for (int vi = 0; vi < (int)G.view.size(); vi++) if (G.list[G.view[vi]].id == id) {
        float top = vi * ROW, h = G.listBottom - G.listTop;
        if (top < G.listScroll) G.listScroll = top; else if (top + ROW > G.listScroll + h) G.listScroll = top + ROW - h;
    }
}
static void SelectRow(int id, bool ctrl, bool shift) {
    if (shift && G.anchor > 0) {
        int a = -1, b = -1; for (int vi = 0; vi < (int)G.view.size(); vi++) { int x = G.list[G.view[vi]].id; if (x == G.anchor) a = vi; if (x == id) b = vi; }
        if (a >= 0 && b >= 0) { if (!ctrl) G.sel.clear(); for (int i = std::min(a, b); i <= std::max(a, b); i++) G.sel.insert(G.list[G.view[i]].id); }
    } else if (ctrl) { if (G.sel.count(id)) G.sel.erase(id); else G.sel.insert(id); G.anchor = id; }
    else { G.sel = {id}; G.anchor = id; }
    G.focus = id; RefreshDetail();
}
static void MoveFocus(int delta, bool shift) {
    if (G.view.empty()) return;
    int cur = -1; for (int vi = 0; vi < (int)G.view.size(); vi++) if (G.list[G.view[vi]].id == G.focus) cur = vi;
    int n = cur < 0 ? 0 : std::max(0, std::min((int)G.view.size() - 1, cur + delta));
    int id = G.list[G.view[n]].id; SelectRow(id, false, shift); EnsureVisible(id); G.kbdNav = true; RefreshDetail(); Invalidate();
}

static void Click(const Hit& h, bool dbl) {
    if (h.kind == H_TOAST) { DoAction(A_TOAST_ACTION); Invalidate(); return; }
    if (ModalActive() && h.kind >= H_MODAL_BTN) { ModalClick(h); return; }
    switch (h.kind) {
    case H_BTN: if (h.a == A_ADD_MENU) { DoAction(A_ADD_MENU, ((int)Px(h.r.l) << 16) | (int)Px(h.r.b + 4)); } else if (h.a == A_FIND) DoAction(A_FIND); else DoAction(h.a); break;
    case H_FILTER:
        if (h.a == 100) { DoAction(A_RSS_VIEW); break; }
        G.rssView = false; G.filter = h.a; G.category.clear(); G.listScroll = 0; if (!G.search.empty()) SetWindowTextW(G.searchBox, L""); RebuildView(); break;
    case H_CAT: { std::map<std::wstring, int> cats; for (auto& t : G.list) if (!t.category.empty() && !IsRemoving(t.id)) cats[t.category]++; int i = 0; for (auto& kv : cats) if (i++ == h.a) G.category = kv.first; G.rssView = false; G.filter = 0; G.listScroll = 0; if (!G.search.empty()) SetWindowTextW(G.searchBox, L""); RebuildView(); } break;
    case H_HEAD: if (G.sortCol == h.a) { if (G.sortDesc) { G.sortCol = -1; G.sortDesc = false; } else G.sortDesc = true; } else { G.sortCol = h.a; G.sortDesc = h.a != CID_NAME && h.a != CID_STATUS && h.a != CID_CATEGORY; } RebuildView(); break;
    case H_FIX: DoAction(A_FIX_ERROR, h.a); break;
    case H_RSS_FEED: case H_RSS_ITEM: case H_RSS_DL: rss::Click(h, dbl); break;
    case H_ROW: if (dbl) DoAction(A_OPEN_ITEM); break;
    case H_TAB: G.tab = h.a; G.detailScroll = 0; RefreshDetail(); break;
    case H_FILECHK: if (h.a < (int)G.files.size()) { eng::SetFilePriority(G.detailId, h.a, G.files[h.a].prio > 0 ? 0 : 1); RefreshDetail(); } break;
    case H_FILEPRIO: if (h.a < (int)G.files.size()) { int p = G.files[h.a].prio; eng::SetFilePriority(G.detailId, h.a, p == 1 ? 2 : p == 2 ? 0 : 1); RefreshDetail(); } break;
    case H_FILEROW: if (dbl && h.a < (int)G.files.size()) { const TorrentSnap* t = FindSnap(G.detailId); if (t) { DWORD at = GetFileAttributesW(t->savePath.c_str()); bool dir = at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_DIRECTORY); std::wstring p = dir ? t->savePath + L"\\" + G.files[h.a].path : t->savePath; ShellExecuteW(nullptr, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL); } } break;
    case H_LINK: if (const TorrentSnap* t = FindSnap(G.detailId)) { if (h.a == 1) OpenFolderOf(*t); else if (h.a == 2) { ClipboardSet(t->hashHex); ShowToast(L"Info-hash copied"); } } break;
    case H_BANNER: DoAction(h.a == 1 ? A_BANNER_ADD : A_BANNER_DISMISS); break;
    case H_TOAST: DoAction(A_TOAST_ACTION, h.a); break;
    }
    Invalidate();
}

static void CheckClipboard(bool onActivate = false) {
    std::wstring c = ClipboardGet(); while (!c.empty() && iswspace(c.back())) c.pop_back(); while (!c.empty() && iswspace(c[0])) c.erase(0, 1);
    if (!IsMagnetText(c) || c == G.lastClipOffered || c.find(L'\n') != std::wstring::npos) return;
    std::wstring h = MagnetHash(c); for (auto& t : G.list) if (t.hashHex == h) return;
    G.clipMagnet = c; G.clipName = MagnetName(c);
    // when the window is brought forward: a one-time (per magnet, per session) non-blocking "Add copied magnet?" toast
    static std::set<std::wstring> seen;
    if (onActivate && G.set.XBool("clip_offer", true) && !ModalActive() && !seen.count(c)) {
        seen.insert(c);
        ShowToast(L"Add copied magnet?", L"Add", [c]() { G.lastClipOffered = c; G.clipMagnet.clear(); AddFromMagnet(ToUtf8(c)); }, 8000);
    }
    Invalidate();
}

// ================================================================ drag and drop (OLE)
struct DropTarget : public IDropTarget {
    LONG ref = 1;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** p) override { if (id == IID_IUnknown || id == IID_IDropTarget) { *p = this; AddRef(); return S_OK; } *p = nullptr; return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&ref); }
    ULONG STDMETHODCALLTYPE Release() override { return InterlockedDecrement(&ref); }
    static bool Accepts(IDataObject* d) { FORMATETC f1 = {CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL}, f2 = {CF_UNICODETEXT, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL}; return d->QueryGetData(&f1) == S_OK || d->QueryGetData(&f2) == S_OK; }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* d, DWORD, POINTL, DWORD* eff) override { bool ok = Accepts(d); *eff = ok ? DROPEFFECT_COPY : DROPEFFECT_NONE; G.dropping = ok; Invalidate(); return S_OK; }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD* eff) override { *eff = G.dropping ? DROPEFFECT_COPY : DROPEFFECT_NONE; return S_OK; }
    HRESULT STDMETHODCALLTYPE DragLeave() override { G.dropping = false; Invalidate(); return S_OK; }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* d, DWORD, POINTL, DWORD* eff) override {
        G.dropping = false; *eff = DROPEFFECT_COPY;
        FORMATETC f1 = {CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL}; STGMEDIUM m;
        std::vector<std::wstring> paths; std::wstring text;
        if (d->GetData(&f1, &m) == S_OK) {
            HDROP hd = (HDROP)GlobalLock(m.hGlobal);
            if (hd) { UINT n = DragQueryFileW(hd, 0xFFFFFFFF, nullptr, 0); for (UINT i = 0; i < n; i++) { wchar_t p[MAX_PATH * 4]; DragQueryFileW(hd, i, p, MAX_PATH * 4); paths.push_back(p); } GlobalUnlock(m.hGlobal); }
            ReleaseStgMedium(&m);
        } else {
            FORMATETC f2 = {CF_UNICODETEXT, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
            if (d->GetData(&f2, &m) == S_OK) { if (auto p = (const wchar_t*)GlobalLock(m.hGlobal)) { text = p; GlobalUnlock(m.hGlobal); } ReleaseStgMedium(&m); }
        }
        SetForegroundWindow(g_hwnd);
        for (auto& p : paths) { if (p.size() > 8 && _wcsicmp(p.c_str() + p.size() - 8, L".torrent") == 0) AddFromPath(p); else ShowToast(L"Only .torrent files can be dropped here"); }
        if (!text.empty()) { size_t s = 0; while (s < text.size()) { size_t e = text.find_first_of(L"\r\n", s); std::wstring l = text.substr(s, e == std::wstring::npos ? std::wstring::npos : e - s); s = e == std::wstring::npos ? text.size() : e + 1; if (IsMagnetText(l)) AddFromMagnet(ToUtf8(l)); } }
        Invalidate(); return S_OK;
    }
};
static DropTarget g_drop;

// ================================================================ window persistence

static void SaveWindow() {
    if (Life_SessionIsHiddenAutostart()) return; // window never shown: keep the saved placement
    WINDOWPLACEMENT wp = { sizeof wp }; GetWindowPlacement(g_hwnd, &wp);
    BVal d = BVal::Dict(); RECT& r = wp.rcNormalPosition;
    d["x"] = BVal::Int(r.left); d["y"] = BVal::Int(r.top); d["w"] = BVal::Int(r.right - r.left); d["h"] = BVal::Int(r.bottom - r.top);
    d["max"] = BVal::Int(IsZoomed(g_hwnd) || wp.showCmd == SW_SHOWMAXIMIZED); d["dh"] = BVal::Int((int64_t)G.detailH); d["do"] = BVal::Int(G.detailOpen);
    d["sc"] = BVal::Int(G.sortCol); d["sd"] = BVal::Int(G.sortDesc); d["tab"] = BVal::Int(G.tab); d["cols"] = BVal::Int(G.colMask);
    WriteWholeFileAtomic(g_appDir + L"\\window.dat", BEncode(d));
}

// ================================================================ window procedure
static LRESULT CALLBACK SearchProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_KEYDOWN && (w == VK_ESCAPE || w == VK_DOWN || w == VK_RETURN)) { if (w == VK_ESCAPE) SetWindowTextW(h, L""); SetFocus(g_hwnd); if (w == VK_DOWN) MoveFocus(1, false); Invalidate(); return 0; }
    if (m == WM_CHAR && (w == VK_ESCAPE || w == VK_RETURN)) return 0;
    if (m == WM_SETFOCUS || m == WM_KILLFOCUS) Invalidate();
    return DefSubclassProc(h, m, w, l);
}

static void UpdateDpi(UINT dpi) {
    D::scale = dpi / 96.f; D::Release();
    HFONT old = G.editFont;
    G.editFont = CreateFontW(-(int)Px(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, D::uiFont.c_str());
    if (G.searchBox) SendMessageW(G.searchBox, WM_SETFONT, (WPARAM)G.editFont, TRUE);
    ModalDpiChanged();
    if (old) DeleteObject(old);
}

static void AddTray() {
    g_nid = {}; g_nid.cbSize = sizeof g_nid; g_nid.hWnd = g_hwnd; g_nid.uID = 1; g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY; g_nid.hIcon = (HICON)LoadImageW(g_inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    wcscpy(g_nid.szTip, APP_NAME_W);
    G.trayAdded = Shell_NotifyIconW(NIM_ADD, &g_nid) != FALSE;
}
static void TrayMenu() {
    HMENU m = CreatePopupMenu();
    std::wstring d = FormatRate(G.stats.dlRate), u = FormatRate(G.stats.ulRate);
    std::wstring speeds = L"\x2193 " + (d.empty() ? std::wstring(L"0 B/s") : d) + L"     \x2191 " + (u.empty() ? std::wstring(L"0 B/s") : u);
    AppendMenuW(m, MF_STRING | MF_GRAYED, 0, speeds.c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | MF_DEFAULT, A_SHOW, L"Open " APP_NAME_W);
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, A_PAUSE_ALL, L"Pause all"); AppendMenuW(m, MF_STRING, A_RESUME_ALL, L"Resume all");
    AppendMenuW(m, MF_STRING | (eng::AltSpeedActive() ? MF_CHECKED : 0), A_ALT_SPEED, L"Alternative speed limits");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, A_QUIT, L"Quit " APP_NAME_W);
    POINT p; GetCursorPos(&p); SetForegroundWindow(g_hwnd);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, g_hwnd, nullptr);
    DestroyMenu(m); PostMessageW(g_hwnd, WM_NULL, 0, 0);
    if (cmd == A_QUIT) { // downloads still running: ask first
        int n = Life_PendingDownloads(G.list);
        if (n > 0) {
            std::wstring msg = std::to_wstring(n) + (n == 1 ? L" download is" : L" downloads are") + L" still in progress.\n\nQuit " APP_NAME_W L" and stop them? They resume the next time you start it.";
            if (MessageBoxW(IsWindowVisible(g_hwnd) ? g_hwnd : nullptr, msg.c_str(), L"Quit " APP_NAME_W L"?", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2 | MB_SETFOREGROUND | MB_TOPMOST) != IDYES) return;
        }
    }
    if (cmd) DoAction(cmd);
}

static bool HandleKey(WPARAM vk) {
    bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    if (ModalActive()) return ModalKey(vk);
    if (G.rssView) { // the torrent selection is off screen: keep keys that act on it from firing blind
        if (!ctrl && rss::Key(vk)) { Invalidate(); return true; }
        if (!ctrl && (vk == VK_SPACE || vk == VK_DELETE)) return true;
        if (ctrl && !shift && (vk == 'A' || vk == 'C' || vk == 'R' || vk == 'E' || vk == VK_UP || vk == VK_DOWN)) return true;
    }
    if (ctrl && shift && vk == 'P') { DoAction(A_PAUSE_ALL); return true; }
    if (ctrl) {
        switch (vk) {
        case 'O': DoAction(A_OPEN_FILE); return true; case 'U': DoAction(A_ADD_MAGNET); return true; case 'N': DoAction(A_CREATE); return true;
        case 'V': DoAction(A_PASTE); return true; case 'K': case 'P': DoAction(A_PALETTE); return true; case 'F': DoAction(GetKeyState(VK_SHIFT) < 0 ? A_SEARCH : A_FIND); return true;
        case 'A': DoAction(A_SELECT_ALL); return true; case 'C': DoAction(A_COPY_MAGNET); return true; case 'D': DoAction(A_TOGGLE_DETAILS); return true;
        case 'T': DoAction(A_ALT_SPEED); return true; case 'R': DoAction(A_RECHECK); return true; case 'E': DoAction(A_OPTIONS); return true;
        case VK_OEM_COMMA: DoAction(A_SETTINGS); return true; case 'Q': DoAction(A_QUIT); return true;
        case VK_UP: DoAction(A_QUP); return true; case VK_DOWN: DoAction(A_QDOWN); return true;
        }
        if (vk >= '1' && vk <= '6') { DoAction(A_FILTER_BASE + (int)(vk - '1')); return true; }
        if (vk == 'P' && shift) { DoAction(A_PAUSE_ALL); return true; }
    }
    switch (vk) {
    case VK_SPACE: DoAction(A_TOGGLE); return true;
    case VK_DELETE: DoAction(shift ? A_REMOVE_DATA : A_REMOVE); return true;
    case VK_RETURN: DoAction(A_OPEN_ITEM); return true;
    case VK_UP: MoveFocus(-1, shift); return true; case VK_DOWN: MoveFocus(1, shift); return true;
    case VK_PRIOR: MoveFocus(-10, shift); return true; case VK_NEXT: MoveFocus(10, shift); return true;
    case VK_HOME: MoveFocus(-100000, shift); return true; case VK_END: MoveFocus(100000, shift); return true;
    case VK_F1: case VK_OEM_2: DoAction(A_SHORTCUTS); return true;
    case VK_F5: DoAction(A_REANNOUNCE); return true;
    case VK_ESCAPE: if (!G.search.empty()) { SetWindowTextW(G.searchBox, L""); return true; } G.sel.clear(); Invalidate(); return true;
    }
    return false;
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == Life_QuitForUpdateMsg() && m) { G.quitting = true; DestroyWindow(h); return 0; } // installer update: real quit
    if (UpdateMessage(m, l)) return 0;
    if (m == WM_APP + 9) { DoAction(A_QUIT); return 0; }
    if (m == WM_APP + 11) { ModalFirewallDone(w != 0); return 0; }
    if (m == WM_APP + 14) { std::wstring* t = (std::wstring*)l; if (t) { ShowToast(*t); delete t; } return 0; }
    if (m == WM_TASKBARCREATED && WM_TASKBARCREATED) { AddTray(); return 0; }
    if (m == WM_TASKBARBTN && WM_TASKBARBTN) {
        if (!g_taskbar) { CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g_taskbar)); if (g_taskbar && FAILED(g_taskbar->HrInit())) { g_taskbar->Release(); g_taskbar = nullptr; } }
        if (g_taskbar) ThumbButtons(true); // also after Explorer restarts: a new taskbar button needs its buttons again
        return 0;
    }
    switch (m) {
    case WM_CREATE: {
        g_hwnd = h;
        UINT dpi = 96; if (HMODULE u = GetModuleHandleW(L"user32.dll")) { typedef UINT (WINAPI *GD)(HWND); if (auto f = (GD)GetProcAddress(u, "GetDpiForWindow")) dpi = f(h); }
        UpdateDpi(dpi);
        G.fieldBrush = CreateSolidBrush(RGB(0x1C, 0x21, 0x2D));
        G.searchBox = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL, 0, 0, 100, 20, h, (HMENU)100, g_inst, nullptr);
        SendMessageW(G.searchBox, WM_SETFONT, (WPARAM)G.editFont, TRUE); SetWindowSubclass(G.searchBox, SearchProc, 1, 0); InstallEditHelpers(G.searchBox);
        AddTray();
        AddClipboardFormatListener(h); // the magnet banner appears as soon as a link is copied anywhere
        { typedef BOOL (WINAPI *CWMFE)(HWND, UINT, DWORD, void*); // let Explorer reach us when running elevated
          if (auto f = (CWMFE)GetProcAddress(GetModuleHandleW(L"user32.dll"), "ChangeWindowMessageFilterEx")) { f(h, WM_TASKBARBTN, 1, nullptr); f(h, WM_COMMAND, 1, nullptr); f(h, Life_QuitForUpdateMsg(), 1, nullptr); f(h, WM_TASKBARCREATED, 1, nullptr); } }
        RegisterDragDrop(h, &g_drop);
        SetTimer(h, T_REFRESH, 500, nullptr);
        BOOL dark = TRUE; if (HMODULE d = LoadLibraryW(L"dwmapi.dll")) { typedef HRESULT (WINAPI *P)(HWND, DWORD, LPCVOID, DWORD); if (auto f = (P)GetProcAddress(d, "DwmSetWindowAttribute")) { f(h, 20, &dark, sizeof dark); int corner = 2; f(h, 33, &corner, sizeof corner); } typedef HRESULT (WINAPI *E)(HWND, const MARGINS*); if (auto e = (E)GetProcAddress(d, "DwmExtendFrameIntoClientArea")) { MARGINS mg = {0, 0, 1, 0}; e(h, &mg); } }
        SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
        RefreshAll();
        return 0;
    }
    case WM_NCCALCSIZE:
        if (w) {
            if (IsZoomed(h)) { NCCALCSIZE_PARAMS* p = (NCCALCSIZE_PARAMS*)l; int fx, fy;
                typedef int (WINAPI *GSM)(int, UINT); typedef UINT (WINAPI *GD)(HWND); static GSM gsm = (GSM)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetSystemMetricsForDpi"); static GD gd = (GD)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
                if (gsm && gd) { UINT dpi = gd(h); fx = gsm(SM_CXFRAME, dpi) + gsm(SM_CXPADDEDBORDER, dpi); fy = gsm(SM_CYFRAME, dpi) + gsm(SM_CXPADDEDBORDER, dpi); }
                else { fx = GetSystemMetrics(SM_CXFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER); fy = GetSystemMetrics(SM_CYFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER); } p->rgrc[0].left += fx; p->rgrc[0].right -= fx; p->rgrc[0].top += fy; p->rgrc[0].bottom -= fy; }
            return 0;
        }
        break;
    case WM_NCHITTEST: {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)}; ScreenToClient(h, &p); RECT rc; GetClientRect(h, &rc);
        float x = Dip((float)p.x), y = Dip((float)p.y), W = Dip((float)rc.right), H = Dip((float)rc.bottom), e = 6;
        if (!IsZoomed(h)) {
            bool L = x < e, Rr = x > W - e, T = y < e, B = y > H - e;
            if (T && L) return HTTOPLEFT; if (T && Rr) return HTTOPRIGHT; if (B && L) return HTBOTTOMLEFT; if (B && Rr) return HTBOTTOMRIGHT;
            if (L) return HTLEFT; if (Rr) return HTRIGHT; if (T) return HTTOP; if (B) return HTBOTTOM;
        }
        if (y < TITLE && !ModalActive()) {
            int hi = HitAt(x, y);
            if (hi >= 0 && G.hits[hi].kind == H_BTN && G.hits[hi].a == A_MAX) return HTMAXBUTTON; // Windows 11 shows Snap Layouts on hover
            if (hi < 0 || G.hits[hi].kind != H_BTN) return HTCAPTION;
        }
        return HTCLIENT;
    }
    // our drawn maximize button reports HTMAXBUTTON, so its mouse input arrives as non-client messages
    case WM_NCMOUSEMOVE: {
        bool over = w == HTMAXBUTTON;
        if (over != G.ncHotMax) { G.ncHotMax = over; if (!over) G.ncDownMax = false; Invalidate(); }
        if (over) { TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE | TME_NONCLIENT, h, 0 }; TrackMouseEvent(&t); }
        break;
    }
    case WM_NCMOUSELEAVE: if (G.ncHotMax || G.ncDownMax) { G.ncHotMax = G.ncDownMax = false; Invalidate(); } break;
    case WM_NCLBUTTONDOWN: case WM_NCLBUTTONDBLCLK:
        if (w == HTMAXBUTTON) { G.ncDownMax = true; G.ncHotMax = true; Invalidate(); return 0; }
        break;
    case WM_NCLBUTTONUP:
        if (w == HTMAXBUTTON) { bool was = G.ncDownMax; G.ncDownMax = false; Invalidate(); if (was) DoAction(A_MAX); return 0; }
        G.ncDownMax = false; break;
    case WM_GETMINMAXINFO: { MINMAXINFO* mi = (MINMAXINFO*)l; mi->ptMinTrackSize.x = (LONG)Px(940); mi->ptMinTrackSize.y = (LONG)Px(600); return 0; }
    case WM_DPICHANGED: { UpdateDpi(HIWORD(w)); RECT* r = (RECT*)l; SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE); return 0; }
    case WM_SIZE: D::Resize(LOWORD(l), HIWORD(l)); Invalidate(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(h, &ps); Paint(); EndPaint(h, &ps); return 0; }
    case WM_TIMER:
        if (w == T_REFRESH) RefreshAll();
        else if (w == T_ANIM) {
            bool more = false;
            for (auto& t : G.list) { float target = (float)(t.state == TS_CHECKING ? t.checkProgress : t.progress); float& a = G.anim[t.id]; float d = target - a; if (fabsf(d) > 0.0005f) { a += d * 0.18f; more = true; } else a = target; }
            { unsigned long long now = GetTickCount64(); for (auto it = G.flash.begin(); it != G.flash.end();) { if (now - it->second >= 1500) it = G.flash.erase(it); else ++it; } }
            if (!G.flash.empty()) more = true;
            if (G.tab == 4 && G.detailOpen && IsWindowVisible(h) && !IsIconic(h)) for (uint8_t p : G.pieces) if (p == 1) { more = true; break; }
            if (!more) { KillTimer(h, T_ANIM); g_animOn = false; }
            Invalidate();
        } else if (w == T_TIP) { KillTimer(h, T_TIP); if (!G.toast.text.empty() && GetTickCount64() > G.toast.until) G.toast = Toast(); Invalidate(); }
        return 0;
    case WM_MOUSEMOVE: {
        float x = Dip((float)GET_X_LPARAM(l)), y = Dip((float)GET_Y_LPARAM(l)); G.mx = x; G.my = y;
        if (!G.tracking) { TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, h, 0 }; TrackMouseEvent(&t); G.tracking = true; }
        if (G.dragSplit) { G.detailH = std::max(170.f, G.dragH + (G.dragY - y)); Invalidate(); return 0; }
        if (G.dragScroll >= 1 && G.dragScroll <= 3) {
            int wch = G.dragScroll - 1; float body = G.sbTrack[wch].h(), content = G.sbContent[wch];
            float maxS = std::max(1.f, content - body), th = std::max(30.f, body * body / std::max(1.f, content));
            *ScrollVar(wch) = std::max(0.f, G.dragScrollStart + (y - G.dragScrollY) * maxS / std::max(1.f, body - th)); Invalidate(); return 0;
        }
        int hi = HitAt(x, y);
        bool changed = hi != G.hot; if (changed) { G.hot = hi; G.hoverStart = GetTickCount64(); }
        HCURSOR cur = LoadCursor(nullptr, (hi >= 0 && G.hits[hi].kind == H_SPLIT) ? IDC_SIZENS : (hi >= 0 && (G.hits[hi].kind == H_BTN || G.hits[hi].kind == H_LINK || G.hits[hi].kind == H_MODAL_BTN || G.hits[hi].kind == H_BANNER || G.hits[hi].kind == H_TOAST || G.hits[hi].kind == H_FIX || G.hits[hi].kind == H_RSS_DL) ? IDC_HAND : IDC_ARROW));
        SetCursor(cur);
        if (G.ncHotMax) { G.ncHotMax = G.ncDownMax = false; changed = true; }
        if (changed || G.tab == 5) Invalidate();
        return 0;
    }
    case WM_SETCURSOR: if (LOWORD(l) == HTCLIENT && (HWND)w == h) return TRUE; break;
    case WM_CAPTURECHANGED: G.dragSplit = false; G.dragScroll = 0; return 0;
    case WM_APP + 3: if (!ModalActive() && !g_addQueue.empty()) OpenModal(M_ADD); return 0;
    case WM_RSS_JOB: rss::OnJob(l); return 0;
    case WM_CLIPBOARDUPDATE: CheckClipboard(); return 0;
    case WM_MOUSELEAVE: G.tracking = false; G.mx = G.my = -1; G.hot = -1; Invalidate(); return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        float x = Dip((float)GET_X_LPARAM(l)), y = Dip((float)GET_Y_LPARAM(l)); G.mx = x; G.my = y;
        if (GetFocus() == G.searchBox) SetFocus(h);
        int hi = HitAt(x, y); G.down = hi; if (hi >= 0) G.downHit = G.hits[hi]; SetCapture(h);
        if (hi >= 0) {
            Hit hh = G.hits[hi];
            if (hh.kind == H_SPLIT) { G.dragSplit = true; G.dragY = y; G.dragH = G.detailH; }
            else if (hh.kind == H_SCROLL && hh.a >= 0 && hh.a <= 2) {
                int wch = hh.a; float* sv = ScrollVar(wch); RectF tr = G.sbTrack[wch]; float content = G.sbContent[wch], body = tr.h();
                if (content > body && body > 0) { // clicking the track outside the thumb jumps there first
                    float maxS = content - body, th = std::max(30.f, body * body / content), ty = tr.t + (body - th) * std::min(1.f, *sv / maxS);
                    if (y < ty || y > ty + th) *sv = std::max(0.f, std::min(maxS, (y - tr.t - th / 2) / std::max(1.f, body - th) * maxS));
                }
                G.dragScroll = wch + 1; G.dragScrollY = y; G.dragScrollStart = *sv;
            }
            else if (hh.kind == H_ROW) { G.kbdNav = false; SelectRow(hh.a, GetKeyState(VK_CONTROL) < 0, GetKeyState(VK_SHIFT) < 0); if (m == WM_LBUTTONDBLCLK) { Click(hh, true); G.down = -1; } }
            else if (m == WM_LBUTTONDBLCLK && (hh.kind == H_FILEROW || hh.kind == H_RSS_ITEM)) { Click(hh, true); G.down = -1; }
            else if (hh.kind == H_MODAL_BG) {}
        } else if (!ModalActive() && y > G.listTop && y < G.listBottom && x > SIDEBAR) { G.sel.clear(); }
        Invalidate(); return 0;
    }
    case WM_LBUTTONUP: {
        ReleaseCapture(); float x = Dip((float)GET_X_LPARAM(l)), y = Dip((float)GET_Y_LPARAM(l));
        if (G.dragSplit || G.dragScroll) { G.dragSplit = false; G.dragScroll = 0; G.down = -1; Invalidate(); return 0; }
        int hi = HitAt(x, y);
        if (hi >= 0 && G.down >= 0 && G.hits[hi].kind == G.downHit.kind && G.hits[hi].a == G.downHit.a && G.hits[hi].b == G.downHit.b) { Hit hh = G.hits[hi]; G.down = -1; Click(hh, false); }
        G.down = -1; Invalidate(); return 0;
    }
    case WM_RBUTTONUP: {
        float x = Dip((float)GET_X_LPARAM(l)), y = Dip((float)GET_Y_LPARAM(l)); int hi = HitAt(x, y);
        if (ModalActive()) return 0;
        if (hi >= 0 && G.hits[hi].kind == H_HEAD) { ColumnMenu(GET_X_LPARAM(l), GET_Y_LPARAM(l)); return 0; }
        if (hi >= 0 && G.rssView) { Hit hh = G.hits[hi]; if (rss::RightClick(hh, GET_X_LPARAM(l), GET_Y_LPARAM(l))) { Invalidate(); return 0; } }
        if (hi >= 0 && G.hits[hi].kind == H_ROW) { int id = G.hits[hi].a; if (!G.sel.count(id)) SelectRow(id, false, false); G.focus = id; Invalidate(); ContextMenu(GET_X_LPARAM(l), GET_Y_LPARAM(l)); }
        else if (hi >= 0 && (G.hits[hi].kind == H_FILEROW || G.hits[hi].kind == H_FILEPRIO || G.hits[hi].kind == H_FILECHK)) {
            int fi = G.hits[hi].a; HMENU mm = CreatePopupMenu();
            AppendMenuW(mm, MF_STRING, 1, L"Open"); AppendMenuW(mm, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(mm, MF_STRING, 12, L"High priority"); AppendMenuW(mm, MF_STRING, 11, L"Normal priority"); AppendMenuW(mm, MF_STRING, 10, L"Don't download");
            AppendMenuW(mm, MF_SEPARATOR, 0, nullptr); AppendMenuW(mm, MF_STRING, 20, L"Download only this file");
            POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)}; ClientToScreen(h, &p);
            int c = TrackPopupMenu(mm, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, h, nullptr); DestroyMenu(mm);
            if (c == 1) Click({R(0, 0, 0, 0), H_FILEROW, fi, 0, L""}, true);
            else if (c >= 10 && c <= 12) eng::SetFilePriority(G.detailId, fi, c - 10);
            else if (c == 20) for (int i = 0; i < (int)G.files.size(); i++) eng::SetFilePriority(G.detailId, i, i == fi ? 1 : 0);
            RefreshDetail(); Invalidate();
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)}; ScreenToClient(h, &p); float y = Dip((float)p.y), x = Dip((float)p.x);
        float delta = -(float)GET_WHEEL_DELTA_WPARAM(w) / 120.f * 3 * 30;
        if (ModalActive()) ModalWheel(delta);
        else if (G.rssView && x > SIDEBAR) rss::Wheel(x, y, delta);
        else if (y >= G.detailTop && y < G.detailBottom && G.detailOpen && x > SIDEBAR) G.detailScroll = std::max(0.f, G.detailScroll + delta);
        else if (y >= G.listTop && y < G.listBottom) G.listScroll = std::max(0.f, G.listScroll + delta);
        Invalidate(); return 0;
    }
    case WM_KEYDOWN: if (HandleKey(w)) { Invalidate(); return 0; } break;
    case WM_CHAR: if (w == '?' && !ModalActive()) { DoAction(A_SHORTCUTS); return 0; } break;
    case WM_COMMAND:
        if (HIWORD(w) == THBN_CLICKED) {
            switch (LOWORD(w)) { case THUMB_PAUSE: DoAction(A_PAUSE_ALL); break; case THUMB_RESUME: DoAction(A_RESUME_ALL); break; case THUMB_ALT: DoAction(A_ALT_SPEED); break; }
            return 0;
        }
        if (LOWORD(w) == 100 && HIWORD(w) == EN_CHANGE) { wchar_t b[512] = {}; GetWindowTextW(G.searchBox, b, 512); G.search = b; G.listScroll = 0; G.rssScroll = 0; RebuildView(); Invalidate(); return 0; }
        ModalCommand(LOWORD(w), HIWORD(w));
        return 0;
    case WM_CTLCOLOREDIT: case WM_CTLCOLORSTATIC: { HDC dc = (HDC)w; SetTextColor(dc, RGB(0xF2, 0xF3, 0xF5)); SetBkColor(dc, RGB(0x1C, 0x21, 0x2D)); return (LRESULT)G.fieldBrush; }
    case WM_ACTIVATE: { static HWND last = nullptr;
        if (LOWORD(w) == WA_INACTIVE) last = GetFocus();
        else { CheckClipboard(true); SetFocus(last && IsWindow(last) && IsWindowVisible(last) ? last : h); }
        Invalidate(); return 0; }
    case WM_PARCEL_DONE: { ParcelJob* j = (ParcelJob*)l; if (j) { ShowToast(j->text, L"", nullptr, 8000); delete j; RefreshAll(); } return 0; }
    case WM_HASH_DONE: { HashJob* j = (HashJob*)l; if (j) { size_t nl = j->result.find(L'\n'); std::wstring hx = nl == std::wstring::npos ? j->result : j->result.substr(nl + 1); if (hx.compare(0, 9, L"SHA-256  ") == 0) { ClipboardSetText(hx.substr(9)); ShowToast(j->result.substr(0, nl) + L" \x2014 SHA-256 copied to the clipboard", L"", nullptr, 7000); } else ShowToast(j->result); delete j; } return 0; }
    case WM_COPYDATA: { COPYDATASTRUCT* cd = (COPYDATASTRUCT*)l; if (cd->dwData == 0x7E55) { std::wstring s((const wchar_t*)cd->lpData, cd->cbData / sizeof(wchar_t)); DoAction(A_SHOW); HandleCommandLine(s.c_str()); } return TRUE; }
    case WM_TRAY:
        if (LOWORD(l) == WM_LBUTTONUP || LOWORD(l) == NIN_BALLOONUSERCLICK) DoAction(A_SHOW);
        else if (LOWORD(l) == WM_RBUTTONUP || LOWORD(l) == WM_CONTEXTMENU) TrayMenu();
        return 0;
    case WM_CLOSE: DoAction(A_CLOSE); return 0;
    case WM_QUERYENDSESSION: return TRUE;
    case WM_ENDSESSION: if (w) { KillTimer(h, T_REFRESH); SaveWindow(); rss::Shutdown(); StatsSave(); eng::Stop(); } return 0;
    case WM_DESTROY:
        SaveWindow(); rss::Shutdown(); StatsSave();
        RemoveClipboardFormatListener(h);
        for (auto& r : G.removing) eng::Remove(r.id, r.del); G.removing.clear();
        if (G.trayAdded) Shell_NotifyIconW(NIM_DELETE, &g_nid);
        RevokeDragDrop(h); SetThreadExecutionState(ES_CONTINUOUS);
        for (auto& ic : g_thumbIcons) if (ic) { DestroyIcon(ic); ic = nullptr; }
        PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static void AllowDarkMenus() {
    // uxtheme ordinal 135 = SetPreferredAppMode (Windows 10 1903+), 136 = FlushMenuThemes; resolved dynamically, harmless if absent
    if (HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        typedef int (WINAPI *SPAM)(int); typedef void (WINAPI *FMT)();
        if (auto f = (SPAM)GetProcAddress(ux, MAKEINTRESOURCEA(135))) f(2 /* ForceDark */);
        if (auto g = (FMT)GetProcAddress(ux, MAKEINTRESOURCEA(136))) g();
    }
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int show) {
    g_inst = hi;
    Life_SetAppUserModelId();
    Life_SessionBegin(GetCommandLineW());
    HANDLE mtx = CreateMutexW(nullptr, TRUE, LIFE_MUTEX_NAME);
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND prev = FindWindowW(LIFE_WINDOW_CLASS, nullptr);
        if (prev) {
            DWORD pid = 0; GetWindowThreadProcessId(prev, &pid); AllowSetForegroundWindow(pid);
            int n = 0; LPWSTR* av = CommandLineToArgvW(GetCommandLineW(), &n); std::wstring full = L"\"x\"";
            for (int i = 1; av && i < n; i++) { std::wstring a = av[i]; if (_wcsnicmp(a.c_str(), L"magnet:", 7) && a.compare(0, 2, L"--")) { wchar_t fp[MAX_PATH * 4]; if (GetFullPathNameW(a.c_str(), MAX_PATH * 4, fp, nullptr)) a = fp; } full += L" \"" + a + L"\""; }
            if (av) LocalFree(av);
            const wchar_t* cmd = full.c_str(); COPYDATASTRUCT cd = { 0x7E55, (DWORD)((wcslen(cmd) + 1) * sizeof(wchar_t)), (PVOID)cmd }; DWORD_PTR r; SendMessageTimeoutW(prev, WM_COPYDATA, 0, (LPARAM)&cd, SMTO_ABORTIFHUNG, 3000, &r); }
        return 0;
    }
    OleInitialize(nullptr);
    INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_STANDARD_CLASSES }; InitCommonControlsEx(&icc);
    AllowDarkMenus();
    Life_MigrateDataDir();
    g_appDir = Life_DataDir();
    MakeDirs(g_appDir);
    StatsInit(g_appDir); rss::Init(g_appDir); StartupFixPath();
    if (!D::Init()) { MessageBoxW(nullptr, L"Direct2D is not available on this system.", APP_NAME_W, MB_ICONERROR); return 1; }
    if (!eng::Start(g_appDir)) { /* port issue is surfaced in the status bar */ }
    eng::ServicesApply();
    WM_TASKBARCREATED = RegisterWindowMessageW(L"TaskbarCreated"); WM_TASKBARBTN = RegisterWindowMessageW(L"TaskbarButtonCreated");
    WNDCLASSEXW wc = { sizeof wc }; wc.style = CS_DBLCLKS; wc.lpfnWndProc = WndProc; wc.hInstance = hi; wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(1)); wc.hIconSm = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, 0); wc.lpszClassName = LIFE_WINDOW_CLASS;
    wc.hbrBackground = CreateSolidBrush(RGB(0x0B, 0x0D, 0x12));
    RegisterClassExW(&wc);
    if (HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) { // dark right-click menus (Windows 10 1903 and later; older versions keep the light ones)
        typedef LONG (WINAPI *RV)(OSVERSIONINFOW*); OSVERSIONINFOW ov = { sizeof ov }; auto rv = (RV)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
        if (rv && rv(&ov) == 0 && ov.dwBuildNumber >= 18362) { typedef int (WINAPI *PM)(int); typedef void (WINAPI *FM)(); if (auto pm = (PM)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(135))) pm(2); if (auto fm = (FM)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(136))) fm(); }
    }
    // restore window placement
    int x = CW_USEDEFAULT, y = CW_USEDEFAULT, ww = 1280, hh = 800; bool max = false;
    bytes wd; BVal d; if (ReadWholeFile(g_appDir + L"\\window.dat", wd) && BDecode(wd, d) && d.t == BVal::DICT) {
        x = (int)d.num("x", CW_USEDEFAULT); y = (int)d.num("y", CW_USEDEFAULT); ww = (int)d.num("w", 1280); hh = (int)d.num("h", 800); max = d.num("max") != 0;
        G.detailH = (float)d.num("dh", 336); G.detailOpen = d.num("do", 1) != 0; G.sortCol = (int)d.num("sc", -1); G.sortDesc = d.num("sd") != 0; G.tab = (int)d.num("tab"); if (G.tab < 0 || G.tab > 5) G.tab = 0;
        G.colMask = (uint32_t)d.num("cols", DEFAULT_COLS) & ((1u << CID_COUNT) - 1); G.colMask |= 1u << CID_NAME;
        if (G.sortCol < -1 || G.sortCol >= CID_COUNT) G.sortCol = -1;
        RECT test = {x, y, x + ww, y + hh}; if (!MonitorFromRect(&test, MONITOR_DEFAULTTONULL)) { x = y = CW_USEDEFAULT; }
    }
    HWND h = CreateWindowExW(WS_EX_APPWINDOW, LIFE_WINDOW_CLASS, APP_NAME_W, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, x, y, ww, hh, nullptr, nullptr, hi, nullptr);
    { // sizes are in physical pixels: on a scaled display a first start (or a size saved at another scale) must still fit the whole layout
        MONITORINFO mi = { sizeof mi }; GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi); int aw = mi.rcWork.right - mi.rcWork.left, ah = mi.rcWork.bottom - mi.rcWork.top;
        bool first = wd.empty(); int nw = first ? (int)Px(1280) : std::max(ww, (int)Px(940)), nh = first ? (int)Px(820) : std::max(hh, (int)Px(600)); nw = std::min(nw, aw * 94 / 100); nh = std::min(nh, ah * 94 / 100);
        if (first || nw > ww || nh > hh) SetWindowPos(h, nullptr, mi.rcWork.left + (aw - nw) / 2, mi.rcWork.top + (ah - nh) / 2, nw, nh, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    g_startMax = max;
    bool autostart = Life_IsAutostartLaunch(GetCommandLineW());
    bool tray = autostart || wcsstr(GetCommandLineW(), L"--tray") != nullptr;
    if (!tray) { ShowWindow(h, max ? SW_SHOWMAXIMIZED : show); Life_SessionNoteWindowShown(); }
    HandleCommandLine(GetCommandLineW());
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        // global shortcuts also work while the search box has focus
        if (msg.message == WM_KEYDOWN && msg.hwnd == G.searchBox && GetKeyState(VK_CONTROL) < 0) {
            WPARAM k = msg.wParam; bool fwd = ((k >= '0' && k <= '9') || (k >= 'B' && k <= 'Y' && k != 'C' && k != 'V' && k != 'X') || k == VK_OEM_COMMA || k == VK_UP || k == VK_DOWN);
            if (fwd && HandleKey(k)) { Invalidate(); continue; }
        }
        if (msg.message == WM_KEYDOWN && msg.hwnd != g_hwnd && msg.hwnd != G.searchBox && ModalActive() && (msg.wParam == VK_ESCAPE || msg.wParam == VK_TAB || ((msg.wParam == VK_UP || msg.wParam == VK_DOWN) && ModalKindNow() == M_PALETTE) || (msg.wParam == VK_RETURN && !(GetWindowLongW(msg.hwnd, GWL_STYLE) & ES_MULTILINE)))) { if (ModalKey(msg.wParam)) { Invalidate(); continue; } }
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
    eng::Stop();
    if (g_taskbar) g_taskbar->Release();
    OleUninitialize();
    CloseHandle(mtx);
    ExitProcess(0); // everything is saved; helper threads may still be running and must not see the global tables being torn down
}
