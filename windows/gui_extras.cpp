// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// gui_extras.cpp - all-time statistics, per-torrent speed sparklines, start-with-Windows, edit-control helpers, generated icons
#include "gui.h"
#include <commctrl.h>

int64_t NowUnix() {
    FILETIME ft; GetSystemTimeAsFileTime(&ft); ULARGE_INTEGER u; u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime;
    return (int64_t)(u.QuadPart / 10000000ULL) - 11644473600LL;
}

// ================================================================ statistics (%APPDATA%\BITTI\stats.dat)
static std::wstring g_statsPath;
static AllTimeStats g_all;
static int64_t g_lastSessDown = 0, g_lastSessUp = 0;
static unsigned long long g_startTick = 0, g_lastTick = 0, g_lastSave = 0;
static bool g_statsDirty = false;

void StatsInit(const std::wstring& appDir) {
    g_statsPath = appDir + L"\\stats.dat";
    g_startTick = g_lastTick = g_lastSave = GetTickCount64();
    bytes b; BVal d;
    if (ReadWholeFile(g_statsPath, b) && BDecode(b, d) && d.t == BVal::DICT) {
        g_all.down = std::max<int64_t>(0, d.num("down")); g_all.up = std::max<int64_t>(0, d.num("up"));
        g_all.completed = std::max<int64_t>(0, d.num("done")); g_all.activeSecs = std::max<int64_t>(0, d.num("secs")); g_all.since = d.num("since");
    }
    if (g_all.since <= 0) { g_all.since = NowUnix(); g_statsDirty = true; }
}
void StatsSave() {
    if (g_statsPath.empty()) return;
    BVal d = BVal::Dict();
    d["down"] = BVal::Int(g_all.down); d["up"] = BVal::Int(g_all.up); d["done"] = BVal::Int(g_all.completed);
    d["secs"] = BVal::Int(g_all.activeSecs); d["since"] = BVal::Int(g_all.since);
    if (WriteWholeFileAtomic(g_statsPath, BEncode(d))) g_statsDirty = false;
    g_lastSave = GetTickCount64();
}
void StatsTick() {
    if (g_statsPath.empty()) return;
    // the engine reports session counters; fold in only what grew since the last look
    int64_t sd = G.stats.sessDown, su = G.stats.sessUp;
    if (sd >= g_lastSessDown) g_all.down += sd - g_lastSessDown; else g_all.down += std::max<int64_t>(0, sd);
    if (su >= g_lastSessUp) g_all.up += su - g_lastSessUp; else g_all.up += std::max<int64_t>(0, su);
    if (sd != g_lastSessDown || su != g_lastSessUp) g_statsDirty = true;
    g_lastSessDown = sd; g_lastSessUp = su;
    unsigned long long now = GetTickCount64();
    if (now - g_lastTick >= 1000) { int64_t secs = (int64_t)((now - g_lastTick) / 1000); g_all.activeSecs += secs; g_lastTick += (unsigned long long)secs * 1000; g_statsDirty = true; }
    if (g_statsDirty && now - g_lastSave > 60000) StatsSave();
}
void StatsOnCompleted() { g_all.completed++; g_statsDirty = true; }
AllTimeStats StatsGet() { return g_all; }
int64_t SessionSecs() { return g_startTick ? (int64_t)((GetTickCount64() - g_startTick) / 1000) : 0; }

// ================================================================ per-torrent sparklines (120 one-second samples)
struct Spark { float dl[120] = {}, ul[120] = {}; int head = 0, count = 0; };
static std::map<int, Spark> g_spark;
static unsigned long long g_lastSample = 0;

void SparkSample() {
    unsigned long long now = GetTickCount64();
    if (g_lastSample && now - g_lastSample < 950) return; // RefreshAll also runs after actions; keep a steady 1 Hz
    g_lastSample = now;
    std::set<int> live;
    for (auto& t : G.list) {
        live.insert(t.id); Spark& s = g_spark[t.id];
        s.dl[s.head] = (float)t.dlRate; s.ul[s.head] = (float)t.ulRate; s.head = (s.head + 1) % 120; if (s.count < 120) s.count++;
    }
    for (auto it = g_spark.begin(); it != g_spark.end();) { if (!live.count(it->first)) it = g_spark.erase(it); else ++it; }
}
void SparkGet(int id, std::vector<float>& dl, std::vector<float>& ul) {
    dl.assign(120, 0.f); ul.assign(120, 0.f);
    auto it = g_spark.find(id); if (it == g_spark.end()) return;
    const Spark& s = it->second;
    // oldest first; missing history stays zero on the left so the graph scrolls in from the right
    for (int i = 0; i < s.count; i++) { int src = (s.head - s.count + i + 240) % 120; dl[120 - s.count + i] = s.dl[src]; ul[120 - s.count + i] = s.ul[src]; }
}

// ================================================================ start with Windows (delegates to the shared lifecycle module)
#include "gui_lifecycle.h"
bool StartupEnabled() { return Life_AutostartEnabled(); }
void SetStartup(bool on) { Life_RegisterAutostart(on); }
void StartupFixPath() { Life_RepairAutostart(); }

// ================================================================ edit helpers
static bool IsWordChar(wchar_t c) { return iswalnum(c) || c == L'_'; }
static LRESULT CALLBACK EditHelperProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_CHAR && w == 0x7F) return 0; // Ctrl+Backspace would otherwise insert a box character
    if (m == WM_CHAR && w == 1) return 0;    // Ctrl+A beep
    if (m == WM_KEYDOWN && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0) {
        if (w == 'A') { SendMessageW(h, EM_SETSEL, 0, -1); return 0; }
        if (w == VK_BACK && !(GetWindowLongW(h, GWL_STYLE) & ES_READONLY)) {
            DWORD a = 0, b = 0; SendMessageW(h, EM_GETSEL, (WPARAM)&a, (LPARAM)&b);
            if (a == b) {
                int n = GetWindowTextLengthW(h); std::wstring s(n, 0); if (n) GetWindowTextW(h, &s[0], n + 1);
                size_t p = std::min<size_t>(a, s.size());
                while (p > 0 && iswspace(s[p - 1]) && s[p - 1] != L'\n') p--;              // spaces before the caret
                if (p > 0 && s[p - 1] == L'\n') { p--; if (p > 0 && s[p - 1] == L'\r') p--; } // a line break counts as one word
                else if (p > 0 && IsWordChar(s[p - 1])) { while (p > 0 && IsWordChar(s[p - 1])) p--; }
                else { while (p > 0 && !IsWordChar(s[p - 1]) && !iswspace(s[p - 1])) p--; } // a run of punctuation
                a = (DWORD)p;
            }
            if (a != b) { SendMessageW(h, EM_SETSEL, a, b); SendMessageW(h, EM_REPLACESEL, TRUE, (LPARAM)L""); }
            return 0;
        }
    }
    if (m == WM_NCDESTROY) RemoveWindowSubclass(h, EditHelperProc, 7);
    return DefSubclassProc(h, m, w, l);
}
void InstallEditHelpers(HWND edit) { if (edit) SetWindowSubclass(edit, EditHelperProc, 7, 0); }

// ================================================================ generated icons for the taskbar thumbnail toolbar
// Shapes are rasterised with 4x4 supersampling into a 32-bit DIB, so they stay crisp at any DPI.
static bool InShape(int kind, float x, float y) { // x, y in 0..1
    switch (kind) {
    case 0: return y > 0.2f && y < 0.8f && ((x > 0.24f && x < 0.42f) || (x > 0.58f && x < 0.76f)); // pause
    case 1: { // play triangle (0.28,0.18) (0.28,0.82) (0.80,0.5)
        float ax = 0.28f, ay = 0.18f, bx = 0.28f, by = 0.82f, cx = 0.80f, cy = 0.5f;
        auto side = [](float px, float py, float x1, float y1, float x2, float y2) { return (px - x2) * (y1 - y2) - (x1 - x2) * (py - y2); };
        float d1 = side(x, y, ax, ay, bx, by), d2 = side(x, y, bx, by, cx, cy), d3 = side(x, y, cx, cy, ax, ay);
        bool neg = d1 < 0 || d2 < 0 || d3 < 0, pos = d1 > 0 || d2 > 0 || d3 > 0; return !(neg && pos); }
    case 2: { // gauge: arc on top, needle pointing low-left (slow lane)
        float dx = x - 0.5f, dy = y - 0.62f, r = sqrtf(dx * dx + dy * dy);
        bool arc = r > 0.30f && r < 0.40f && dy < 0.04f;
        float nx = -0.62f, ny = -0.42f, nl = sqrtf(nx * nx + ny * ny); nx /= nl; ny /= nl; // needle direction
        float t = dx * nx + dy * ny, px = dx - t * nx, py = dy - t * ny;
        bool needle = t > -0.02f && t < 0.30f && sqrtf(px * px + py * py) < 0.055f;
        bool hub = r < 0.085f;
        return arc || needle || hub; }
    }
    return false;
}
HICON MakeGlyphIcon(int kind, int size) {
    if (size < 8) size = 16;
    BITMAPV5HEADER bh = {}; bh.bV5Size = sizeof bh; bh.bV5Width = size; bh.bV5Height = -size; bh.bV5Planes = 1; bh.bV5BitCount = 32; bh.bV5Compression = BI_BITFIELDS;
    bh.bV5RedMask = 0x00FF0000; bh.bV5GreenMask = 0x0000FF00; bh.bV5BlueMask = 0x000000FF; bh.bV5AlphaMask = 0xFF000000;
    void* bits = nullptr; HDC dc = GetDC(nullptr);
    HBITMAP color = CreateDIBSection(dc, (BITMAPINFO*)&bh, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, dc);
    if (!color || !bits) { if (color) DeleteObject(color); return nullptr; }
    uint32_t* px = (uint32_t*)bits;
    for (int y = 0; y < size; y++) for (int x = 0; x < size; x++) {
        int cov = 0;
        for (int sy = 0; sy < 4; sy++) for (int sx = 0; sx < 4; sx++) if (InShape(kind, (x + (sx + 0.5f) / 4.f) / size, (y + (sy + 0.5f) / 4.f) / size)) cov++;
        uint32_t a = (uint32_t)(cov * 255 / 16);
        px[y * size + x] = (a << 24) | 0x00FFFFFF; // white glyph, alpha carries the shape (icons are not premultiplied)
    }
    std::vector<uint8_t> zeros((size_t)((size + 15) / 16) * 2 * size, 0); // monochrome rows are WORD aligned
    HBITMAP mask = CreateBitmap(size, size, 1, 1, zeros.data());
    ICONINFO ii = {}; ii.fIcon = TRUE; ii.hbmColor = color; ii.hbmMask = mask;
    HICON ic = CreateIconIndirect(&ii);
    DeleteObject(color); if (mask) DeleteObject(mask);
    return ic;
}

// ================================================================ default-app status
// Windows 10/11 ignores registry-only defaults for magnet:, so ask Windows what it really uses.
// 1) IApplicationAssociationRegistration::QueryCurrentDefault (effective default), 2) the UserChoice ProgId in HKCU.
// Any failure answers "not the default" - the UI then simply offers the Default apps button.
#include <shobjidl.h>
#include "gui_lifecycle.h"
static std::wstring RegProgId(const wchar_t* subkey) {
    HKEY k; std::wstring r; if (RegOpenKeyExW(HKEY_CURRENT_USER, subkey, 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return r;
    wchar_t buf[256] = {}; DWORD cb = sizeof buf - sizeof(wchar_t), ty = 0;
    if (RegQueryValueExW(k, L"ProgId", nullptr, &ty, (BYTE*)buf, &cb) == ERROR_SUCCESS && ty == REG_SZ) r = buf;
    RegCloseKey(k); return r;
}
bool DefaultIsBitti(bool magnet) {
    const wchar_t* want = magnet ? LIFE_PROGID_MAGNET : LIFE_PROGID_TORRENT;
    std::wstring cur;
    IApplicationAssociationRegistration* reg = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ApplicationAssociationRegistration, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&reg))) && reg) {
        LPWSTR out = nullptr;
        HRESULT hr = reg->QueryCurrentDefault(magnet ? L"magnet" : L".torrent", magnet ? AT_URLPROTOCOL : AT_FILEEXTENSION, AL_EFFECTIVE, &out);
        if (SUCCEEDED(hr) && out) { cur = out; CoTaskMemFree(out); }
        reg->Release();
    }
    if (cur.empty())
        cur = RegProgId(magnet ? L"Software\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations\\magnet\\UserChoice"
                               : L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\.torrent\\UserChoice");
    return !cur.empty() && _wcsicmp(cur.c_str(), want) == 0;
}
