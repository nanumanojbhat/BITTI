// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// gui_modals.cpp - custom-drawn dialogs (add, magnet, settings, create, remove, options, trackers, about, shortcuts, palette, countdown)
#include "gui.h"
#include "gui_lifecycle.h"
#include <uxtheme.h>

void RunDoneAction();

struct MEdit { int id; HWND h; RectF r; bool multi; };
// create-torrent job: the worker thread only ever touches this object; whoever finishes with it second deletes it
struct CJob { std::wstring src, out, err; std::vector<std::string> tr; std::string comment; bool priv = false, seed = false; int64_t piece = 0; int mode = 0;
              volatile double prog = 0; volatile bool cancel = false, done = false; bool ok = false; volatile LONG refs = 0; };
static void JobRelease(CJob* j) { if (InterlockedIncrement(&j->refs) == 2) delete j; }
struct MState {
    int kind = M_NONE, param = 0, page = 0; float scroll = 0; std::vector<MEdit> edits;
    Settings S; std::map<int, bool> tog; int choice = 0, pieceChoice = 0; int sel = 0;
    struct CJob* job = nullptr; std::wstring src;
    unsigned long long countdownStart = 0; std::wstring note;
    std::vector<rss::Rule> rules; int ruleSel = -1; // RSS rules editor working copy
} M;
// settings edits survive a detour to the statistics dialog
static Settings g_stashS; static int g_stashPage = 0; static bool g_stashStartup = false, g_stashValid = false;

bool ModalActive() { return M.kind != M_NONE; }
int ModalKindNow() { return M.kind; }

static void Inval() { Invalidate(); }
static const TorrentSnap* Snap(int id) { for (auto& t : G.list) if (t.id == id) return &t; return nullptr; }

// ------------------------------------------------------------- edit controls
static HWND MakeEdit(int id, const std::wstring& text, bool multi = false, bool number = false, const wchar_t* cue = nullptr) {
    DWORD st = WS_CHILD | WS_TABSTOP | (multi ? (ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL) : ES_AUTOHSCROLL) | (number ? ES_NUMBER : 0);
    HWND h = CreateWindowExW(0, L"EDIT", text.c_str(), st, 0, 0, multi ? 10 : 700, 10, g_hwnd, (HMENU)(INT_PTR)(200 + id), g_inst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)G.editFont, TRUE);
    if (cue) SendMessageW(h, EM_SETCUEBANNER, TRUE, (LPARAM)cue);
    SendMessageW(h, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(2, 2));
    if (multi) SetWindowTheme(h, L"DarkMode_Explorer", nullptr);
    InstallEditHelpers(h);
    M.edits.push_back({id, h, R(0, 0, 0, 0), multi}); return h;
}
static MEdit* FindEdit(int id) { for (auto& e : M.edits) if (e.id == id) return &e; return nullptr; }
static std::wstring EditText(int id) {
    MEdit* e = FindEdit(id); if (!e) return L"";
    int n = GetWindowTextLengthW(e->h); std::wstring s(n, 0); if (n) GetWindowTextW(e->h, &s[0], n + 1);
    return s;
}
static int EditInt(int id, int def) { std::wstring s = EditText(id); if (s.empty()) return def; return _wtoi(s.c_str()); }
static double EditDouble(int id, double def) { std::wstring s = EditText(id); if (s.empty()) return def; return _wtof(s.c_str()); }
static void SetEdit(int id, const std::wstring& s) { if (MEdit* e = FindEdit(id)) SetWindowTextW(e->h, s.c_str()); }
static void DestroyEdits() { for (auto& e : M.edits) DestroyWindow(e.h); M.edits.clear(); }
static void Field(int id, const RectF& r) {
    MEdit* e = FindEdit(id); if (!e) return;
    bool focus = GetFocus() == e->h;
    D::FillR(r, 8, C::field); D::StrokeR(r, 8, focus ? C::accent : C::border2, 1);
    RectF in = e->multi ? r.inset(8, 6) : RectF{r.l + 10, r.t + (r.h() - 18) / 2, r.r - 10, r.t + (r.h() - 18) / 2 + 18};
    int x = (int)Px(in.l), y = (int)Px(in.t), w = (int)Px(in.w()), h = (int)Px(in.h());
    if (e->r.l != in.l || e->r.t != in.t || e->r.r != in.r || e->r.b != in.b) { SetWindowPos(e->h, HWND_TOP, x, y, w, h, SWP_NOACTIVATE); e->r = in; }
    if (!IsWindowVisible(e->h)) ShowWindow(e->h, SW_SHOWNA);
    G.hits.push_back({r, H_MODAL_BG, 1, id, L""});
}
static void FocusFirst() { if (!M.edits.empty()) { SetFocus(M.edits[0].h); SendMessageW(M.edits[0].h, EM_SETSEL, 0, -1); } else SetFocus(g_hwnd); }

// ------------------------------------------------------------- widgets
static void Btn(const RectF& r, const std::wstring& label, int id, int style = 0 /*0 secondary,1 primary,2 danger,3 ghost*/, bool enabled = true) {
    bool hot = false; if (G.hot >= 0 && G.hot < (int)G.hits.size()) { const Hit& h = G.hits[G.hot]; hot = h.kind == H_MODAL_BTN && h.a == id; }
    float a = enabled ? 1.f : 0.4f;
    if (style == 1) D::GradR(r, 8, C::accent, hot ? 0x6E8CFF : C::accent, true, a);
    else if (style == 2) D::FillR(r, 8, C::err, hot ? 1.f : 0.88f * a);
    else if (style == 3) { if (hot) D::FillR(r, 8, 0xFFFFFF, 0.06f); }
    else { D::FillR(r, 8, hot ? C::raised : C::field, a); D::StrokeR(r, 8, C::border2, 1, a); }
    D::Text(label, r, style == 1 || style == 2 ? 0xFFFFFF : (style == 3 ? C::accent : C::text), 13, 600, D::CENTER, a);
    if (enabled) G.hits.push_back({r, H_MODAL_BTN, id, 0, L""});
}
static void Toggle(float x, float y, float w, const std::wstring& label, const std::wstring& sub, int id, bool on) {
    RectF row = RW(x, y, w, sub.empty() ? 34 : 46);
    bool hot = false; if (G.hot >= 0 && G.hot < (int)G.hits.size()) { const Hit& h = G.hits[G.hot]; hot = h.kind == H_MODAL_CHK && h.a == id; }
    if (hot) D::FillR(row.inset(-6, 0), 8, 0xFFFFFF, 0.03f);
    RectF sw = RW(x + w - 40, y + (sub.empty() ? 8 : 13), 36, 20);
    D::FillR(sw, 10, on ? C::accent : 0x3A3C43); D::Circle(on ? sw.r - 10 : sw.l + 10, sw.t + 10, 7, 0xFFFFFF);
    D::Text(label, RW(x, y + (sub.empty() ? 0 : 4), w - 56, sub.empty() ? 34 : 22), C::text, 13, 500);
    if (!sub.empty()) D::Text(sub, RW(x, y + 24, w - 56, 18), C::faint, 11.5f);
    G.hits.push_back({row, H_MODAL_CHK, id, 0, L""});
}
static void Label(float x, float y, float w, const std::wstring& s, const std::wstring& hint = L"") {
    D::Text(s, RW(x, y, w, 18), C::text2, 12, 600);
    if (!hint.empty()) D::Text(hint, RW(x, y, w, 18), C::faint, 11.5f, 400, D::RIGHT);
}
static void Chip(const RectF& r, const std::wstring& s, int idx, bool on) {
    bool hot = false; if (G.hot >= 0 && G.hot < (int)G.hits.size()) { const Hit& h = G.hits[G.hot]; hot = h.kind == H_MODAL_CHIP && h.a == idx; }
    D::FillR(r, r.h() / 2, on ? C::accent : 0xFFFFFF, on ? 0.2f : (hot ? 0.09f : 0.05f));
    if (on) D::StrokeR(r, r.h() / 2, C::accent, 1, 0.6f);
    D::Text(s, r, on ? C::text : C::text2, 12, 600, D::CENTER);
    G.hits.push_back({r, H_MODAL_CHIP, idx, 0, L""});
}
static void Checkbox(const RectF& r, bool on) {
    if (on) { D::FillR(r, 4, C::accent); D::Icon(IC::Check, r, 0xFFFFFF, 10); } else D::StrokeR(r, 4, C::border2, 1.5f);
}

static RectF Card(float W, float H, float cw, float ch, const std::wstring& title, const std::wstring& sub = L"") {
    D::Fill(R(0, 0, W, H), 0x000000, 0.58f);
    G.hits.push_back({R(0, 0, W, H), H_MODAL_BG, 0, 0, L""});
    cw = std::min(cw, W - 40); ch = std::min(ch, H - 40);
    RectF c = RW((W - cw) / 2, (H - ch) / 2, cw, ch);
    D::FillR(c.inset(-1), 15, 0x000000, 0.4f);
    D::FillR(c, 14, C::panel); D::StrokeR(c, 14, C::border2);
    G.hits.push_back({c, H_MODAL_BG, 1, 0, L""});
    D::Text(title, RW(c.l + 24, c.t + 18, c.w() - 80, 26), C::text, 17, 650);
    if (!sub.empty()) D::Text(sub, RW(c.l + 24, c.t + 44, c.w() - 60, 18), C::text2, 12.5f);
    RectF x = RW(c.r - 44, c.t + 16, 28, 28);
    bool hot = false; if (G.hot >= 0 && G.hot < (int)G.hits.size()) { const Hit& h = G.hits[G.hot]; hot = h.kind == H_MODAL_BTN && h.a == 1; }
    if (hot) D::FillR(x, 7, 0xFFFFFF, 0.07f); D::Icon(IC::Close, x, C::text2, 10);
    G.hits.push_back({x, H_MODAL_BTN, 1, 0, L""});
    return c;
}

#include "gui_center.inc"

// ------------------------------------------------------------- open / close
static std::vector<std::wstring> Categories() { std::set<std::wstring> s; for (auto& t : G.list) if (!t.category.empty()) s.insert(t.category); return std::vector<std::wstring>(s.begin(), s.end()); }

static void BuildSettingsPage() {
    DestroyEdits(); Settings& S = M.S;
    switch (M.page) {
    case 0: MakeEdit(1, S.downloadDir); MakeEdit(2, S.watchDir, false, false, L"Optional \x2014 .torrent files dropped here are added automatically"); break;
    case 1: MakeEdit(1, std::to_wstring(S.dlLimit), false, true); MakeEdit(2, std::to_wstring(S.ulLimit), false, true); MakeEdit(3, std::to_wstring(S.altDlLimit), false, true); MakeEdit(4, std::to_wstring(S.altUlLimit), false, true);
            MakeEdit(5, std::to_wstring(S.schedFrom), false, true); MakeEdit(6, std::to_wstring(S.schedTo), false, true); break;
    case 2: MakeEdit(1, std::to_wstring(S.port), false, true); MakeEdit(2, std::to_wstring(S.maxPeersPerTorrent), false, true); MakeEdit(3, std::to_wstring(S.maxPeersGlobal), false, true); MakeEdit(4, std::to_wstring(S.uploadSlots), false, true); break;
    case 3: { MakeEdit(1, std::to_wstring(S.maxActiveDownloads), false, true); wchar_t b[32]; swprintf(b, 32, L"%g", S.seedRatio); MakeEdit(2, b); } break;
    case 4: MakeEdit(1, S.ipFilterPath, false, false, L"eMule ipfilter.dat or PeerGuardian .p2p list"); break;
    case 5: MakeEdit(1, std::to_wstring(S.dataLimitMB), false, true); break;
    }
    if (M.page >= CENTER_FIRST) CenterBuild();
}
static void HarvestSettingsPage() {
    Settings& S = M.S;
    switch (M.page) {
    case 0: S.downloadDir = EditText(1); S.watchDir = EditText(2); break;
    case 1: S.dlLimit = std::max(0, EditInt(1, 0)); S.ulLimit = std::max(0, EditInt(2, 0)); S.altDlLimit = std::max(0, EditInt(3, 0)); S.altUlLimit = std::max(0, EditInt(4, 0));
            S.schedFrom = std::max(0, std::min(23, EditInt(5, 1))); S.schedTo = std::max(0, std::min(24, EditInt(6, 7))); break;
    case 2: { int old = S.port, p = EditInt(1, old); S.port = (p >= 1024 && p <= 65535) ? p : (old >= 1024 && old <= 65535 ? old : 51413); } S.maxPeersPerTorrent = std::max(5, EditInt(2, 80)); S.maxPeersGlobal = std::max(20, std::min(900, EditInt(3, 500))); S.uploadSlots = std::max(1, EditInt(4, 8)); break;
    case 3: S.maxActiveDownloads = std::max(0, EditInt(1, 5)); S.seedRatio = std::max(0.0, EditDouble(2, 0)); break;
    case 4: S.ipFilterPath = EditText(1); break;
    case 5: S.dataLimitMB = std::max(0, std::min(100000000, EditInt(1, 0))); break;
    }
    if (M.page >= CENTER_FIRST) CenterHarvest();
}

static void BuildRuleEdits() {
    DestroyEdits();
    if (M.ruleSel < 0 || M.ruleSel >= (int)M.rules.size()) return;
    const rss::Rule& r = M.rules[M.ruleSel];
    MakeEdit(1, r.name, false, false, L"e.g. My favourite show");
    MakeEdit(2, r.must, false, false, L"Words that must all appear, e.g. show name 1080p");
    MakeEdit(3, r.mustNot, false, false, L"Optional, e.g. cam|hdts");
    MakeEdit(4, r.category, false, false, L"None");
    MakeEdit(5, r.saveDir, false, false, L"Default download folder");
}
static void HarvestRule() {
    if (M.ruleSel < 0 || M.ruleSel >= (int)M.rules.size() || M.edits.empty()) return;
    rss::Rule& r = M.rules[M.ruleSel];
    r.name = EditText(1); r.must = EditText(2); r.mustNot = EditText(3); r.category = EditText(4); r.saveDir = EditText(5);
}
static void DropJob() { if (M.job) { M.job->cancel = true; JobRelease(M.job); M.job = nullptr; } }
static std::vector<ProvRecord> g_provCache;
void OpenRemoveModal(bool del);
void OpenModal(int kind, int param) {
    if (M.kind != M_NONE) { DropJob(); DestroyEdits(); }
    M = MState(); M.kind = kind; M.param = param;
    if (kind == M_DONE_COUNTDOWN) { Life_SessionNoteWindowShown(); ShowWindow(g_hwnd, IsIconic(g_hwnd) ? SW_RESTORE : SW_SHOW); SetForegroundWindow(g_hwnd); }
    if (G.searchBox) ShowWindow(G.searchBox, SW_HIDE);
    Settings s = eng::GetSettings();
    switch (kind) {
    case M_ADD: {
        if (g_addQueue.empty()) { M.kind = M_NONE; return; }
        MakeEdit(1, s.downloadDir); MakeEdit(2, L"", false, false, L"None");
        M.tog[1] = !s.startPaused; M.tog[2] = false; M.tog[3] = s.askOnAdd;
    } break;
    case M_MAGNET: {
        std::wstring pre;
        if (OpenClipboard(g_hwnd)) { if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) { if (auto p = (const wchar_t*)GlobalLock(h)) { std::wstring c = p; GlobalUnlock(h); if (IsMagnetText(c.substr(0, c.find_first_of(L"\r\n")))) pre = c; } } CloseClipboard(); }
        MakeEdit(1, pre, true, false, L"magnet:?xt=urn:btih:\x2026  (one per line; info-hashes work too)"); MakeEdit(2, s.downloadDir);
        M.tog[1] = !s.startPaused;
    } break;
    case M_SETTINGS: M.S = s; M.tog[8] = StartupEnabled(); BuildSettingsPage(); break;
    case M_RSS_FEED: {
        const rss::Feed* f = param ? rss::FindFeed(param) : nullptr;
        if (param && !f) { M.kind = M_NONE; return; }
        std::wstring pre = f ? f->url : L"";
        if (!f && OpenClipboard(g_hwnd)) { if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) { if (auto p = (const wchar_t*)GlobalLock(h)) { std::wstring c = p; GlobalUnlock(h);
            while (!c.empty() && iswspace(c.back())) c.pop_back(); while (!c.empty() && iswspace(c[0])) c.erase(0, 1);
            if ((_wcsnicmp(c.c_str(), L"http://", 7) == 0 || _wcsnicmp(c.c_str(), L"https://", 8) == 0) && c.find_first_of(L" \r\n\t") == std::wstring::npos && c.size() < 2000) pre = c; } } CloseClipboard(); }
        MakeEdit(1, pre, false, false, L"https://example.org/feed.xml"); MakeEdit(2, std::to_wstring(f ? f->interval : 30), false, true);
        M.tog[1] = f ? f->enabled : true;
    } break;
    case M_RSS_RULES: {
        M.rules = rss::Rules(); M.ruleSel = M.rules.empty() ? -1 : std::max(0, std::min((int)M.rules.size() - 1, param));
        if (M.rules.empty()) { rss::Rule r; r.name = L"New rule"; M.rules.push_back(r); M.ruleSel = 0; }
        BuildRuleEdits();
    } break;
    case M_CREATE: MakeEdit(1, L"", false, false, L"Choose a file or folder to share"); MakeEdit(2, L"", true, false, L"Tracker URLs, one per line (optional \x2014 DHT works without)"); MakeEdit(3, L"", false, false, L"Optional"); M.tog[2] = true; break;
    case M_OPTIONS: { const TorrentSnap* t = Snap(param); if (!t) { M.kind = M_NONE; return; }
        MakeEdit(1, std::to_wstring(t->dlLimit), false, true); MakeEdit(2, std::to_wstring(t->ulLimit), false, true); MakeEdit(3, t->category, false, false, L"None");
        M.tog[1] = t->sequential; M.tog[2] = t->forceStart; } break;
    case M_TRACKERS: MakeEdit(1, L"", true, false, L"udp://tracker.example.org:1337/announce"); break;
    case M_PROV: eng::GetProvenance(g_provCache); break;
    case M_SEARCH: case M_TOOLS: CenterOpen(kind); break;
    case M_PALETTE: MakeEdit(1, L"", false, false, L"Type a command or a torrent name\x2026"); break;
    case M_DONE_COUNTDOWN: M.countdownStart = GetTickCount64(); break;
    }
    FocusFirst(); Inval();
}

void CloseModal() {
    DropJob();
    DestroyEdits(); M.kind = M_NONE; SetFocus(g_hwnd);
    if (G.searchBox) ShowWindow(G.searchBox, SW_SHOWNA);
    Inval();
    if (!g_addQueue.empty()) PostMessageW(g_hwnd, WM_APP + 3, 0, 0); // more queued adds open after this message
}
void ModalFirewallDone(bool ok) { if (M.note == L"fw") M.note.clear(); ShowToast(ok ? L"BITTI is allowed through Windows Firewall" : L"Firewall rule not added \x2014 permission was declined"); Inval(); }
void ModalDpiChanged() { for (auto& e : M.edits) { SendMessageW(e.h, WM_SETFONT, (WPARAM)G.editFont, TRUE); e.r = R(-1, -1, -1, -1); } }

// ------------------------------------------------------------- per-dialog drawing
static float FreeSpace(const std::wstring& dir, int64_t& out) {
    static std::wstring lastDir; static int64_t lastVal = -1; static unsigned long long lastAt = 0;
    if (dir == lastDir && GetTickCount64() - lastAt < 1500) { out = lastVal; return 0; }
    lastDir = dir; lastAt = GetTickCount64();
    struct Upd { int64_t& o; ~Upd() { lastVal = o; } } upd{out};
    ULARGE_INTEGER fb; out = -1;
    std::wstring d = dir; while (!d.empty() && GetFileAttributesW(d.c_str()) == INVALID_FILE_ATTRIBUTES) { size_t p = d.find_last_of(L'\\'); if (p == std::wstring::npos) break; d = d.substr(0, p); }
    if (d.size() == 2 && d[1] == L':') d += L'\\';
    if (GetDiskFreeSpaceExW(d.c_str(), &fb, nullptr, nullptr)) out = (int64_t)fb.QuadPart;
    return 0;
}

static void DrawAdd(float W, float H) {
    PendingAdd& pa = g_addQueue.front();
    std::wstring sub = pa.isMagnet ? L"Magnet link \x00B7 files appear once metadata arrives from peers" : (std::to_wstring(pa.files.size()) + (pa.files.size() == 1 ? L" file" : L" files"));
    if (g_addQueue.size() > 1) sub += L"  \x00B7  " + std::to_wstring(g_addQueue.size() - 1) + L" more waiting";
    float ch = pa.isMagnet ? 470 : 640;
    RectF c = Card(W, H, 680, ch, L"Add torrent", sub);
    float x = c.l + 24, w = c.w() - 48, y = c.t + 76;
    D::FillR(RW(x, y, w, 52), 10, C::canvas); D::StrokeR(RW(x, y, w, 52), 10, C::border);
    D::Logo(RW(x + 12, y + 12, 28, 28));
    D::Text(pa.name, RW(x + 52, y + 6, w - 64, 22), C::text, 14, 600);
    int64_t sel = 0, total = 0; for (size_t i = 0; i < pa.files.size(); i++) { total += pa.files[i].size; if (pa.prio[i]) sel += pa.files[i].size; }
    D::Text(pa.isMagnet ? (L"btih " + pa.hash) : (FormatSize(sel) + (sel != total ? L" selected of " + FormatSize(total) : L"")), RW(x + 52, y + 27, w - 64, 18), C::text2, 12);
    y += 66;
    if (!pa.isMagnet) {
        Label(x, y, w, L"Files", L"");
        RectF all = RW(x + w - 130, y - 3, 60, 22), none = RW(x + w - 64, y - 3, 64, 22);
        Btn(all, L"All", 20, 3); Btn(none, L"None", 21, 3);
        y += 24;
        RectF lr = RW(x, y, w, 210); D::FillR(lr, 10, C::canvas); D::StrokeR(lr, 10, C::border);
        float maxS = std::max(0.f, pa.files.size() * 28.f - lr.h() + 8); M.scroll = std::max(0.f, std::min(M.scroll, maxS));
        D::PushClip(lr.inset(1));
        for (size_t i = 0; i < pa.files.size(); i++) {
            float ry = lr.t + 4 + i * 28 - M.scroll; if (ry > lr.b) break; if (ry + 28 < lr.t) continue;
            RectF row = RW(lr.l + 4, ry, lr.w() - 8, 28);
            bool hot = G.hot >= 0 && G.hot < (int)G.hits.size() && G.hits[G.hot].kind == H_MODAL_FILECHK && G.hits[G.hot].a == (int)i;
            if (hot) D::FillR(row, 6, C::hover);
            Checkbox(RW(row.l + 8, ry + 6, 16, 16), pa.prio[i] > 0);
            D::Text(pa.files[i].path, RW(row.l + 34, ry, row.w() - 130, 28), pa.prio[i] ? C::text : C::faint, 12.5f);
            D::Text(FormatSize(pa.files[i].size), RW(row.r - 96, ry, 88, 28), C::text2, 12, 400, D::RIGHT);
            G.hits.push_back({row, H_MODAL_FILECHK, (int)i, 0, L""});
        }
        D::PopClip();
        y += 222;
    }
    Label(x, y, w, L"Save to"); int64_t fs; FreeSpace(EditText(1), fs);
    if (fs >= 0) { bool low = !pa.isMagnet && fs < sel; D::Text((low ? L"Not enough space \x2014 " : L"") + FormatSize(fs) + L" free", RW(x, y, w, 18), low ? C::err : C::faint, 11.5f, low ? 600 : 400, D::RIGHT); }
    y += 22; Field(1, RW(x, y, w - 104, 36)); Btn(RW(x + w - 96, y, 96, 36), L"Browse\x2026", 10); y += 50;
    Label(x, y, w, L"Category"); y += 22; Field(2, RW(x, y, 220, 36));
    std::vector<std::wstring> cats = Categories(); float cx = x + 232; std::wstring cur = EditText(2);
    for (size_t i = 0; i < cats.size() && cx < x + w - 60; i++) { float cw = D::TextW(cats[i], 12, 600) + 24; Chip(RW(cx, y + 5, cw, 26), cats[i], (int)i, cur == cats[i]); cx += cw + 6; }
    y += 50;
    float hw = (w - 24) / 2;
    Toggle(x, y, hw, L"Start immediately", L"", 1, M.tog[1]);
    Toggle(x + hw + 24, y, hw, L"Download in order", L"For playing while it downloads", 2, M.tog[2]); y += 46;
    Toggle(x, y, hw, L"Ask me each time", L"", 3, M.tog[3]);
    RectF foot = RW(c.l, c.b - 64, c.w(), 64); D::Line(foot.l, foot.t, foot.r, foot.t, C::border);
    if (g_addQueue.size() > 1) Btn(RW(c.l + 24, foot.t + 14, 120, 36), L"Add all " + std::to_wstring(g_addQueue.size()), 3, 0);
    Btn(RW(c.r - 24 - 110 - 10 - 96, foot.t + 14, 96, 36), L"Cancel", 1); Btn(RW(c.r - 24 - 110, foot.t + 14, 110, 36), L"Add", 2, 1);
}

static void DrawMagnet(float W, float H) {
    RectF c = Card(W, H, 640, 430, L"Add magnet links", L"Paste one or more links. BITTI fetches the file list from peers.");
    float x = c.l + 24, w = c.w() - 48, y = c.t + 78;
    Label(x, y, w, L"Links"); y += 22; Field(1, RW(x, y, w, 130)); y += 144;
    Label(x, y, w, L"Save to"); y += 22; Field(2, RW(x, y, w - 104, 36)); Btn(RW(x + w - 96, y, 96, 36), L"Browse\x2026", 10); y += 48;
    Toggle(x, y, w, L"Start immediately", L"", 1, M.tog[1]);
    RectF foot = RW(c.l, c.b - 64, c.w(), 64); D::Line(foot.l, foot.t, foot.r, foot.t, C::border);
    Btn(RW(c.r - 24 - 110 - 10 - 96, foot.t + 14, 96, 36), L"Cancel", 1); Btn(RW(c.r - 24 - 110, foot.t + 14, 110, 36), L"Add", 2, 1);
}

static void MiniCard(const RectF& r, const std::wstring& label, const std::wstring& value, UINT32 vc, const std::wstring& sub);
static void DrawSettings(float W, float H) {
    RectF c = Card(W, H, 860, 660, L"Settings");
    static const wchar_t* pages[] = { L"General", L"Speed", L"Connection", L"Queue & seeding", L"Peers & privacy", L"Data usage", L"Privacy & VPN", L"Automation", L"Lifecycle rules", L"Vault & import", L"Remote & stream", L"Search sources", L"IRC announce", L"Power & engines" };
    static const wchar_t picons[] = { IC::Settings, IC::Speed, IC::Globe, IC::Queue, IC::Shield, IC::Chart, IC::Shield, IC::Lightning, IC::Rule, IC::Folder, IC::Server, IC::Search, IC::Command, IC::Wrench };
    float nx = c.l + 14, ny = c.t + 64;
    D::Line(c.l + 200, c.t + 60, c.l + 200, c.b - 64, C::border);
    for (int i = 0; i < 14; i++) {
        RectF r = RW(nx, ny + i * 31, 172, 29); bool on = M.page == i;
        bool hot = G.hot >= 0 && G.hot < (int)G.hits.size() && G.hits[G.hot].kind == H_MODAL_NAV && G.hits[G.hot].a == i;
        if (on) D::FillR(r, 8, C::sel); else if (hot) D::FillR(r, 8, C::hover);
        D::Icon(picons[i], RW(r.l + 6, r.t, 26, 29), on ? C::accent : C::text2, 12);
        D::Text(pages[i], RW(r.l + 36, r.t, 130, 29), on ? C::text : C::text2, 12.5f, on ? 600 : 500);
        G.hits.push_back({r, H_MODAL_NAV, i, 0, L""});
    }
    D::Text(L"BITTI " APP_VERSION_W, RW(nx + 8, c.b - 104, 170, 18), C::faint, 11.5f);
    float x = c.l + 224, w = c.r - 24 - x, y = c.t + 66; Settings& S = M.S;
    if (M.page >= CENTER_FIRST) CenterDrawPage(c, x, y, w);
    else if (M.page == 0) {
        Label(x, y, w, L"Download folder"); y += 22; Field(1, RW(x, y, w - 104, 36)); Btn(RW(x + w - 96, y, 96, 36), L"Browse\x2026", 10); y += 48;
        Label(x, y, w, L"Watch folder", L"auto-adds .torrent files"); y += 22; Field(2, RW(x, y, w - 104, 36)); Btn(RW(x + w - 96, y, 96, 36), L"Browse\x2026", 11); y += 50;
        float hw = (w - 24) / 2;
        Toggle(x, y, hw, L"Ask where to save", L"Show the add dialog", 1, S.askOnAdd); Toggle(x + hw + 24, y, hw, L"Add torrents paused", L"", 2, S.startPaused); y += 50;
        Toggle(x, y, hw, L"Notify when done", L"Tray notification", 3, S.notify); Toggle(x + hw + 24, y, hw, L"Close to tray", L"Keep downloading in background", 4, S.trayOnClose); y += 50;
        Toggle(x, y, hw, L"Keep PC awake", L"While something downloads", 5, S.preventSleep); Toggle(x + hw + 24, y, hw, L"Mark files as from the internet", L"Windows SmartScreen checks them", 6, S.motw); y += 50;
        Toggle(x, y, hw, L"Start with Windows", L"Finishes unfinished downloads in the tray, then closes", 8, M.tog[8]);
        Toggle(x + hw + 24, y, hw, L"Completion pop-up", L"Open / Show in folder when a torrent finishes", 31, S.XBool("done_toast", true)); y += 50;
        Toggle(x, y, hw, L"Offer copied magnet links", L"Asks \x201C" L"Add copied magnet?\x201D when you return to BITTI", 32, S.XBool("clip_offer", true)); Toggle(x + hw + 24, y, hw, L"Stop fake files", L"A program with a film name is paused", 33, S.XBool("fake_guard", true)); y += 58;
        Btn(RW(x, y, 320, 36), L"Make BITTI the default for torrents", 12); Btn(RW(x + 332, y, 240, 36), L"Open Windows default apps", 17); y += 48;
        { // what Windows really uses (re-queried every few seconds so it updates after you come back from Default apps)
            static unsigned long long at = 0; static bool dm = false, dt = false; unsigned long long now = GetTickCount64();
            if (!at || now - at > 3000) { at = now; dm = DefaultIsBitti(true); dt = DefaultIsBitti(false); }
            D::Circle(x + 6, y + 9, 4, dm ? C::seed : C::warn); D::Text(std::wstring(APP_NAME_W L" is the default for magnet links: ") + (dm ? L"Yes" : L"No"), RW(x + 20, y, w - 20, 18), dm ? C::text : C::warn, 12.5f, 600); y += 22;
            D::Circle(x + 6, y + 9, 4, dt ? C::seed : C::warn); D::Text(std::wstring(L".torrent files: ") + (dt ? L"Yes" : L"No"), RW(x + 20, y, w - 20, 18), dt ? C::text : C::warn, 12.5f, 600); y += 24;
            if (!dm || !dt) D::Text(L"Windows 10/11 only lets you choose the default yourself. Click \x201COpen Windows default apps\x201D and pick " APP_NAME_W L" for MAGNET and .torrent.", RW(x, y, w, 36), C::faint, 11.5f, 400, D::LEFT, 1.f, true);
        }
    } else if (M.page == 1) {
        float hw = (w - 24) / 2;
        Label(x, y, hw, L"Download limit", L"KB/s \x00B7 0 = unlimited"); Label(x + hw + 24, y, hw, L"Upload limit", L"KB/s \x00B7 0 = unlimited"); y += 22;
        Field(1, RW(x, y, hw, 36)); Field(2, RW(x + hw + 24, y, hw, 36)); y += 54;
        D::Text(L"Alternative limits", RW(x, y, w, 22), C::text, 14, 600); D::Text(L"The turtle button and the schedule switch to these", RW(x, y + 20, w, 18), C::faint, 12); y += 46;
        Label(x, y, hw, L"Alt download", L"KB/s"); Label(x + hw + 24, y, hw, L"Alt upload", L"KB/s"); y += 22;
        Field(3, RW(x, y, hw, 36)); Field(4, RW(x + hw + 24, y, hw, 36)); y += 52;
        Toggle(x, y, w, L"Use alternative limits on a schedule", L"For example overnight or during working hours", 7, S.schedEnabled); y += 52;
        Label(x, y, 120, L"FROM (HOUR)"); Label(x + 140, y, 120, L"TO (HOUR)"); y += 22;
        Field(5, RW(x, y, 120, 36)); Field(6, RW(x + 140, y, 120, 36));
        static const wchar_t* days[] = { L"Sun", L"Mon", L"Tue", L"Wed", L"Thu", L"Fri", L"Sat" };
        float dx = x + 284; for (int i = 0; i < 7; i++) { Chip(RW(dx, y + 5, 44, 26), days[i], 100 + i, (S.schedDays >> i) & 1); dx += 48; }
    } else if (M.page == 2) {
        float hw = (w - 24) / 2;
        Label(x, y, w, L"Listening port", L"TCP and UDP"); y += 22; Field(1, RW(x, y, 160, 36)); Btn(RW(x + 170, y, 110, 36), L"Random", 13);
        D::Text(L"Port " + std::to_wstring(G.stats.port) + L" \x00B7 " + G.stats.portStatus, RW(x + 296, y, w - 296, 36), C::text2, 12.5f); y += 52;
        Toggle(x, y, hw, L"UPnP port forwarding", L"Opens the port on your router", 1, S.upnp); Toggle(x + hw + 24, y, hw, L"DHT", L"Find peers without trackers", 2, S.dht); y += 50;
        Toggle(x, y, hw, L"Peer exchange (PEX)", L"Peers share other peers", 3, S.pex); Toggle(x + hw + 24, y, hw, L"\x00B5TP transport", L"uTorrent / BitTorrent peers that talk over UDP", 4, S.utp); y += 56;
        Label(x, y, hw, L"Connections per torrent"); Label(x + hw + 24, y, hw, L"Connections total", L"max 900"); y += 22;
        Field(2, RW(x, y, hw, 36)); Field(3, RW(x + hw + 24, y, hw, 36)); y += 52;
        Label(x, y, hw, L"Upload slots per torrent"); y += 22; Field(4, RW(x, y, hw, 36));
        Toggle(x + hw + 24, y - 8, hw, L"Offline mode", L"No update or tracker list lookups", 5, S.XBool("offline", false));
    } else if (M.page == 3) {
        float hw = (w - 24) / 2;
        Label(x, y, hw, L"Active downloads", L"0 = no limit"); Label(x + hw + 24, y, hw, L"Seed until ratio", L"0 = forever"); y += 22;
        Field(1, RW(x, y, hw, 36)); Field(2, RW(x + hw + 24, y, hw, 36)); y += 50;
        D::Text(L"Extra downloads wait in the queue. Force start skips it.", RW(x, y, w, 18), C::faint, 12); y += 36;
        D::Text(L"When all downloads finish", RW(x, y, w, 22), C::text, 14, 600); y += 30;
        static const wchar_t* acts[] = { L"Do nothing", L"Sleep", L"Shut down", L"Quit BITTI" };
        float ax = x; for (int i = 0; i < 4; i++) { float cw = D::TextW(acts[i], 12, 600) + 30; Chip(RW(ax, y, cw, 30), acts[i], 200 + i, S.doneAction == i); ax += cw + 8; } y += 44;
        D::Text(S.doneAction == 2 ? L"A 60-second countdown lets you cancel before the PC shuts down." : (S.doneAction == 1 ? L"A 60-second countdown lets you cancel before the PC sleeps." : L""), RW(x, y, w, 18), C::faint, 12);
    } else if (M.page == 4) {
        float hw = (w - 24) / 2;
        D::Text(L"Protocol encryption", RW(x, y, w, 22), C::text, 14, 600); D::Text(L"Encrypted connections reach peers and ISPs that block plain BitTorrent", RW(x, y + 20, w, 18), C::faint, 12); y += 46;
        static const wchar_t* enc[] = { L"Off", L"Prefer encrypted", L"Require encrypted" };
        float ex = x; for (int i = 0; i < 3; i++) { float cw = D::TextW(enc[i], 12, 600) + 30; Chip(RW(ex, y, cw, 30), enc[i], 600 + i, S.encryption == i); ex += cw + 8; } y += 46;
        Toggle(x, y, hw, L"Add public trackers", L"Auto-updated list \x2014 finds peers for old torrents", 10, S.addPublicTrackers);
        Toggle(x + hw + 24, y, hw, L"Local peer discovery", L"Fast transfers with PCs on your network", 11, S.lsd); y += 56;
        Toggle(x, y, hw, L"Metadata cache fallback", L"Fetch magnet file lists from a public cache", 13, S.metadataCache);
        Toggle(x + hw + 24, y, hw, L"NAT-PMP port mapping", L"For routers without UPnP", 14, S.natpmp); y += 56;
        Toggle(x, y, hw, L"IP blocklist", L"Never connect to the ranges listed below", 12, S.ipFilter);
        Toggle(x + hw + 24, y, hw, L"Browser peers (WebTorrent)", L"Trade with people inside web browsers", 17, S.XBool("webrtc", true)); y += 50;
        Label(x, y, w, L"Blocklist file", eng::IpFilterCount() > 0 ? (std::to_wstring(eng::IpFilterCount()) + L" ranges loaded") : L""); y += 22;
        Field(1, RW(x, y, w - 104, 36)); Btn(RW(x + w - 96, y, 96, 36), L"Browse\x2026", 16); y += 54;
        D::Text(L"Windows Firewall", RW(x, y, w, 22), C::text, 14, 600);
        D::Text(G.stats.portStatus == L"Reachable" ? L"Incoming connections work \x2014 peers can reach you" : L"Let peers connect to you \x2014 usually the biggest speed boost (one admin prompt)", RW(x, y + 20, w - 200, 18), C::faint, 12);
        Btn(RW(x + w - 180, y + 2, 180, 36), M.note == L"fw" ? L"Allowing\x2026" : L"Allow through firewall", 15, 0, M.note != L"fw");
    } else if (M.page == 5) {
        UsageSummary us; std::vector<UsageDay> days; eng::GetUsage(days, us);
        D::Text(L"Data limit", RW(x, y, w, 22), C::text, 14, 600); D::Text(L"Transfers pause when the limit is reached and resume when the period resets", RW(x, y + 20, w, 18), C::faint, 12); y += 46;
        static const wchar_t* per[] = { L"No limit", L"Per day", L"Per week", L"Per month" };
        float px = x; for (int i = 0; i < 4; i++) { float cw = D::TextW(per[i], 12, 600) + 30; Chip(RW(px, y, cw, 30), per[i], 700 + i, S.dataLimitPeriod == i); px += cw + 8; } y += 46;
        Label(x, y, w / 2, L"Limit", L"MB (1 GB = 1024 MB)"); y += 22; Field(1, RW(x, y, w / 2 - 12, 36)); y += 52;
        Toggle(x, y, w, L"Count uploads too", L"Off = only downloads count towards the limit", 20, S.dataLimitCountUp); y += 62;
        D::Text(L"Usage", RW(x, y, w, 22), C::text, 14, 600); y += 28;
        float cw3 = (w - 20) / 3;
        MiniCard(RW(x, y, cw3, 72), L"Today", FormatSize(us.todayDown + us.todayUp), C::text, L"\x2193 " + FormatSize(us.todayDown) + L"  \x2191 " + FormatSize(us.todayUp));
        MiniCard(RW(x + cw3 + 10, y, cw3, 72), L"This week", FormatSize(us.weekDown + us.weekUp), C::text, L"\x2193 " + FormatSize(us.weekDown) + L"  \x2191 " + FormatSize(us.weekUp));
        MiniCard(RW(x + 2 * (cw3 + 10), y, cw3, 72), L"This month", FormatSize(us.monthDown + us.monthUp), C::text, L"\x2193 " + FormatSize(us.monthDown) + L"  \x2191 " + FormatSize(us.monthUp));
        y += 82;
        if (eng::DataLimitReached()) D::Text(L"Limit reached \x2014 transfers are paused.", RW(x, y, w, 20), C::warn, 13, 600);
    }
    RectF foot = RW(c.l, c.b - 64, c.w(), 64); D::Line(foot.l, foot.t, foot.r, foot.t, C::border);
    Btn(RW(c.l + 16, foot.t + 14, 130, 36), L"Statistics", 14, 3);
    Btn(RW(c.r - 24 - 110 - 10 - 96, foot.t + 14, 96, 36), L"Cancel", 1); Btn(RW(c.r - 24 - 110, foot.t + 14, 110, 36), L"Save", 2, 1);
}

static void DrawCreate(float W, float H) {
    RectF c = Card(W, H, 660, 620, L"Create a torrent", L"Share a file or folder. BITTI hashes it and can start seeding right away.");
    float x = c.l + 24, w = c.w() - 48, y = c.t + 78;
    Label(x, y, w, L"Source"); y += 22; Field(1, RW(x, y, w - 200, 36)); Btn(RW(x + w - 192, y, 92, 36), L"File\x2026", 10); Btn(RW(x + w - 92, y, 92, 36), L"Folder\x2026", 11); y += 50;
    Label(x, y, w, L"Trackers"); y += 22; Field(2, RW(x, y, w, 86)); y += 98;
    Label(x, y, w, L"Comment"); y += 22; Field(3, RW(x, y, w, 36)); y += 50;
    Label(x, y, w, L"Piece size"); y += 22;
    static const wchar_t* ps[] = { L"Auto", L"256 KB", L"1 MB", L"4 MB", L"16 MB" };
    float px = x; for (int i = 0; i < 5; i++) { float cw = D::TextW(ps[i], 12, 600) + 28; Chip(RW(px, y, cw, 28), ps[i], 300 + i, M.pieceChoice == i); px += cw + 8; } y += 42;
    Label(x, y, w, L"Format", L"v2 and hybrid need a v2-aware client"); y += 22;
    { static const wchar_t* fm[] = { L"v1 (classic)", L"Hybrid v1+v2", L"v2 only" }; float fx = x; for (int i = 0; i < 3; i++) { float cw = D::TextW(fm[i], 12, 600) + 28; Chip(RW(fx, y, cw, 28), fm[i], 330 + i, M.choice == i); fx += cw + 8; } y += 42; }
    float hw = (w - 24) / 2;
    Toggle(x, y, hw, L"Private torrent", L"Trackers only, no DHT/PEX", 1, M.tog[1]); Toggle(x + hw + 24, y, hw, L"Start seeding", L"Add it to the list when done", 2, M.tog[2]);
    RectF foot = RW(c.l, c.b - 64, c.w(), 64); D::Line(foot.l, foot.t, foot.r, foot.t, C::border);
    if (M.job) {
        RectF pb = RW(c.l + 24, foot.t + 28, c.w() - 300, 6); D::FillR(pb, 3, C::border); D::GradR(RW(pb.l, pb.t, std::max(6.f, pb.w() * (float)M.job->prog), pb.h()), 3, C::accent, 0x7D97FF);
        wchar_t b[48]; swprintf(b, 48, L"Hashing %.0f%%", M.job->prog * 100); D::Text(b, RW(c.l + 24, foot.t + 6, 200, 20), C::text2, 12);
        Btn(RW(c.r - 24 - 110, foot.t + 14, 110, 36), L"Stop", 1);
    } else {
        if (!M.note.empty()) D::Text(M.note, RW(c.l + 24, foot.t, c.w() - 300, 64), C::err, 12.5f);
        Btn(RW(c.r - 24 - 110 - 10 - 96, foot.t + 14, 96, 36), L"Cancel", 1); Btn(RW(c.r - 24 - 110, foot.t + 14, 110, 36), L"Create\x2026", 2, 1);
    }
}

void SoftRemove(const std::vector<int>& ids);
static void DrawRemove(float W, float H) {
    std::vector<int> ids = SelectedIds();
    bool del = M.tog[1];
    RectF c = Card(W, H, 520, del ? 360 : 318, ids.size() == 1 ? L"Remove torrent?" : L"Remove " + std::to_wstring(ids.size()) + L" torrents?");
    float x = c.l + 24, w = c.w() - 48, y = c.t + 62;
    for (size_t i = 0; i < ids.size() && i < 3; i++) { const TorrentSnap* t = Snap(ids[i]); if (!t) continue; D::Icon(IC::Document, RW(x, y, 20, 26), C::faint, 12); D::Text(t->name, RW(x + 26, y, w - 120, 26), C::text, 13, 500); D::Text(FormatSize(t->wantedDone), RW(x + w - 100, y, 100, 26), C::text2, 12, 400, D::RIGHT); y += 28; }
    if (ids.size() > 3) { D::Text(L"and " + std::to_wstring(ids.size() - 3) + L" more", RW(x + 26, y, w, 22), C::faint, 12); y += 24; }
    y += 8;
    Toggle(x, y, w, L"Also delete downloaded files", L"Moves them to the Recycle Bin", 1, del); y += 56;
    if (del) { D::FillR(RW(x, y, w, 40), 8, C::err, 0.14f); D::Text(L"The files leave this PC once the Recycle Bin is emptied.", RW(x + 12, y, w - 24, 40), C::err, 12.5f, 500); }
    RectF foot = RW(c.l, c.b - 64, c.w(), 64); D::Line(foot.l, foot.t, foot.r, foot.t, C::border);
    Btn(RW(c.r - 24 - 190 - 10 - 96, foot.t + 14, 96, 36), L"Cancel", 1); Btn(RW(c.r - 24 - 190, foot.t + 14, 190, 36), del ? L"Remove and delete files" : L"Remove", 2, del ? 2 : 1);
}

static void DrawOptions(float W, float H) {
    const TorrentSnap* t = Snap(M.param); if (!t) return;
    RectF c = Card(W, H, 560, 440, L"Torrent options", t->name);
    float x = c.l + 24, w = c.w() - 48, y = c.t + 78, hw = (w - 24) / 2;
    Label(x, y, hw, L"Download limit", L"KB/s"); Label(x + hw + 24, y, hw, L"Upload limit", L"KB/s"); y += 22;
    Field(1, RW(x, y, hw, 36)); Field(2, RW(x + hw + 24, y, hw, 36)); y += 50;
    Label(x, y, w, L"Category", L"new name creates it"); y += 22; Field(3, RW(x, y, 220, 36));
    std::vector<std::wstring> cats = Categories(); float cx = x + 232; std::wstring cur = EditText(3);
    for (size_t i = 0; i < cats.size() && cx < x + w - 60; i++) { float cw = D::TextW(cats[i], 12, 600) + 24; Chip(RW(cx, y + 5, cw, 26), cats[i], (int)i, cur == cats[i]); cx += cw + 6; }
    y += 52;
    Toggle(x, y, w, L"Download in order", L"Sequential \x2014 lets you play media while it downloads", 1, M.tog[1]); y += 50;
    Toggle(x, y, w, L"Force start", L"Ignore the download queue and seeding ratio", 2, M.tog[2]);
    RectF foot = RW(c.l, c.b - 64, c.w(), 64); D::Line(foot.l, foot.t, foot.r, foot.t, C::border);
    Btn(RW(c.r - 24 - 110 - 10 - 96, foot.t + 14, 96, 36), L"Cancel", 1); Btn(RW(c.r - 24 - 110, foot.t + 14, 110, 36), L"Save", 2, 1);
}

static void DrawTrackers(float W, float H) {
    const TorrentSnap* t = Snap(M.param);
    RectF c = Card(W, H, 600, 340, L"Add trackers", t ? t->name : L"");
    float x = c.l + 24, w = c.w() - 48, y = c.t + 78;
    Field(1, RW(x, y, w, 170));
    RectF foot = RW(c.l, c.b - 64, c.w(), 64); D::Line(foot.l, foot.t, foot.r, foot.t, C::border);
    Btn(RW(c.r - 24 - 110 - 10 - 96, foot.t + 14, 96, 36), L"Cancel", 1); Btn(RW(c.r - 24 - 110, foot.t + 14, 110, 36), L"Add", 2, 1);
}

static void DrawAbout(float W, float H) {
    RectF c = Card(W, H, 520, 580, L"");
    float cx = (c.l + c.r) / 2, y = c.t + 34;
    D::Logo(RW(cx - 40, y, 80, 80)); y += 96;
    D::Text(APP_NAME_W, RW(c.l, y, c.w(), 34), C::text, 26, 700, D::CENTER); y += 34;
    D::Text(L"Version " APP_VERSION_W L" \x00B7 Windows x64", RW(c.l, y, c.w(), 20), C::faint, 12.5f, 400, D::CENTER); y += 30;
    D::Text(L"The torrent client that explains itself.", RW(c.l, y, c.w(), 22), C::text2, 14, 500, D::CENTER); y += 40;
    RectF by = RW(c.l + 60, y, c.w() - 120, 56); D::FillR(by, 12, C::accent, 0.10f); D::StrokeR(by, 12, C::accent, 1, 0.3f);
    D::Text(L"Crafted by " APP_AUTHOR_W, RW(by.l, by.t, by.w(), by.h()), C::text, 17, 650, D::CENTER); y += 76;
    D::Text(L"Its own engine, built from scratch: DHT \x00B7 PEX \x00B7 magnet links \x00B7 HTTP & UDP trackers \x00B7 UPnP \x00B7 sequential streaming \x00B7 native Direct2D interface. No ads, no telemetry.", RW(c.l + 40, y, c.w() - 80, 60), C::faint, 12, 400, D::CENTER, 1.f, true);
    RectF foot = RW(c.l, c.b - 64, c.w(), 64);
    Toggle(c.l + 40, foot.t - 62, c.w() - 80, L"Check for updates once a day", L"Asks GitHub for the newest version number, nothing else", 16, eng::GetSettings().XBool("auto_update", true));
    Btn(RW(c.l + 24, foot.t + 14, 150, 36), L"Open data folder", 10, 3); Btn(RW(c.l + 182, foot.t + 14, 170, 36), L"Check for updates", 15);
    Btn(RW(c.r - 24 - 110, foot.t + 14, 110, 36), L"Close", 1);
    Btn(RW(cx - 110, foot.t - 104, 220, 32), L"Open the BITTI page", 17, 3);
}

static void DrawShortcuts(float W, float H) {
    RectF c = Card(W, H, 720, 520, L"Keyboard shortcuts");
    static const wchar_t* k[][2] = {
        {L"Ctrl+K", L"Command palette"}, {L"Ctrl+O", L"Open .torrent file"}, {L"Ctrl+V", L"Paste magnet / hash / path"}, {L"Ctrl+U", L"Add magnet links"}, {L"Ctrl+N", L"Create torrent"},
        {L"Ctrl+F", L"Search"}, {L"Ctrl+1\x2026" L"6", L"Switch filter"}, {L"Ctrl+D", L"Show / hide details"}, {L"Ctrl+T", L"Alternative speed"}, {L"Ctrl+,", L"Settings"},
        {L"Space", L"Pause / resume"}, {L"Enter", L"Open"}, {L"Del", L"Remove (undo for 5 s)"}, {L"Shift+Del", L"Remove and recycle files"}, {L"Ctrl+A", L"Select all"},
        {L"Ctrl+C", L"Copy magnet link"}, {L"Ctrl+\x2191 / \x2193", L"Move in queue"}, {L"Ctrl+E", L"Torrent options"}, {L"Ctrl+R", L"Verify data"}, {L"F5", L"Find more peers"},
        {L"?", L"This list"}, {L"Ctrl+Q", L"Quit"} };
    int n = sizeof k / sizeof k[0]; float x = c.l + 28, y0 = c.t + 66, colW = (c.w() - 56) / 2;
    for (int i = 0; i < n; i++) {
        float cx = x + (i % 2) * colW, y = y0 + (i / 2) * 36;
        float kw = D::TextW(k[i][0], 12, 600) + 18; RectF kr = RW(cx, y + 4, kw, 26);
        D::FillR(kr, 6, 0xFFFFFF, 0.06f); D::StrokeR(kr, 6, C::border2); D::Text(k[i][0], kr, C::text, 12, 600, D::CENTER);
        D::Text(k[i][1], RW(cx + kw + 12, y, colW - kw - 20, 34), C::text2, 13);
    }
}

struct PalItem { std::wstring label, hint; int act; int torrent; };
static std::vector<PalItem> PaletteItems() {
    static const struct { const wchar_t* l; const wchar_t* h; int a; } cmds[] = {
        {L"Open .torrent file", L"Ctrl+O", A_OPEN_FILE}, {L"Add magnet links", L"Ctrl+U", A_ADD_MAGNET}, {L"Paste from clipboard", L"Ctrl+V", A_PASTE}, {L"Create new torrent", L"Ctrl+N", A_CREATE},
        {L"Pause selected", L"Space", A_PAUSE}, {L"Resume selected", L"Space", A_RESUME}, {L"Pause all", L"", A_PAUSE_ALL}, {L"Resume all", L"", A_RESUME_ALL},
        {L"Toggle alternative speed limits", L"Ctrl+T", A_ALT_SPEED}, {L"Play now (stream in order)", L"", A_PLAY}, {L"Toggle sequential download", L"", A_SEQUENTIAL},
        {L"Force start", L"", A_FORCE}, {L"Torrent options & limits", L"Ctrl+E", A_OPTIONS}, {L"Show in folder", L"Enter", A_OPEN_FOLDER}, {L"Copy magnet link", L"Ctrl+C", A_COPY_MAGNET},
        {L"Save .torrent file", L"", A_EXPORT}, {L"Verify local data", L"Ctrl+R", A_RECHECK}, {L"Find more peers now", L"F5", A_REANNOUNCE}, {L"Add trackers", L"", A_ADD_TRACKERS},
        {L"Remove", L"Del", A_REMOVE}, {L"Remove and recycle files", L"Shift+Del", A_REMOVE_DATA}, {L"Settings", L"Ctrl+,", A_SETTINGS}, {L"Keyboard shortcuts", L"?", A_SHORTCUTS},
        {L"Make BITTI the default torrent app", L"", A_DEFAULT_APP}, {L"Check for updates", L"", A_UPDATE}, {L"About BITTI", L"", A_ABOUT},
        {L"Search open sources", L"Ctrl+Shift+F", A_SEARCH}, {L"Torrent tools (inspect, verify, edit)", L"", A_TOOLS}, {L"Stream in player (VLC)", L"", A_STREAM}, {L"Copy stream link", L"", A_COPY_STREAM}, {L"Hand over to aria2", L"", A_HAND_ARIA2}, {L"Hand over to WebTorrent", L"", A_HAND_WT}, {L"Statistics", L"", A_STATS}, {L"RSS feeds", L"", A_RSS_VIEW}, {L"Add RSS feed", L"", A_RSS_ADD_FEED}, {L"RSS download rules", L"", A_RSS_RULES},
        {L"Refresh RSS feeds", L"", A_RSS_REFRESH}, {L"Choose list columns", L"", A_COLUMNS}, {L"Show all torrents", L"Ctrl+1", A_FILTER_BASE}, {L"Show downloading", L"Ctrl+2", A_FILTER_BASE + 1},
        {L"Show seeding", L"Ctrl+3", A_FILTER_BASE + 2}, {L"Show completed", L"Ctrl+4", A_FILTER_BASE + 3}, {L"Quit BITTI", L"Ctrl+Q", A_QUIT} };
    std::wstring q = EditText(1); for (auto& ch : q) ch = towlower(ch);
    std::vector<PalItem> v;
    for (auto& c : cmds) { std::wstring l = c.l; for (auto& ch : l) ch = towlower(ch); if (q.empty() || l.find(q) != std::wstring::npos) v.push_back({c.l, c.h, c.a, 0}); }
    if (!q.empty()) for (auto& t : G.list) { std::wstring n = t.name; for (auto& ch : n) ch = towlower(ch); if (n.find(q) != std::wstring::npos && v.size() < 40) v.push_back({t.name, L"Go to torrent", 0, t.id}); }
    return v;
}
static void DrawPalette(float W, float H) {
    D::Fill(R(0, 0, W, H), 0x000000, 0.5f); G.hits.push_back({R(0, 0, W, H), H_MODAL_BG, 0, 0, L""});
    float cw = std::min(620.f, W - 60); RectF c = RW((W - cw) / 2, 90, cw, 430);
    D::FillR(c.inset(-1), 15, 0x000000, 0.4f); D::FillR(c, 14, C::panel); D::StrokeR(c, 14, C::border2); G.hits.push_back({c, H_MODAL_BG, 1, 0, L""});
    D::Icon(IC::Search, RW(c.l + 14, c.t + 10, 26, 40), C::faint, 14);
    MEdit* e = FindEdit(1);
    if (e) { RectF in = RW(c.l + 46, c.t + 21, c.w() - 70, 18); if (e->r.l != in.l || e->r.t != in.t) { SetWindowPos(e->h, HWND_TOP, (int)Px(in.l), (int)Px(in.t), (int)Px(in.w()), (int)Px(in.h()), SWP_NOACTIVATE); e->r = in; } if (!IsWindowVisible(e->h)) ShowWindow(e->h, SW_SHOWNA); }
    D::Line(c.l, c.t + 58, c.r, c.t + 58, C::border);
    std::vector<PalItem> items = PaletteItems(); if (M.sel >= (int)items.size()) M.sel = std::max(0, (int)items.size() - 1);
    float y = c.t + 64; int visible = (int)((c.h() - 74) / 36); int first = std::max(0, M.sel - visible + 1);
    for (int i = first; i < (int)items.size() && i < first + visible; i++) {
        RectF r = RW(c.l + 8, y, c.w() - 16, 34); bool on = i == M.sel;
        if (on) D::FillR(r, 8, C::sel);
        D::Icon(items[i].torrent ? IC::Document : IC::Command, RW(r.l + 6, r.t, 26, 34), on ? C::accent : C::faint, 13);
        D::Text(items[i].label, RW(r.l + 38, r.t, r.w() - 180, 34), C::text, 13, on ? 600 : 400);
        D::Text(items[i].hint, RW(r.r - 140, r.t, 130, 34), C::faint, 12, 500, D::RIGHT);
        G.hits.push_back({r, H_PALETTE_ROW, i, 0, L""}); y += 36;
    }
    if (items.empty()) D::Text(L"No matches", RW(c.l, c.t + 80, c.w(), 30), C::faint, 13, 400, D::CENTER);
}
static void RunPalette(int idx) {
    std::vector<PalItem> items = PaletteItems(); if (idx < 0 || idx >= (int)items.size()) return;
    PalItem it = items[idx]; CloseModal();
    if (it.torrent) { G.rssView = false; G.sel = {it.torrent}; G.focus = it.torrent; G.filter = 0; G.category.clear(); G.search.clear(); SetWindowTextW(G.searchBox, L""); Invalidate(); }
    else DoAction(it.act);
}

static void DrawCountdown(float W, float H) {
    unsigned long long el = GetTickCount64() - M.countdownStart; int left = std::max(0, 60 - (int)(el / 1000));
    static const wchar_t* what[] = { L"", L"Sleeping", L"Shutting down", L"Quitting BITTI", L"Hibernating", L"Locking the PC", L"Restarting" };
    RectF c = Card(W, H, 480, 260, L"All downloads finished");
    D::Text(std::wstring(what[std::max(0, std::min(6, G.set.doneAction))]) + L" in " + std::to_wstring(left) + L" seconds", RW(c.l + 24, c.t + 70, c.w() - 48, 30), C::text, 20, 650);
    RectF pb = RW(c.l + 24, c.t + 118, c.w() - 48, 6); D::FillR(pb, 3, C::border); D::FillR(RW(pb.l, pb.t, pb.w() * left / 60.f, 6), 3, C::warn);
    RectF foot = RW(c.l, c.b - 64, c.w(), 64);
    Btn(RW(c.r - 24 - 110 - 10 - 110, foot.t + 14, 110, 36), L"Cancel", 1); Btn(RW(c.r - 24 - 110, foot.t + 14, 110, 36), L"Do it now", 2, 2);
    SetTimer(g_hwnd, 3, 250, nullptr);
}

// ------------------------------------------------------------- RSS feed, RSS rules, statistics
static void DrawRssFeed(float W, float H) {
    bool edit = M.param != 0;
    RectF c = Card(W, H, 600, edit ? 420 : 370, edit ? L"Edit feed" : L"Add RSS feed", L"BITTI checks the feed in the background and applies your download rules.");
    float x = c.l + 24, w = c.w() - 48, y = c.t + 80;
    Label(x, y, w, L"Feed address", L"RSS 2.0 or Atom"); y += 22; Field(1, RW(x, y, w, 36)); y += 52;
    Label(x, y, w, L"Check every", L"minutes \x00B7 at least 5"); y += 22; Field(2, RW(x, y, 110, 36));
    static const int ivs[] = { 15, 30, 60, 180 }; static const wchar_t* ivn[] = { L"15 min", L"30 min", L"1 hour", L"3 hours" };
    float cx = x + 124; int cur = EditInt(2, 0);
    for (int i = 0; i < 4; i++) { float cw = D::TextW(ivn[i], 12, 600) + 26; Chip(RW(cx, y + 5, cw, 26), ivn[i], 400 + i, cur == ivs[i]); cx += cw + 6; }
    y += 52;
    if (edit) Toggle(x, y, w, L"Check this feed", L"Paused feeds keep their items but stop refreshing", 1, M.tog[1]);
    RectF foot = RW(c.l, c.b - 64, c.w(), 64); D::Line(foot.l, foot.t, foot.r, foot.t, C::border);
    if (!M.note.empty()) D::Text(M.note, RW(c.l + 24, foot.t, c.w() - 290, 64), C::err, 12.5f);
    Btn(RW(c.r - 24 - 110 - 10 - 96, foot.t + 14, 96, 36), L"Cancel", 1); Btn(RW(c.r - 24 - 110, foot.t + 14, 110, 36), edit ? L"Save" : L"Add feed", 2, 1);
}

static void DrawRssRules(float W, float H) {
    RectF c = Card(W, H, 940, 650, L"Download rules", L"New feed items that match a rule are added automatically.");
    RectF foot = RW(c.l, c.b - 64, c.w(), 64);
    // ---- rule list
    float lx = c.l + 16, lw = 240, ly = c.t + 78;
    Btn(RW(lx, ly, lw, 34), L"+  New rule", 30, 0); ly += 44;
    D::Line(c.l + lw + 32, c.t + 70, c.l + lw + 32, foot.t, C::border);
    RectF lr = R(lx, ly, lx + lw, foot.t - 10);
    float total = M.rules.size() * 46.f; M.scroll = std::max(0.f, std::min(M.scroll, std::max(0.f, total - lr.h())));
    D::PushClip(lr);
    for (int i = 0; i < (int)M.rules.size(); i++) {
        float ry = lr.t + i * 46 - M.scroll; if (ry > lr.b) break; if (ry + 46 < lr.t) continue;
        RectF row = RW(lx, ry, lw, 42); bool on = i == M.ruleSel;
        bool hot = G.hot >= 0 && G.hot < (int)G.hits.size() && G.hits[G.hot].kind == H_MODAL_RULE && G.hits[G.hot].a == i;
        if (on) D::FillR(row, 8, C::sel); else if (hot) D::FillR(row, 8, C::hover);
        const rss::Rule& r = M.rules[i];
        std::wstring name = on ? EditText(1) : r.name; if (name.empty()) name = L"Untitled rule";
        D::Circle(row.l + 16, row.t + 21, 4, r.enabled ? C::seed : C::paused);
        D::Text(name, RW(row.l + 30, row.t + 4, row.w() - 38, 20), on ? C::text : 0xC6CCDA, 13, on ? 600 : 500);
        std::wstring must = on ? EditText(2) : r.must; bool noWords = must.find_first_not_of(L" \t") == std::wstring::npos;
        std::wstring sub = !r.enabled ? L"Off" : noWords ? L"Needs words to match" : (r.matched ? std::to_wstring(r.matched) + L" downloaded" : L"Nothing downloaded yet");
        D::Text(sub, RW(row.l + 30, row.t + 22, row.w() - 38, 16), C::faint, 11.5f);
        G.hits.push_back({Isect(row, lr), H_MODAL_RULE, i, 0, L""});
    }
    D::PopClip();
    // ---- editor
    float x = c.l + lw + 56, w = c.r - 24 - x, y = c.t + 78;
    if (M.ruleSel >= 0 && M.ruleSel < (int)M.rules.size()) {
        rss::Rule& r = M.rules[M.ruleSel];
        Label(x, y, w, L"Rule name"); y += 22; Field(1, RW(x, y, w - 160, 36)); Toggle(x + w - 140, y + 1, 140, L"Enabled", L"", 1, r.enabled); y += 50;
        Label(x, y, w, L"Must contain", L"all words \x00B7 | for or \x00B7 * wildcard"); y += 22; Field(2, RW(x, y, w, 36)); y += 50;
        Label(x, y, w, L"Must not contain"); y += 22; Field(3, RW(x, y, w, 36)); y += 50;
        Label(x, y, w, L"Feeds"); y += 22;
        const auto& feeds = rss::Feeds(); float cx = x;
        { float cw = D::TextW(L"All feeds", 12, 600) + 26; Chip(RW(cx, y, cw, 28), L"All feeds", 500, r.feedId == 0); cx += cw + 6; }
        for (size_t i = 0; i < feeds.size() && i < 40; i++) {
            std::wstring n = feeds[i].title.empty() ? feeds[i].url : feeds[i].title; if (n.size() > 26) n = n.substr(0, 25) + L"\x2026";
            float cw = D::TextW(n, 12, 600) + 26; if (cx + cw > x + w) break;
            Chip(RW(cx, y, cw, 28), n, 501 + (int)i, r.feedId == feeds[i].id); cx += cw + 6;
        }
        if (r.feedId < 0) D::Text(L"Its feed was removed \x2014 pick another", RW(cx + 6, y, x + w - cx - 6, 28), C::warn, 12);
        y += 42;
        float hw = (w - 20) / 2;
        Label(x, y, hw, L"Category"); Label(x + hw + 20, y, hw, L"Save to"); y += 22;
        Field(4, RW(x, y, hw, 36)); Field(5, RW(x + hw + 20, y, hw - 104, 36)); Btn(RW(x + w - 96, y, 96, 36), L"Browse\x2026", 10); y += 50;
        // live preview of what the rule picks up
        rss::Rule probe = r; probe.must = EditText(2); probe.mustNot = EditText(3);
        int total = 0, hits = 0; std::vector<std::wstring> sample;
        for (auto& f : feeds) for (auto& it : f.items) { total++; if (rss::Matches(probe, it, f.id)) { hits++; if (sample.size() < 4) sample.push_back(it.title); } }
        RectF pv = R(x, y, x + w, foot.t - 12);
        D::FillR(pv, 10, C::canvas); D::StrokeR(pv, 10, C::border);
        D::Text(L"Preview", RW(pv.l + 14, pv.t + 8, 100, 18), C::faint, 11, 600);
        bool empty = probe.must.find_first_not_of(L" \t") == std::wstring::npos;
        std::wstring summary = total == 0 ? L"No feed items yet \x2014 the preview fills in after the first refresh" : (L"Matches " + std::to_wstring(hits) + L" of " + std::to_wstring(total) + L" current items");
        D::Text(summary, RW(pv.l + 90, pv.t + 8, pv.w() - 104, 18), hits ? C::accent : C::text2, 12, 600, D::RIGHT);
        float sy = pv.t + 30;
        if (empty) { D::Text(L"Add at least one word to start matching (* on its own takes every item)", RW(pv.l + 14, sy, pv.w() - 28, 22), C::warn, 12.5f, 500); sy += 24; }
        for (auto& t : sample) { if (sy + 22 > pv.b - 4) break; D::Icon(IC::Check, RW(pv.l + 12, sy, 18, 22), C::accent, 10); D::Text(t, RW(pv.l + 34, sy, pv.w() - 48, 22), C::text, 12.5f); sy += 23; }
    } else {
        D::Text(L"No rules", RW(x, y + 120, w, 26), C::text2, 15, 600, D::CENTER);
    }
    D::Line(foot.l, foot.t, foot.r, foot.t, C::border);
    if (M.ruleSel >= 0) Btn(RW(c.l + 16, foot.t + 14, 130, 36), L"Delete rule", 31, 0);
    Btn(RW(c.r - 24 - 110 - 10 - 96, foot.t + 14, 96, 36), L"Cancel", 1); Btn(RW(c.r - 24 - 110, foot.t + 14, 110, 36), L"Save rules", 2, 1);
}

static void MiniCard(const RectF& r, const std::wstring& label, const std::wstring& value, UINT32 vc, const std::wstring& sub = L"") {
    D::FillR(r, 10, C::canvas); D::StrokeR(r, 10, C::border);
    D::Text(label, RW(r.l + 14, r.t + 10, r.w() - 20, 16), C::faint, 11, 600);
    D::Text(value, RW(r.l + 14, r.t + 28, r.w() - 20, 26), vc, 18, 650);
    if (!sub.empty()) D::Text(sub, RW(r.l + 14, r.t + 54, r.w() - 20, 16), C::text2, 11.5f);
}
static std::wstring Duration(int64_t s) {
    wchar_t b[64];
    if (s < 3600) swprintf(b, 64, L"%lldm", (long long)(s / 60));
    else if (s < 86400) swprintf(b, 64, L"%lldh %lldm", (long long)(s / 3600), (long long)(s % 3600 / 60));
    else swprintf(b, 64, L"%lldd %lldh", (long long)(s / 86400), (long long)(s % 86400 / 3600));
    return b;
}
static std::wstring RatioStr(int64_t up, int64_t down) { if (down <= 0) return up > 0 ? L"\x221E" : L"\x2014"; wchar_t b[32]; swprintf(b, 32, L"%.2f", (double)up / (double)down); return b; }
static void DrawStats(float W, float H) {
    AllTimeStats a = StatsGet();
    RectF c = Card(W, H, 700, 560, L"Statistics", L"Counting since " + DateStr(a.since));
    float x = c.l + 24, w = c.w() - 48, y = c.t + 80, cw = (w - 20) / 3;
    D::Text(L"All time", RW(x, y, w, 18), C::text2, 12, 600); y += 24;
    double avg = a.activeSecs > 0 ? (double)a.down / (double)a.activeSecs : 0;
    MiniCard(RW(x, y, cw, 76), L"Downloaded", FormatSize(a.down), C::accent, avg >= 1 ? L"avg " + FormatRate(avg) : L"");
    MiniCard(RW(x + cw + 10, y, cw, 76), L"Uploaded", FormatSize(a.up), C::seed);
    MiniCard(RW(x + 2 * (cw + 10), y, cw, 76), L"Share ratio", RatioStr(a.up, a.down), a.down > 0 && a.up >= a.down ? C::seed : C::text, a.down > 0 && a.up >= a.down ? L"Giving back \x2713" : L"");
    y += 86;
    MiniCard(RW(x, y, cw, 76), L"Torrents completed", std::to_wstring(a.completed), C::text);
    MiniCard(RW(x + cw + 10, y, cw, 76), L"Time active", Duration(a.activeSecs), C::text, L"While BITTI was open");
    MiniCard(RW(x + 2 * (cw + 10), y, cw, 76), L"In your list", std::to_wstring(G.list.size()), C::text, std::to_wstring(std::count_if(G.list.begin(), G.list.end(), [](const TorrentSnap& t) { return t.state == TS_SEEDING; })) + L" seeding");
    y += 100;
    D::Text(L"This session", RW(x, y, w, 18), C::text2, 12, 600); y += 24;
    MiniCard(RW(x, y, cw, 76), L"Downloaded", FormatSize(G.stats.sessDown), C::accent, FormatRate(G.stats.dlRate));
    MiniCard(RW(x + cw + 10, y, cw, 76), L"Uploaded", FormatSize(G.stats.sessUp), C::seed, FormatRate(G.stats.ulRate));
    MiniCard(RW(x + 2 * (cw + 10), y, cw, 76), L"Session ratio", RatioStr(G.stats.sessUp, G.stats.sessDown), C::text);
    y += 86;
    MiniCard(RW(x, y, cw, 76), L"Uptime", Duration(SessionSecs()), C::text);
    MiniCard(RW(x + cw + 10, y, cw, 76), L"Connections", std::to_wstring(G.stats.peers), C::text);
    MiniCard(RW(x + 2 * (cw + 10), y, cw, 76), L"DHT nodes", G.set.dht ? std::to_wstring(G.stats.dhtNodes) : L"Off", C::text);
    RectF foot = RW(c.l, c.b - 64, c.w(), 64); D::Line(foot.l, foot.t, foot.r, foot.t, C::border);
    Btn(RW(c.r - 24 - 110, foot.t + 14, 110, 36), M.param == 1 ? L"Back" : L"Close", 1);
    Btn(RW(c.l + 24, foot.t + 14, 190, 36), L"Download history\x2026", 4);
}

static void DrawProv(float W, float H) {
    RectF c = Card(W, H, 780, 580, L"Download history", L"A private, local record \x2014 nothing is sent anywhere");
    float x = c.l + 24, w = c.w() - 48, y = c.t + 76;
    if (g_provCache.empty()) D::Text(L"Completed downloads appear here with their source, info-hash, SHA-256 file hashes and verification status.", RW(x, y, w, 48), C::text2, 13, 400, D::LEFT, 1.f, true);
    size_t shown = std::min<size_t>(g_provCache.size(), 6);
    for (size_t i = 0; i < shown; i++) {
        const ProvRecord& r = g_provCache[i]; RectF row = RW(x, y, w, 74); D::FillR(row, 10, C::list); D::StrokeR(row, 10, C::border);
        std::wstring nm = r.name; if (nm.size() > 70) nm = nm.substr(0, 69) + L"\x2026";
        D::Text(nm, RW(row.l + 14, row.t + 8, w - 200, 20), C::text, 13.5f, 600); D::Text(DateStr(r.completed) + L" \x00B7 " + FormatSize(r.size), RW(row.l + 14, row.t + 8, w - 28, 20), C::text2, 12, 400, D::RIGHT);
        D::Text(L"\x2713 " + r.status, RW(row.l + 14, row.t + 29, w - 28, 18), C::seed, 12);
        D::Text(L"Source: " + r.source + L"  \x00B7  hash " + r.hashHex.substr(0, 16) + L"\x2026", RW(row.l + 14, row.t + 48, w - 28, 18), C::faint, 11.5f);
        y += 82;
    }
    if (g_provCache.size() > shown) D::Text(L"Showing the newest " + std::to_wstring(shown) + L" of " + std::to_wstring(g_provCache.size()) + L". Export the full list, with SHA-256 for every file, as CSV.", RW(x, y + 2, w, 20), C::text2, 12);
    RectF foot = RW(c.l, c.b - 64, c.w(), 64); D::Line(foot.l, foot.t, foot.r, foot.t, C::border);
    Btn(RW(c.r - 24 - 110, foot.t + 14, 110, 36), L"Close", 1); Btn(RW(c.r - 24 - 110 - 10 - 150, foot.t + 14, 150, 36), L"Export CSV\x2026", 3);
}

void DrawModal(float W, float H) {
    switch (M.kind) {
    case M_ADD: if (!g_addQueue.empty()) DrawAdd(W, H); break;
    case M_MAGNET: DrawMagnet(W, H); break;
    case M_SETTINGS: DrawSettings(W, H); break;
    case M_CREATE: DrawCreate(W, H); break;
    case M_REMOVE: DrawRemove(W, H); break;
    case M_OPTIONS: DrawOptions(W, H); break;
    case M_TRACKERS: DrawTrackers(W, H); break;
    case M_ABOUT: DrawAbout(W, H); break;
    case M_SHORTCUTS: DrawShortcuts(W, H); break;
    case M_PALETTE: DrawPalette(W, H); break;
    case M_DONE_COUNTDOWN: DrawCountdown(W, H); break;
    case M_RSS_FEED: DrawRssFeed(W, H); break;
    case M_RSS_RULES: DrawRssRules(W, H); break;
    case M_STATS: DrawStats(W, H); break;
    case M_PROV: DrawProv(W, H); break;
    case M_SEARCH: DrawSearch(W, H); break;
    case M_TOOLS: DrawTools(W, H); break;
    }
}

// ------------------------------------------------------------- actions
static std::vector<std::string> Lines(const std::wstring& s) {
    std::vector<std::string> v; size_t p = 0;
    while (p < s.size()) { size_t e = s.find_first_of(L"\r\n", p); std::wstring l = s.substr(p, e == std::wstring::npos ? std::wstring::npos : e - p); p = e == std::wstring::npos ? s.size() : e + 1;
        while (!l.empty() && iswspace(l.back())) l.pop_back(); while (!l.empty() && iswspace(l[0])) l.erase(0, 1); if (!l.empty()) v.push_back(ToUtf8(l)); }
    return v;
}

static bool AddOne(PendingAdd& pa, const std::wstring& dir, const std::wstring& cat) {
    std::wstring err; int id;
    if (pa.isMagnet) id = eng::AddMagnet(pa.magnet, dir, !M.tog[1], err, cat);
    else id = eng::AddTorrentData(pa.data, dir, !M.tog[1], err, &pa.prio, cat);
    if (!id) { ShowToast(err); return false; }
    if (M.tog[2]) eng::SetSequential(id, true);
    G.sel = {id}; G.focus = id; return true;
}

static DWORD WINAPI CreateWorker(LPVOID arg) {
    CJob* j = (CJob*)arg; std::wstring err;
    j->ok = eng::CreateTorrentEx(j->src, j->tr, j->comment, j->priv, j->piece, j->mode, j->out, &j->prog, &j->cancel, err);
    j->err = err; j->done = true; PostMessageW(g_hwnd, WM_TIMER, 1, 0);
    JobRelease(j); return 0;
}

static void CancelModal();
static void Primary() {
    Settings s = eng::GetSettings();
    switch (M.kind) {
    case M_ADD: {
        std::wstring dir = EditText(1), cat = EditText(2);
        if (dir.empty()) dir = s.downloadDir;
        if (s.askOnAdd != M.tog[3]) { s.askOnAdd = M.tog[3]; eng::SetSettings(s); }
        PendingAdd pa = g_addQueue.front(); g_addQueue.erase(g_addQueue.begin());
        if (AddOne(pa, dir, cat)) ShowToast(L"Added " + pa.name);
        if (!g_addQueue.empty()) { M.scroll = 0; Inval(); return; }
        CloseModal();
    } break;
    case M_MAGNET: {
        std::wstring dir = EditText(2); if (dir.empty()) dir = s.downloadDir; int n = 0; std::wstring err;
        for (auto& l : Lines(EditText(1))) {
            std::string m = l; if (m.size() == 40 || m.size() == 32) m = "magnet:?xt=urn:btih:" + m;
            int id = eng::AddMagnet(m, dir, !M.tog[1], err); if (id) { n++; G.sel = {id}; G.focus = id; } else ShowToast(err);
        }
        if (n) { ShowToast(n == 1 ? L"Magnet link added" : std::to_wstring(n) + L" magnet links added"); CloseModal(); }
    } break;
    case M_SETTINGS: HarvestSettingsPage(); M.S.altSpeed = eng::GetSettings().altSpeed; eng::SetSettings(M.S);
        if (M.tog[8] != StartupEnabled()) SetStartup(M.tog[8]);
        CenterAfterSave(); ShowToast(L"Settings saved"); CloseModal(); break;
    case M_RSS_FEED: {
        std::wstring url = EditText(1); while (!url.empty() && iswspace(url.back())) url.pop_back(); while (!url.empty() && iswspace(url[0])) url.erase(0, 1);
        if (_wcsnicmp(url.c_str(), L"feed://", 7) == 0) url = L"https://" + url.substr(7);
        if (_wcsnicmp(url.c_str(), L"http://", 7) != 0 && _wcsnicmp(url.c_str(), L"https://", 8) != 0) { M.note = L"Enter a web address starting with http:// or https://"; Inval(); return; }
        int iv = std::max(5, std::min(1440, EditInt(2, 30)));
        if (M.param) { rss::EditFeed(M.param, url, iv, M.tog[1]); ShowToast(L"Feed updated"); }
        else { rss::AddFeed(url, iv); G.rssView = true; ShowToast(L"Feed added \x2014 fetching it now"); }
        CloseModal();
    } break;
    case M_RSS_RULES: {
        HarvestRule();
        std::vector<rss::Rule> keep;
        for (size_t i = 0; i < M.rules.size(); i++) {
            rss::Rule r = M.rules[i]; while (!r.name.empty() && iswspace(r.name.back())) r.name.pop_back();
            if (r.name.empty()) r.name = L"Rule " + std::to_wstring(i + 1);
            for (auto& k : keep) if (k.name == r.name) { r.name += L" (" + std::to_wstring(i + 1) + L")"; break; } // names identify rules
            keep.push_back(r);
        }
        CloseModal();
        ShowToast(keep.empty() ? L"Rules saved" : std::to_wstring(keep.size()) + (keep.size() == 1 ? L" rule saved" : L" rules saved"));
        rss::SetRules(keep); // may start downloads right away; its own notice then replaces the one above
    } break;
    case M_CREATE: {
        M.src = EditText(1); if (M.src.empty() || GetFileAttributesW(M.src.c_str()) == INVALID_FILE_ATTRIBUTES) { M.note = L"Choose a file or folder that exists"; Inval(); return; }
        std::wstring nm = M.src; while (!nm.empty() && nm.back() == L'\\') nm.pop_back(); nm = nm.substr(nm.find_last_of(L'\\') + 1) + L".torrent";
        wchar_t buf[MAX_PATH] = {}; wcsncpy(buf, nm.c_str(), MAX_PATH - 1);
        OPENFILENAMEW of = { sizeof of }; of.hwndOwner = g_hwnd; of.lpstrFilter = L"Torrent files (*.torrent)\0*.torrent\0"; of.lpstrFile = buf; of.nMaxFile = MAX_PATH; of.lpstrDefExt = L"torrent"; of.Flags = OFN_OVERWRITEPROMPT;
        if (!GetSaveFileNameW(&of)) return;
        static const int64_t sizes[] = { 0, 256 * 1024, 1024 * 1024, 4 * 1024 * 1024, 16 * 1024 * 1024 };
        CJob* j = new CJob; j->src = M.src; j->out = buf; j->tr = Lines(EditText(2)); j->comment = ToUtf8(EditText(3)); j->priv = M.tog[1]; j->seed = M.tog[2]; j->piece = sizes[M.pieceChoice]; j->mode = M.choice;
        M.note.clear();
        HANDLE th = CreateThread(nullptr, 0, CreateWorker, j, 0, nullptr);
        if (th) { CloseHandle(th); M.job = j; } else { delete j; M.note = L"Could not start hashing"; }
    } break;
    case M_REMOVE: { std::vector<int> ids = SelectedIds(); bool del = M.tog[1]; CloseModal(); if (del) { for (int id : ids) eng::Remove(id, true); ShowToast(ids.size() == 1 ? L"Removed \x2014 files moved to the Recycle Bin" : std::to_wstring(ids.size()) + L" torrents removed \x2014 files in the Recycle Bin"); G.sel.clear(); } else SoftRemove(ids); } break;
    case M_OPTIONS: eng::SetTorrentLimits(M.param, std::max(0, EditInt(1, 0)), std::max(0, EditInt(2, 0))); eng::SetCategory(M.param, EditText(3)); eng::SetSequential(M.param, M.tog[1]); eng::SetForceStart(M.param, M.tog[2]); ShowToast(L"Options saved"); CloseModal(); break;
    case M_TRACKERS: { auto l = Lines(EditText(1)); eng::AddTrackers(M.param, l); eng::Reannounce(M.param); ShowToast(std::to_wstring(l.size()) + L" tracker(s) added"); CloseModal(); } break;
    case M_PALETTE: RunPalette(M.sel); break;
    case M_DONE_COUNTDOWN: { int a = G.set.doneAction; CloseModal(); RunDoneAction(); (void)a; } break;
    case M_ABOUT: case M_SHORTCUTS: case M_PROV: CloseModal(); break;
    case M_SEARCH: SearchGo(); break;
    case M_TOOLS: ToolsBtn(93); break;
    case M_STATS: CancelModal(); break;
    }
}

void ModalToolsFor(const std::wstring& path) { ToolsOpenFor(path); }
void ModalCreateFor(const std::wstring& src) { OpenModal(M_CREATE, 0); if (M.kind == M_CREATE) SetEdit(1, src); }

void ModalTick() {
    // state changes happen here (timer), never during painting
    CenterTick();
    if (M.kind == M_ADD && g_addQueue.empty()) { CloseModal(); return; }
    if (M.kind == M_OPTIONS && !Snap(M.param)) { CloseModal(); return; }
    if (M.kind == M_RSS_FEED && M.param && !rss::FindFeed(M.param)) { CloseModal(); return; }
    if (M.kind == M_DONE_COUNTDOWN && GetTickCount64() - M.countdownStart >= 60000) { CloseModal(); RunDoneAction(); return; }
    if (M.kind == M_CREATE && M.job && M.job->done) {
        CJob* j = M.job; M.job = nullptr;
        bool ok = j->ok, seed = j->seed; std::wstring src = j->src, out = j->out, err = j->err; JobRelease(j);
        if (ok) {
            if (seed) {
                std::wstring parent = src; while (!parent.empty() && parent.back() == L'\\') parent.pop_back(); parent = parent.substr(0, parent.find_last_of(L'\\'));
                std::wstring e2; int id = eng::AddTorrentFile(out, parent, false, e2); if (id) { G.sel = {id}; G.focus = id; }
            }
            ShowToast(seed ? L"Torrent created \x2014 verifying and seeding" : L"Torrent created");
            CloseModal(); return;
        } else { M.note = err; Inval(); }
    }
    if (M.kind != M_NONE) Inval();
}

static void CancelModal();
void ModalClick(const Hit& h) {
    switch (h.kind) {
    case H_MODAL_BG: if (h.a == 1 && h.b) { if (MEdit* e = FindEdit(h.b)) SetFocus(e->h); return; }
        if (h.a == 0 && M.kind != M_ADD && M.kind != M_CREATE && M.kind != M_SETTINGS && M.kind != M_RSS_RULES) CancelModal(); return; // click outside
    case H_MODAL_NAV: if (M.kind == M_SETTINGS && h.a != M.page) { HarvestSettingsPage(); M.page = h.a; BuildSettingsPage(); } break;
    case H_MODAL_CHK:
        if (M.kind == M_SETTINGS && M.page >= CENTER_FIRST) { CenterChk(h.a); }
        else if (M.kind == M_SETTINGS) {
            Settings& S = M.S;
            if (M.page == 0 && h.a == 8) M.tog[8] = !M.tog[8];
            if (M.page == 0 && h.a == 31) S.XSet("done_toast", S.XBool("done_toast", true) ? 0 : 1);
            if (M.page == 0 && h.a == 32) S.XSet("clip_offer", S.XBool("clip_offer", true) ? 0 : 1);
            if (M.page == 0 && h.a == 33) S.XSet("fake_guard", S.XBool("fake_guard", true) ? 0 : 1);
            if (M.page == 0) { if (h.a == 1) S.askOnAdd = !S.askOnAdd; if (h.a == 2) S.startPaused = !S.startPaused; if (h.a == 3) S.notify = !S.notify; if (h.a == 4) S.trayOnClose = !S.trayOnClose; if (h.a == 5) S.preventSleep = !S.preventSleep; if (h.a == 6) S.motw = !S.motw; }
            if (M.page == 1 && h.a == 7) S.schedEnabled = !S.schedEnabled;
            if (M.page == 2) { if (h.a == 1) S.upnp = !S.upnp; if (h.a == 2) S.dht = !S.dht; if (h.a == 3) S.pex = !S.pex; if (h.a == 4) S.utp = !S.utp; if (h.a == 5) S.XSet("offline", S.XBool("offline", false) ? 0 : 1); }
            if (M.page == 4) { if (h.a == 10) S.addPublicTrackers = !S.addPublicTrackers; if (h.a == 11) S.lsd = !S.lsd; if (h.a == 12) S.ipFilter = !S.ipFilter; if (h.a == 13) S.metadataCache = !S.metadataCache; if (h.a == 14) S.natpmp = !S.natpmp; if (h.a == 17) S.XSet("webrtc", S.XBool("webrtc", true) ? 0 : 1); }
            if (M.page == 5 && h.a == 20) S.dataLimitCountUp = !S.dataLimitCountUp;
        } else if (M.kind == M_RSS_RULES) { if (h.a == 1 && M.ruleSel >= 0 && M.ruleSel < (int)M.rules.size()) M.rules[M.ruleSel].enabled = !M.rules[M.ruleSel].enabled; }
        else M.tog[h.a] = !M.tog[h.a];
        break;
    case H_MODAL_CHIP:
        if (M.kind == M_SETTINGS && M.page >= CENTER_FIRST) { CenterChip(h.a); }
        else if (M.kind == M_SETTINGS) { if (h.a >= 100 && h.a < 107) M.S.schedDays ^= 1 << (h.a - 100); if (h.a >= 200 && h.a < 204) M.S.doneAction = h.a - 200; if (h.a >= 600 && h.a < 603) M.S.encryption = h.a - 600; if (h.a >= 700 && h.a < 704) M.S.dataLimitPeriod = h.a - 700; }
        else if (M.kind == M_CREATE) { if (h.a >= 330) M.choice = h.a - 330; else if (h.a >= 300) M.pieceChoice = h.a - 300; }
        else if (M.kind == M_RSS_FEED) { static const int ivs[] = { 15, 30, 60, 180 }; if (h.a >= 400 && h.a < 404) SetEdit(2, std::to_wstring(ivs[h.a - 400])); }
        else if (M.kind == M_RSS_RULES) {
            if (M.ruleSel >= 0 && M.ruleSel < (int)M.rules.size()) {
                const auto& feeds = rss::Feeds();
                if (h.a == 500) M.rules[M.ruleSel].feedId = 0;
                else if (h.a > 500 && h.a - 501 < (int)feeds.size()) M.rules[M.ruleSel].feedId = feeds[h.a - 501].id;
            }
        }
        else { std::vector<std::wstring> cats = Categories(); if (h.a < (int)cats.size()) SetEdit(M.kind == M_OPTIONS ? 3 : 2, cats[h.a]); }
        break;
    case H_MODAL_FILECHK: if (!g_addQueue.empty() && h.a < (int)g_addQueue.front().prio.size()) { int& p = g_addQueue.front().prio[h.a]; p = p ? 0 : 1; } break;
    case H_PALETTE_ROW: RunPalette(h.a); return;
    case H_MODAL_RULE:
        if (M.kind == M_RSS_RULES && h.a >= 0 && h.a < (int)M.rules.size() && h.a != M.ruleSel) { HarvestRule(); M.ruleSel = h.a; BuildRuleEdits(); FocusFirst(); }
        break;
    case H_MODAL_BTN:
        if (h.a == 1) { CancelModal(); return; }
        if (h.a == 2) { Primary(); return; }
        if (SearchBtn(h.a) || ToolsBtn(h.a) || CenterBtn(h.a)) { Inval(); return; }
        if (h.a == 3 && M.kind == M_ADD) { // add all queued with the same options
            std::wstring dir = EditText(1), cat = EditText(2); if (dir.empty()) dir = eng::GetSettings().downloadDir; int n = 0;
            while (!g_addQueue.empty()) { PendingAdd pa = g_addQueue.front(); g_addQueue.erase(g_addQueue.begin()); if (AddOne(pa, dir, cat)) n++; }
            ShowToast(std::to_wstring(n) + L" torrents added"); CloseModal(); return;
        }
        if (h.a == 4 && M.kind == M_STATS) { OpenModal(M_PROV, 0); return; }
        if (h.a == 3 && M.kind == M_PROV) {
            wchar_t buf[MAX_PATH * 2] = L"BITTI-download-history.csv"; OPENFILENAMEW of = { sizeof of }; of.hwndOwner = g_hwnd; of.lpstrFilter = L"CSV (Excel)\0*.csv\0"; of.lpstrFile = buf; of.nMaxFile = MAX_PATH * 2; of.lpstrDefExt = L"csv"; of.Flags = OFN_OVERWRITEPROMPT;
            if (GetSaveFileNameW(&of) && M.kind == M_PROV) ShowToast(eng::ExportProvenance(buf) ? L"History exported" : L"Couldn't write that file");
            return;
        }
        if (h.a == 10) {
            if (M.kind == M_CREATE) {
                wchar_t buf[MAX_PATH * 2] = {}; OPENFILENAMEW of = { sizeof of }; of.hwndOwner = g_hwnd; of.lpstrFilter = L"All files\0*.*\0"; of.lpstrFile = buf; of.nMaxFile = MAX_PATH * 2; of.Flags = OFN_FILEMUSTEXIST;
                if (GetOpenFileNameW(&of)) SetEdit(1, buf);
            } else if (M.kind == M_ABOUT) {
                PWSTR base = nullptr; SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &base); std::wstring d = std::wstring(base) + L"\\" APP_NAME_W; CoTaskMemFree(base);
                ShellExecuteW(nullptr, L"open", d.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            } else {
                int eid = M.kind == M_MAGNET ? 2 : (M.kind == M_RSS_RULES ? 5 : 1);
                std::wstring start = EditText(eid); if (start.empty()) start = eng::GetSettings().downloadDir;
                int kind = M.kind; std::wstring f = PickFolder(start);
                if (!f.empty() && M.kind == kind) SetEdit(eid, f); // the dialog pumps messages; make sure we are still the same modal
            }
        }
        if (h.a == 11) {
            if (M.kind == M_CREATE) { std::wstring f = PickFolder(L""); if (!f.empty()) SetEdit(1, f); }
            else if (M.kind == M_SETTINGS) { std::wstring f = PickFolder(EditText(2)); if (!f.empty()) SetEdit(2, f); }
        }
        if (M.kind == M_ABOUT && h.a == 15) { UpdateCheckNow(); return; }
        if (M.kind == M_ABOUT && h.a == 17) { ShellExecuteW(nullptr, L"open", APP_PAGE_W, nullptr, nullptr, SW_SHOWNORMAL); return; }
        if (M.kind == M_ABOUT && h.a == 16) { Settings s = eng::GetSettings(); s.XSet("auto_update", s.XBool("auto_update", true) ? 0 : 1); eng::SetSettings(s); return; }
        if (h.a == 12) SetDefaultApp();
        if (h.a == 17 && M.kind == M_SETTINGS) { Life_RegisterFileTypes(); Life_OpenDefaultAppsSettings(); }
        if (h.a == 14 && M.kind == M_SETTINGS) { HarvestSettingsPage(); g_stashS = M.S; g_stashPage = M.page; g_stashStartup = M.tog[8]; g_stashValid = true; OpenModal(M_STATS, 1); return; }
        if (h.a == 30 && M.kind == M_RSS_RULES) {
            HarvestRule(); rss::Rule r; r.name = L"New rule"; M.rules.push_back(r); M.ruleSel = (int)M.rules.size() - 1;
            M.scroll = std::max(0.f, M.rules.size() * 46.f - 300); BuildRuleEdits(); FocusFirst(); Inval(); return;
        }
        if (h.a == 31 && M.kind == M_RSS_RULES && M.ruleSel >= 0 && M.ruleSel < (int)M.rules.size()) {
            M.rules.erase(M.rules.begin() + M.ruleSel); M.ruleSel = std::min(M.ruleSel, (int)M.rules.size() - 1); BuildRuleEdits(); FocusFirst(); Inval(); return;
        }
        if (h.a == 13) SetEdit(1, std::to_wstring(40000 + GetTickCount() % 20000));
        if (h.a == 16 && M.kind == M_SETTINGS) {
            wchar_t buf[MAX_PATH * 2] = {}; OPENFILENAMEW of = { sizeof of }; of.hwndOwner = g_hwnd; of.lpstrFilter = L"Blocklists (*.dat;*.p2p;*.txt)\0*.dat;*.p2p;*.txt\0All files\0*.*\0"; of.lpstrFile = buf; of.nMaxFile = MAX_PATH * 2; of.Flags = OFN_FILEMUSTEXIST;
            if (GetOpenFileNameW(&of) && M.kind == M_SETTINGS) { SetEdit(1, buf); M.S.ipFilter = true; }
        }
        if (h.a == 15 && M.kind == M_SETTINGS && M.note != L"fw") {
            M.note = L"fw";
            HANDLE th = CreateThread(nullptr, 0, [](LPVOID) -> DWORD { CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE); bool ok = Life_AddFirewallRule(); CoUninitialize(); PostMessageW(g_hwnd, WM_APP + 11, ok, 0); return 0; }, nullptr, 0, nullptr);
            if (th) CloseHandle(th); else M.note.clear();
        }
        if (h.a == 20 && !g_addQueue.empty()) for (auto& p : g_addQueue.front().prio) p = 1;
        if (h.a == 21 && !g_addQueue.empty()) for (auto& p : g_addQueue.front().prio) p = 0;
        break;
    }
    Inval();
}

static void CancelModal() {
    if (M.kind == M_ADD && !g_addQueue.empty()) g_addQueue.erase(g_addQueue.begin());
    if (M.kind == M_STATS && M.param == 1 && g_stashValid) { // back to the settings the user was editing
        g_stashValid = false; OpenModal(M_SETTINGS);
        if (M.kind == M_SETTINGS) { M.S = g_stashS; M.page = g_stashPage; M.tog[8] = g_stashStartup; BuildSettingsPage(); FocusFirst(); }
        return;
    }
    g_stashValid = false; CloseModal();
}
bool ModalKey(WPARAM vk) {
    if (M.kind == M_NONE) return false;
    if (vk == VK_ESCAPE) { CancelModal(); return true; }
    if (vk == VK_RETURN) { HWND f = GetFocus(); for (auto& e : M.edits) if (e.h == f && e.multi) return false; Primary(); return true; }
    if (vk == VK_TAB && !M.edits.empty()) {
        HWND f = GetFocus(); int i = -1; for (int k = 0; k < (int)M.edits.size(); k++) if (M.edits[k].h == f) i = k;
        int n = (int)M.edits.size(); int j = GetKeyState(VK_SHIFT) < 0 ? (i <= 0 ? n - 1 : i - 1) : (i + 1) % n;
        SetFocus(M.edits[j].h); SendMessageW(M.edits[j].h, EM_SETSEL, 0, -1); Inval(); return true;
    }
    if (M.kind == M_PALETTE && (vk == VK_UP || vk == VK_DOWN)) { int n = (int)PaletteItems().size(); M.sel = std::max(0, std::min(n - 1, M.sel + (vk == VK_DOWN ? 1 : -1))); Inval(); return true; }
    return false;
}
void ModalWheel(float delta) { M.scroll = std::max(0.f, M.scroll + delta); Inval(); }
void ModalCommand(int id, int code) {
    if (M.kind == M_NONE) return;
    if (code == EN_SETFOCUS || code == EN_KILLFOCUS) Inval();
    if (code == EN_CHANGE) { if (M.kind == M_PALETTE) M.sel = 0; Inval(); }
    (void)id;
}

void OpenRemoveModal(bool del) { OpenModal(M_REMOVE, 0); M.tog[1] = del; }
