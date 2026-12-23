// SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
// SPDX-FileCopyrightText: 2026 Manoj Bhat
// gui_draw.cpp - Direct2D / DirectWrite primitives
#include "gui.h"
#include <map>

namespace D {
ID2D1Factory* fac = nullptr; IDWriteFactory* dw = nullptr; ID2D1HwndRenderTarget* rt = nullptr; ID2D1SolidColorBrush* br = nullptr;
float scale = 1.f; std::wstring uiFont = L"Segoe UI", iconFont = L"Segoe MDL2 Assets";
static std::map<uint64_t, IDWriteTextFormat*> fmts;
static std::map<uint64_t, ID2D1LinearGradientBrush*> grads;
static std::map<std::wstring, float> widths;

static bool HasFamily(const wchar_t* name) {
    IDWriteFontCollection* col = nullptr; if (FAILED(dw->GetSystemFontCollection(&col, FALSE)) || !col) return false;
    UINT32 idx; BOOL exists = FALSE; col->FindFamilyName(name, &idx, &exists); col->Release(); return exists != FALSE;
}

bool Init() {
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &fac))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&dw)))) return false;
    if (HasFamily(L"Segoe UI Variable Text")) uiFont = L"Segoe UI Variable Text";
    if (HasFamily(L"Segoe Fluent Icons")) iconFont = L"Segoe Fluent Icons";
    return true;
}

void EnsureTarget(HWND h) {
    if (rt) return;
    RECT rc; GetClientRect(h, &rc);
    D2D1_RENDER_TARGET_PROPERTIES p = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_UNKNOWN, D2D1_ALPHA_MODE_IGNORE), 96.f * scale, 96.f * scale);
    fac->CreateHwndRenderTarget(p, D2D1::HwndRenderTargetProperties(h, D2D1::SizeU(rc.right - rc.left, rc.bottom - rc.top)), &rt);
    if (rt) { rt->CreateSolidColorBrush(D2D1::ColorF(0xFFFFFF), &br); rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE); }
}
void Resize(UINT w, UINT h) { if (rt) rt->Resize(D2D1::SizeU(w, h)); }
void Release() { for (auto& kv : grads) kv.second->Release(); grads.clear(); if (br) { br->Release(); br = nullptr; } if (rt) { rt->Release(); rt = nullptr; } }

static inline void Col(UINT32 c, float a) { br->SetColor(D2D1::ColorF(c, a)); }
static inline D2D1_RECT_F DR(const RectF& r) { return D2D1::RectF(r.l, r.t, r.r, r.b); }

void Fill(const RectF& r, UINT32 c, float a) { Col(c, a); rt->FillRectangle(DR(r), br); }
void FillR(const RectF& r, float rad, UINT32 c, float a) { Col(c, a); rt->FillRoundedRectangle(D2D1::RoundedRect(DR(r), rad, rad), br); }
void StrokeR(const RectF& r, float rad, UINT32 c, float w, float a) { Col(c, a); RectF q = r.inset(w / 2); rt->DrawRoundedRectangle(D2D1::RoundedRect(DR(q), rad, rad), br, w); }
void Line(float x1, float y1, float x2, float y2, UINT32 c, float w, float a) { Col(c, a); rt->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), br, w); }
void Circle(float cx, float cy, float rad, UINT32 c, float a) { Col(c, a); rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rad, rad), br); }

void GradR(const RectF& r, float rad, UINT32 c1, UINT32 c2, bool horizontal, float a) {
    uint64_t key = ((uint64_t)c1 << 32) ^ ((uint64_t)c2 << 4) ^ (uint64_t)(a * 255) ^ ((uint64_t)horizontal << 63);
    ID2D1LinearGradientBrush* lg = nullptr; auto it = grads.find(key);
    if (it != grads.end()) lg = it->second;
    else {
        D2D1_GRADIENT_STOP st[2] = { {0.f, D2D1::ColorF(c1, a)}, {1.f, D2D1::ColorF(c2, a)} };
        ID2D1GradientStopCollection* sc = nullptr; rt->CreateGradientStopCollection(st, 2, &sc); if (!sc) return;
        rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(1, 0)), sc, &lg); sc->Release();
        if (!lg) return; if (grads.size() < 256) grads[key] = lg;
    }
    lg->SetStartPoint(D2D1::Point2F(r.l, r.t)); lg->SetEndPoint(horizontal ? D2D1::Point2F(r.r, r.t) : D2D1::Point2F(r.r, r.b));
    rt->FillRoundedRectangle(D2D1::RoundedRect(DR(r), rad, rad), lg);
    if (grads.find(key) == grads.end()) lg->Release();
}

static IDWriteTextFormat* Fmt(float size, int weight, int align, bool icon, bool wrap) {
    uint64_t key = (uint64_t)(size * 10) | ((uint64_t)weight << 16) | ((uint64_t)align << 28) | ((uint64_t)icon << 31) | ((uint64_t)wrap << 32);
    auto it = fmts.find(key); if (it != fmts.end()) return it->second;
    IDWriteTextFormat* f = nullptr;
    dw->CreateTextFormat(icon ? iconFont.c_str() : uiFont.c_str(), nullptr, (DWRITE_FONT_WEIGHT)weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"en-us", &f);
    if (!f) return nullptr;
    f->SetTextAlignment(align == CENTER ? DWRITE_TEXT_ALIGNMENT_CENTER : align == RIGHT ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
    f->SetParagraphAlignment(wrap ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR : DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    f->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    if (!wrap) {
        IDWriteInlineObject* ellipsis = nullptr; dw->CreateEllipsisTrimmingSign(f, &ellipsis); // one per format so size/weight match
        DWRITE_TRIMMING tr = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 }; f->SetTrimming(&tr, ellipsis);
        if (ellipsis) ellipsis->Release(); // the format keeps its own reference
    }
    fmts[key] = f; return f;
}

void Text(const std::wstring& s, const RectF& r, UINT32 c, float size, int weight, int align, float a, bool wrap) {
    if (s.empty() || r.w() <= 1) return;
    IDWriteTextFormat* f = Fmt(size, weight, align, false, wrap); if (!f) return;
    Col(c, a); rt->DrawTextW(s.c_str(), (UINT32)s.size(), f, DR(r), br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
}
float TextW(const std::wstring& s, float size, int weight) {
    IDWriteTextFormat* f = Fmt(size, weight, LEFT, false, false); if (!f || s.empty()) return 0;
    std::wstring key = s; key += (wchar_t)(int)(size * 10); key += (wchar_t)weight;
    auto wit = widths.find(key); if (wit != widths.end()) return wit->second;
    if (widths.size() > 4000) widths.clear();
    IDWriteTextLayout* l = nullptr; dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), f, 4000.f, 100.f, &l); if (!l) return 0;
    DWRITE_TEXT_METRICS m; l->GetMetrics(&m); l->Release(); widths[key] = m.widthIncludingTrailingWhitespace; return m.widthIncludingTrailingWhitespace;
}
// Icons are drawn from built-in vector outlines, so they look the same on Windows 10 and 11 and stay sharp at every scale. The system icon font is only the fallback.
#include "icons_vec.inc"
static std::map<wchar_t, ID2D1PathGeometry*> icoGeo;
static ID2D1PathGeometry* IconGeo(wchar_t g) {
    auto it = icoGeo.find(g); if (it != icoGeo.end()) return it->second;
    const char* p = nullptr; for (auto& v : kVecIcons) if (v.code == g) { p = v.path; break; }
    ID2D1PathGeometry* geo = nullptr; ID2D1GeometrySink* sk = nullptr;
    if (p && SUCCEEDED(fac->CreatePathGeometry(&geo)) && geo && SUCCEEDED(geo->Open(&sk)) && sk) {
        sk->SetFillMode(D2D1_FILL_MODE_WINDING); bool open = false; float n[6], cx = 0, cy = 0;
        while (*p) {
            char c = *p++; int need = c == 'C' ? 6 : c == 'Z' ? 0 : 2;
            for (int i = 0; i < need; i++) { char* e; n[i] = strtof(p, &e); if (e == p) break; p = e; }
            if (c == 'M') { if (open) sk->EndFigure(D2D1_FIGURE_END_CLOSED); sk->BeginFigure(D2D1::Point2F(n[0], n[1]), D2D1_FIGURE_BEGIN_FILLED); open = true; cx = n[0]; cy = n[1]; }
            else if (c == 'Z') { if (open) sk->EndFigure(D2D1_FIGURE_END_CLOSED); open = false; }
            else if (c == 'L' && open) { sk->AddLine(D2D1::Point2F(n[0], n[1])); cx = n[0]; cy = n[1]; }
            else if (c == 'C' && open) { // flattened: icons are small, and plain polygons render the same on every driver
                for (int k = 1; k <= 6; k++) { float t = k / 6.f, u = 1 - t, a = u * u * u, b = 3 * u * u * t, d = 3 * u * t * t, e = t * t * t; sk->AddLine(D2D1::Point2F(a * cx + b * n[0] + d * n[2] + e * n[4], a * cy + b * n[1] + d * n[3] + e * n[5])); }
                cx = n[4]; cy = n[5];
            }
        }
        if (open) sk->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (FAILED(sk->Close())) { sk->Release(); sk = nullptr; geo->Release(); geo = nullptr; }
    }
    if (sk) sk->Release();
    icoGeo[g] = geo; return geo; // device independent: survives a lost render target
}
void Icon(wchar_t g, const RectF& r, UINT32 c, float size, float a) {
    if (ID2D1PathGeometry* geo = IconGeo(g)) {
        float k = size * 1.22f / 20.f; D2D1_MATRIX_3X2_F old; rt->GetTransform(&old);
        rt->SetTransform(D2D1::Matrix3x2F(k, 0, 0, k, (r.l + r.r) / 2 - 10 * k, (r.t + r.b) / 2 - 10 * k) * *D2D1::Matrix3x2F::ReinterpretBaseType(&old));
        Col(c, a); rt->FillGeometry(geo, br); rt->SetTransform(old); return;
    }
    IDWriteTextFormat* f = Fmt(size, 400, CENTER, true, false); if (!f) return;
    Col(c, a); rt->DrawTextW(&g, 1, f, DR(r), br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
}
void PushClip(const RectF& r) { rt->PushAxisAlignedClip(DR(r), D2D1_ANTIALIAS_MODE_ALIASED); }
void PopClip() { rt->PopAxisAlignedClip(); }

UINT32 Mix(UINT32 a, UINT32 b, float t) { auto c = [&](int k) { int x = (a >> k) & 255, y = (b >> k) & 255; return (UINT32)(x + (y - x) * t + 0.5f) << k; }; return c(16) | c(8) | c(0); }
// The BITTI mark: eight pieces in place, the last one landing (same drawing as tools/make_brand.py)
void Logo(const RectF& r) {
    float s = std::min(r.w(), r.h()); RectF b = RW(r.l + (r.w() - s) / 2, r.t + (r.h() - s) / 2, s, s);
    GradR(b, s * 0.235f, 0x202A46, 0x0D111C, false);
    float pad = s * 0.19f, gap = s * 0.05f, c = (s - 2 * pad - 2 * gap) / 3.f;
    for (int y = 0; y < 3; y++) for (int x = 0; x < 3; x++) { bool last = x == 2 && y == 2; float o = last ? c * 0.16f : 0; FillR(RW(b.l + pad + x * (c + gap) + o, b.t + pad + y * (c + gap) + o, c, c), c * 0.24f, last ? C::seed : Mix(0x9DB4FF, 0x4766F0, (x + y) / 4.f)); }
}
void PieceBar(const RectF& r, const std::string& m, UINT32 c, bool dim) {
    int n = (int)m.size(); if (!n) return; int step = r.w() / n < 7.f ? 2 : 1; int cells = n / step; float gap = r.h() > 12 ? 2.f : 1.5f, w = (r.w() - gap * (cells - 1)) / cells, rad = std::min(w, r.h()) * 0.28f;
    for (int i = 0; i < cells; i++) {
        int lv = 0, k = 0; bool gone = false; for (int j = i * step; j < (i + 1) * step; j++) { char ch = m[j]; if (ch == 'x') continue; bool up = ch >= 'A' && ch <= 'J'; if (up) gone = true; lv += up ? ch - 'A' : ch - 'a'; k++; }
        RectF q = RW(r.l + i * (w + gap), r.t, w, r.h()); if (!k) { FillR(RW(q.l, q.t + q.h() * 0.35f, w, q.h() * 0.3f), rad, C::track, 0.6f); continue; }
        float f = lv / (9.f * k); FillR(q, rad, C::track); if (f > 0) FillR(q, rad, dim ? C::paused : c, dim ? 0.15f + 0.4f * f : 0.22f + 0.78f * f);
        if (gone && f < 1) { float h = std::max(2.f, r.h() * 0.28f); FillR(RW(q.l, q.b - h, w, h), std::min(rad, h / 2), C::warn); } // nobody connected has all of this
    }
}

void Area(const std::vector<float>& v, const RectF& r, float maxV, UINT32 c, bool fill) {
    if (v.size() < 2 || maxV <= 0) return; struct Clip { ~Clip() { PopClip(); } }; PushClip({r.l, r.t - 2, r.r, r.b + 2}); Clip clip;
    ID2D1PathGeometry* g = nullptr; fac->CreatePathGeometry(&g); if (!g) return;
    ID2D1GeometrySink* sk = nullptr; g->Open(&sk);
    size_t n = v.size(); float dx = r.w() / (float)(n - 1);
    auto Y = [&](float val) { return r.b - std::min(1.f, val / maxV) * r.h(); };
    sk->BeginFigure(D2D1::Point2F(r.l, fill ? r.b : Y(v[0])), fill ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
    if (fill) sk->AddLine(D2D1::Point2F(r.l, Y(v[0])));
    for (size_t i = 1; i < n; i++) {
        // light smoothing: average with neighbours
        float a = v[i - 1], b = v[i], cc = i + 1 < n ? v[i + 1] : v[i];
        sk->AddLine(D2D1::Point2F(r.l + dx * i, Y((a + 2 * b + cc) / 4.f)));
    }
    if (fill) { sk->AddLine(D2D1::Point2F(r.r, r.b)); sk->EndFigure(D2D1_FIGURE_END_CLOSED); }
    else sk->EndFigure(D2D1_FIGURE_END_OPEN);
    sk->Close(); sk->Release();
    if (fill) {
        D2D1_GRADIENT_STOP st[2] = { {0.f, D2D1::ColorF(c, 0.30f)}, {1.f, D2D1::ColorF(c, 0.0f)} };
        ID2D1GradientStopCollection* sc = nullptr; rt->CreateGradientStopCollection(st, 2, &sc);
        ID2D1LinearGradientBrush* lg = nullptr;
        if (sc) rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(r.l, r.t), D2D1::Point2F(r.l, r.b)), sc, &lg);
        if (lg) { rt->FillGeometry(g, lg); lg->Release(); }
        if (sc) sc->Release();
    } else { Col(c, 1.f); rt->DrawGeometry(g, br, 1.5f); }
    g->Release();
}
}
