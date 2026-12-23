// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// gui.h - shared declarations for the BITTI user interface
#pragma once
#include "engine.h"
#include "brand.h"
#include <d2d1.h>
#include <dwrite.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commdlg.h>
#include <set>
#include <functional>
#include <algorithm>
#include <cmath>

// ---------------------------------------------------------------- palette (Linear-style stepped lightness)
namespace C {
    const UINT32 canvas = 0x0B0D12, sidebar = 0x0F1218, list = 0x0B0D12, panel = 0x141822, field = 0x1C212D, hover = 0x121620, sel = 0x18203A, border = 0x1E2330, border2 = 0x323A4D, raised = 0x222939;
    const UINT32 text = 0xF2F4F8, text2 = 0x9AA3B5, faint = 0x6B7488;
    const UINT32 accent = 0x5B7CFA, accent2 = 0x4767F0, seed = 0x4ADE80, paused = 0x9AA3B2, warn = 0xFFB547, err = 0xFF6B6B, check = 0xA78BFA;
    // Android-parity row palette (downloading blue, soft accent for selection, empty-track grey)
    const UINT32 dl = 0x7AA2FF, accentSoft = 0x8FA3FF, track = 0x232938;
}

// ---------------------------------------------------------------- icon glyphs (Segoe Fluent Icons / MDL2 Assets)
namespace IC {
    const wchar_t Play = 0xE768, Pause = 0xE769, Delete = 0xE74D, Folder = 0xE838, Add = 0xE710, Settings = 0xE713, Down = 0xE896, Up = 0xE898,
        Search = 0xE721, Link = 0xE71B, Check = 0xE73E, Close = 0xE8BB, Min = 0xE921, Max = 0xE922, Restore = 0xE923, ChevDown = 0xE70D, ChevUp = 0xE70E,
        ChevRight = 0xE76C, Copy = 0xE8C8, Refresh = 0xE72C, Info = 0xE946, Tag = 0xE8EC, Speed = 0xEC4A, Globe = 0xE774, People = 0xE716, Library = 0xE8F1,
        Done = 0xE930, Warning = 0xE7BA, Error = 0xEA39, Clock = 0xE823, Document = 0xE8A5, Keyboard = 0xE765, Lightning = 0xE945, More = 0xE712,
        Arrow = 0xE72A, Page = 0xE7C3, Filter = 0xE71C, Upload = 0xE898, Queue = 0xE8FD, Stream = 0xE714, Seed = 0xE896, Shield = 0xEA18, Magnet = 0xE71B,
        Pin = 0xE718, Grid = 0xE80A, Chart = 0xE9D2, Server = 0xE968, Command = 0xE756, Heart = 0xEB51, Cancel = 0xE711,
        Feed = 0xE701, Rule = 0xE8FD, Columns = 0xE8A9, Stats = 0xE9D2, Open = 0xE8A7, Wrench = 0xE90F;
}

// ---------------------------------------------------------------- drawing
struct RectF { float l, t, r, b; float w() const { return r - l; } float h() const { return b - t; } bool in(float x, float y) const { return x >= l && x < r && y >= t && y < b; } RectF inset(float d) const { return {l + d, t + d, r - d, b - d}; } RectF inset(float x, float y) const { return {l + x, t + y, r - x, b - y}; } };
static inline RectF R(float l, float t, float r, float b) { return {l, t, r, b}; }
static inline RectF RW(float x, float y, float w, float h) { return {x, y, x + w, y + h}; }
static inline RectF Isect(const RectF& a, const RectF& b) { return {std::max(a.l, b.l), std::max(a.t, b.t), std::min(a.r, b.r), std::min(a.b, b.b)}; } // hit rects of clipped rows

namespace D {
    extern ID2D1Factory* fac; extern IDWriteFactory* dw; extern ID2D1HwndRenderTarget* rt; extern ID2D1SolidColorBrush* br;
    extern float scale; extern std::wstring uiFont, iconFont;
    bool Init(); void EnsureTarget(HWND h); void Resize(UINT w, UINT h); void Release();
    void Fill(const RectF& r, UINT32 c, float a = 1.f);
    void FillR(const RectF& r, float rad, UINT32 c, float a = 1.f);
    void StrokeR(const RectF& r, float rad, UINT32 c, float w = 1.f, float a = 1.f);
    void Line(float x1, float y1, float x2, float y2, UINT32 c, float w = 1.f, float a = 1.f);
    void GradR(const RectF& r, float rad, UINT32 c1, UINT32 c2, bool horizontal = true, float a = 1.f);
    enum { LEFT = 0, CENTER = 1, RIGHT = 2 };
    void Text(const std::wstring& s, const RectF& r, UINT32 c, float size, int weight = 400, int align = LEFT, float a = 1.f, bool wrap = false);
    float TextW(const std::wstring& s, float size, int weight = 400);
    void Icon(wchar_t g, const RectF& r, UINT32 c, float size = 14.f, float a = 1.f);
    void Logo(const RectF& r);
    UINT32 Mix(UINT32 a, UINT32 b, float t);
    void PieceBar(const RectF& r, const std::string& map, UINT32 c, bool dim); // 64-cell map from the engine: present, on its way, with nobody
    void Circle(float cx, float cy, float rad, UINT32 c, float a = 1.f);
    void PushClip(const RectF& r); void PopClip();
    void Area(const std::vector<float>& v, const RectF& r, float maxV, UINT32 c, bool fill);
}

// ---------------------------------------------------------------- hit regions
enum HitKind { H_NONE = 0, H_BTN, H_ROW, H_HEAD, H_TAB, H_FILTER, H_CAT, H_SPLIT, H_FILEROW, H_FILECHK, H_FILEPRIO, H_MODAL_BTN, H_MODAL_CHK, H_MODAL_NAV, H_MODAL_ROW, H_MODAL_CHIP, H_MODAL_BG, H_MODAL_FILECHK, H_LINK, H_PALETTE_ROW, H_TOAST, H_BANNER, H_SCROLL,
               H_FIX, H_RSS_FEED, H_RSS_ITEM, H_RSS_DL, H_MODAL_RULE };
struct Hit { RectF r; int kind; int a; int b; std::wstring tip; };

// actions (shared by buttons, menus, palette, shortcuts)
enum Act {
    A_NONE = 0, A_OPEN_FILE, A_ADD_MAGNET, A_CREATE, A_SETTINGS, A_ABOUT, A_SHORTCUTS, A_PALETTE, A_RESUME, A_PAUSE, A_TOGGLE, A_REMOVE, A_REMOVE_DATA,
    A_OPEN_FOLDER, A_OPEN_ITEM, A_QUP, A_QDOWN, A_QTOP, A_QBOTTOM, A_RECHECK, A_REANNOUNCE, A_COPY_MAGNET, A_COPY_HASH, A_EXPORT, A_SEQUENTIAL, A_SUPERSEED, A_FORCE,
    A_OPTIONS, A_ADD_TRACKERS, A_PLAY, A_PAUSE_ALL, A_RESUME_ALL, A_ALT_SPEED, A_SELECT_ALL, A_FIND, A_TOGGLE_DETAILS, A_MIN, A_MAX, A_CLOSE, A_QUIT,
    A_ADD_MENU, A_MOVE, A_PASTE, A_SHOW, A_BANNER_ADD, A_BANNER_DISMISS, A_TOAST_ACTION, A_SET_CATEGORY, A_DEFAULT_APP, A_UPDATE,
    A_RSS_VIEW, A_RSS_ADD_FEED, A_RSS_RULES, A_RSS_REFRESH, A_STATS, A_FIX_ERROR, A_COLUMNS, A_STREAM, A_COPY_STREAM, A_SEARCH, A_TOOLS, A_HAND_ARIA2, A_HAND_WT, A_NEED_COPY, A_PARCEL_MAKE, A_PARCEL_IMPORT, A_FILTER_BASE = 1000
};

// ---------------------------------------------------------------- modal system
enum ModalKind { M_NONE = 0, M_ADD, M_MAGNET, M_SETTINGS, M_CREATE, M_REMOVE, M_OPTIONS, M_TRACKERS, M_ABOUT, M_SHORTCUTS, M_PALETTE, M_DONE_COUNTDOWN, M_RSS_FEED, M_RSS_RULES, M_STATS, M_PROV, M_SEARCH, M_TOOLS };

struct Toast { std::wstring text, action; std::function<void()> fn; std::wstring action2; std::function<void()> fn2; unsigned long long until = 0; };
struct PendingRemove { int id; bool del; unsigned long long until; };

struct AppState {
    std::vector<TorrentSnap> list; std::vector<int> view;
    std::set<int> sel; int anchor = -1, focus = -1;
    int filter = 0; std::wstring category; std::wstring search;
    int sortCol = -1; bool sortDesc = false;
    float listScroll = 0, detailScroll = 0, detailH = 336; bool detailOpen = true; int tab = 0;
    std::vector<Hit> hits; int hot = -1, down = -1; Hit downHit{}; size_t modalHitStart = 0; bool tracking = false;
    float mx = -1, my = -1; unsigned long long hoverStart = 0;
    bool dragSplit = false; float dragY = 0, dragH = 0; int dragScroll = 0; float dragScrollY = 0, dragScrollStart = 0;
    bool dropping = false;
    int detailId = 0; std::vector<FileSnap> files; std::vector<PeerSnap> peers; std::vector<TrackerSnap> trackers; std::vector<uint8_t> pieces;
    std::vector<float> histDl, histUl; EngineStats stats; Settings set;
    std::wstring clipMagnet, clipName, lastClipOffered;
    Toast toast; std::vector<PendingRemove> removing;
    std::map<int, int> play; std::map<int, unsigned long long> flash; std::map<int, float> anim;
    int64_t freeSpace = -1; bool wasDownloading = false;
    HWND searchBox = nullptr; HFONT editFont = nullptr; HBRUSH fieldBrush = nullptr;
    bool maximized = false, quitting = false, trayAdded = false;
    float listTop = 0, listBottom = 0, detailTop = 0, detailBottom = 0, listContentH = 0, detailContentH = 0;
    // premium features
    uint32_t colMask = 0x7D;          // visible torrent-list columns (bit = column id)
    bool kbdNav = false;              // draw the keyboard focus ring once the list is driven by keys
    bool rssView = false;             // main area shows the RSS reader instead of the torrent list
    float rssScroll = 0, rssFeedScroll = 0;
    bool ncHotMax = false, ncDownMax = false; // max button hover/press while Windows owns it (Snap Layouts)
    // custom scrollbars: 0 list, 1 details, 2 rss items (track rect and content height cached by the last paint)
    RectF sbTrack[3] = {}; float sbContent[3] = {0, 0, 0};
};
extern AppState G;
extern HWND g_hwnd; extern HINSTANCE g_inst;

// gui_main.cpp
void Invalidate();
void DoAction(int act, int param = 0);
std::vector<int> SelectedIds();
void UpdateCheckNow(); void UpdateDaily(); bool UpdateMessage(UINT m, LPARAM l); // gui_update.cpp
void ShowToast(const std::wstring& text, const std::wstring& action = L"", std::function<void()> fn = nullptr, int ms = 4000);
void ShowToast2(const std::wstring& text, const std::wstring& action, std::function<void()> fn, const std::wstring& action2, std::function<void()> fn2, int ms = 10000); // two-button toast
std::wstring PickFolder(const std::wstring& start);
bool IsMagnetText(const std::wstring& s);
std::wstring StateText(const TorrentSnap& t, UINT32* color);
void AddFromPath(const std::wstring& path);
void AddFromMagnet(const std::string& uri);
void SetDefaultApp();
float Dip(float px); float Px(float dip);
void NotifyBalloon(const std::wstring& title, const std::wstring& text);
std::wstring DateStr(int64_t unix);
float* ScrollVar(int which);
void DrawVScroll(int which, const RectF& track, float contentH, float scroll);
void ClipboardSetText(const std::wstring& s);
// default-app status (gui_extras.cpp): true when Windows' effective default handler is BITTI's ProgId
bool DefaultIsBitti(bool magnet);

// gui_extras.cpp - statistics, per-torrent sparklines, startup, edit helpers, generated icons
struct AllTimeStats { int64_t down = 0, up = 0, completed = 0, activeSecs = 0, since = 0; };
void StatsInit(const std::wstring& appDir);
void StatsTick();              // from RefreshAll (UI thread)
void StatsOnCompleted();
void StatsSave();
AllTimeStats StatsGet();
int64_t SessionSecs();
void SparkSample();            // from RefreshAll; samples at most once a second
void SparkGet(int id, std::vector<float>& dl, std::vector<float>& ul); // 120 samples, oldest first
bool StartupEnabled();
void SetStartup(bool on);
void StartupFixPath();
void InstallEditHelpers(HWND edit); // Ctrl+Backspace deletes the previous word, Ctrl+A selects all
HICON MakeGlyphIcon(int kind, int size); // 0 pause, 1 play, 2 gauge
int64_t NowUnix();

// gui_rss.cpp - RSS reader and auto-downloader
namespace rss {
    struct Item { int uid = 0; std::wstring title, link, url, guid; int64_t date = 0; bool magnet = false; std::wstring rule; };
    struct Feed { int id = 0; std::wstring url, title; int interval = 30; bool enabled = true; int64_t lastFetch = 0; std::wstring error; std::vector<Item> items; bool fetching = false; };
    struct Rule { std::wstring name, must, mustNot, category, saveDir; int feedId = 0; bool enabled = true; int matched = 0; };
    void Init(const std::wstring& appDir);
    void Shutdown();
    void Tick();                                   // from RefreshAll: schedules fetches, saves
    void OnJob(LPARAM job);                        // WM_RSS_JOB from a worker
    const std::vector<Feed>& Feeds();
    const std::vector<Rule>& Rules();
    const Feed* FindFeed(int id);
    int  AddFeed(const std::wstring& url, int interval);
    void EditFeed(int id, const std::wstring& url, int interval, bool enabled);
    void RemoveFeed(int id);
    void SetRules(const std::vector<Rule>& rules); // replaces and re-applies to every known item
    void Refresh(int feedId);                      // 0 = all
    bool Matches(const Rule& r, const Item& it, int feedId);
    int  NewMatches();                             // badge count for the sidebar
    void DrawToolbar(const RectF& r);
    void DrawBody(const RectF& r);
    bool Click(const Hit& h, bool dbl);
    bool RightClick(const Hit& h, int px, int py);
    bool Key(WPARAM vk);
    void Wheel(float x, float y, float delta);
    int  SelectedFeed();
}
static const UINT WM_RSS_JOB = WM_APP + 10;

// gui_modals.cpp
void OpenRemoveModal(bool del);
void OpenModal(int kind, int param = 0);
void CloseModal();
void DrawModal(float W, float H);
bool ModalKey(WPARAM vk);
void ModalClick(const Hit& h);
void ModalWheel(float delta);
void ModalCommand(int id, int code);
bool ModalActive();
int  ModalKindNow();
void ModalTick();
void ModalDpiChanged();
void ModalFirewallDone(bool ok);
void RunDoneAction();
void ModalCreateFor(const std::wstring& sourcePath); // Explorer "Create torrent with BITTI"
void ModalToolsFor(const std::wstring& torrentPath); // Explorer "Verify / Inspect with BITTI"

// add-dialog payload
struct PendingAdd { bool isMagnet = false; bytes data; std::wstring path; std::string magnet; std::wstring name; std::vector<FileSnap> files; std::vector<int> prio; std::wstring hash; };
extern std::vector<PendingAdd> g_addQueue;
