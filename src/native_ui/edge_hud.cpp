// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#include "edge_hud.h"
#include "../core/skin_palette.h"
#include <dwmapi.h>
#include <shellscalingapi.h>
#include <algorithm>
#include <cmath>
#include <string>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif

namespace turbox {

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t  kHudClassName[] = L"TurboX_EdgeHud_Wnd";
constexpr float    kHudW           = 48.0f;
constexpr float    kHudH           = 176.0f;
constexpr float    kEdgeInsetDip   = 22.0f; // Contract Q3: 22px from screen left / right edge
constexpr float    kBottomGapDip   = 20.0f; // 20px above taskbar work area
constexpr UINT_PTR kTimerAutoHide  = 101;
constexpr UINT     kAutoHideMs     = 1300;

} // namespace

EdgeHud::EdgeHud() = default;

EdgeHud::~EdgeHud() {
    DiscardDeviceResources();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

bool EdgeHud::Create(HINSTANCE hInst) {
    hInst_ = hInst;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf()))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf())))) return false;

    dwriteFactory_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                                     DWRITE_FONT_STRETCH_NORMAL, 11.5f, L"en-US", tfNum_.GetAddressOf());
    if (tfNum_) {
        tfNum_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        tfNum_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        tfNum_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    if (FAILED(dwriteFactory_->CreateTextFormat(L"Segoe Fluent Icons", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 16.0f, L"en-US", tfIcon_.GetAddressOf()))) {
        dwriteFactory_->CreateTextFormat(L"Segoe MDL2 Assets", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                         DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 16.0f, L"en-US", tfIcon_.GetAddressOf());
    }
    if (tfIcon_) {
        tfIcon_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        tfIcon_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        tfIcon_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst_;
    wc.lpszClassName = kHudClassName;
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_LAYERED,
        kHudClassName, L"TurboX_EdgeHud",
        WS_POPUP, 0, 0, static_cast<int>(kHudW), static_cast<int>(kHudH),
        nullptr, nullptr, hInst_, this
    );
    if (!hwnd_) return false;

    SetLayeredWindowAttributes(hwnd_, 0, 244, LWA_ALPHA);
    DWORD corner = DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    return true;
}

void EdgeHud::PositionWindow(EdgeHudKind kind) {
    HMONITOR mon = MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    UINT dx = 96, dy = 96;
    if (SUCCEEDED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy)) && dx > 0) dpi_ = dx;
    float sc = dpi_ / 96.0f;

    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(mon, &mi);
    RECT wa = mi.rcWork;

    int w = static_cast<int>(std::round(kHudW * sc));
    int h = static_cast<int>(std::round(kHudH * sc));
    int inset = static_cast<int>(std::round(kEdgeInsetDip * sc));
    int bGap  = static_cast<int>(std::round(kBottomGapDip * sc));

    int x = (kind == EdgeHudKind::Brightness) ? (wa.left + inset) : (wa.right - inset - w);
    int y = wa.bottom - h - bGap;

    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void EdgeHud::ShowValue(EdgeHudKind kind, int percent, ThemePref themePref, SkinId skinId, UiStyle uiStyle) {
    if (!hwnd_) return;
    bool kindChanged = (kind != kind_);
    kind_     = kind;
    percent_  = std::clamp(percent, 0, 100);
    darkMode_ = IsDarkThemeEffective(themePref);
    skinId_   = skinId;
    uiStyle_  = uiStyle;

    BOOL dm = darkMode_ ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dm, sizeof(dm));

    if (!IsWindowVisible(hwnd_) || kindChanged) {
        PositionWindow(kind);
    }
    SetTimer(hwnd_, kTimerAutoHide, kAutoHideMs, nullptr);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void EdgeHud::Hide() {
    if (hwnd_) {
        KillTimer(hwnd_, kTimerAutoHide);
        if (IsWindowVisible(hwnd_)) ShowWindow(hwnd_, SW_HIDE);
    }
}

bool EdgeHud::EnsureDeviceResources() {
    if (rt_) return true;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    D2D1_SIZE_U sz = D2D1::SizeU(std::max<UINT32>(1, rc.right - rc.left), std::max<UINT32>(1, rc.bottom - rc.top));
    HRESULT hr = d2dFactory_->CreateHwndRenderTarget(
        D2D1::RenderTargetProperties(),
        D2D1::HwndRenderTargetProperties(hwnd_, sz),
        rt_.GetAddressOf()
    );
    if (SUCCEEDED(hr) && rt_) {
        rt_->SetDpi(static_cast<float>(dpi_), static_cast<float>(dpi_));
        rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    }
    return SUCCEEDED(hr);
}

void EdgeHud::DiscardDeviceResources() {
    rt_.Reset();
}

void EdgeHud::Render() {
    if (!EnsureDeviceResources()) return;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    D2D1_SIZE_U pxSz = D2D1::SizeU(std::max<UINT32>(1, rc.right - rc.left), std::max<UINT32>(1, rc.bottom - rc.top));
    if (rt_->GetPixelSize().width != pxSz.width || rt_->GetPixelSize().height != pxSz.height) {
        rt_->Resize(pxSz);
    }
    rt_->SetDpi(static_cast<float>(dpi_), static_cast<float>(dpi_));

    // Synced with active Art 14 hardware skin & theme (independent of performance mode)
    const SkinPalette pal      = SkinPaletteFor(skinId_, darkMode_, uiStyle_);
    const D2D1_COLOR_F cBg     = D2D1::ColorF(pal.hudBg);
    const D2D1_COLOR_F cBorder = D2D1::ColorF(pal.hudBorder);
    const D2D1_COLOR_F cText   = D2D1::ColorF(pal.hudText);
    const D2D1_COLOR_F cTrack  = D2D1::ColorF(pal.hudTrack);
    const D2D1_COLOR_F cIcon   = D2D1::ColorF(pal.hudIcon);
    const D2D1_COLOR_F cFillHi = D2D1::ColorF(pal.hudFillHi);
    const D2D1_COLOR_F cFillLo = D2D1::ColorF(pal.hudFillLo);

    ComPtr<ID2D1SolidColorBrush> br;
    rt_->CreateSolidColorBrush(cText, br.GetAddressOf());

    rt_->BeginDraw();
    rt_->Clear(cBg);

    br->SetColor(cBorder);
    rt_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(0.6f, 0.6f, kHudW - 0.6f, kHudH - 0.6f), 11.0f, 11.0f), br.Get(), 1.2f);

    // Top percentage readout
    std::wstring valStr = std::to_wstring(percent_) + L"%";
    br->SetColor(cText);
    if (tfNum_) {
        rt_->DrawTextW(valStr.c_str(), static_cast<UINT32>(valStr.size()), tfNum_.Get(),
                       D2D1::RectF(2.0f, 8.0f, kHudW - 2.0f, 26.0f), br.Get());
    }

    // Center vertical track (6px wide x 108px tall)
    const float trackW = 6.0f;
    const float trackX = (kHudW - trackW) * 0.5f;
    const float trackTop = 34.0f;
    const float trackBot = 142.0f;
    const float trackH   = trackBot - trackTop;

    br->SetColor(cTrack);
    rt_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(trackX, trackTop, trackX + trackW, trackBot), 3.0f, 3.0f), br.Get());

    float fillH = trackH * (static_cast<float>(percent_) / 100.0f);
    if (fillH > 0.5f) {
        D2D1_RECT_F fillRc = D2D1::RectF(trackX, trackBot - fillH, trackX + trackW, trackBot);
        D2D1_GRADIENT_STOP stops[2] = { { 0.0f, cFillHi }, { 1.0f, cFillLo } };
        ComPtr<ID2D1GradientStopCollection> sc;
        ComPtr<ID2D1LinearGradientBrush> gbr;
        if (SUCCEEDED(rt_->CreateGradientStopCollection(stops, 2, sc.GetAddressOf())) &&
            SUCCEEDED(rt_->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, trackTop), D2D1::Point2F(0, trackBot)),
                sc.Get(), gbr.GetAddressOf()))) {
            rt_->FillRoundedRectangle(D2D1::RoundedRect(fillRc, 3.0f, 3.0f), gbr.Get());
        } else {
            br->SetColor(cFillHi);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(fillRc, 3.0f, 3.0f), br.Get());
        }
    }

    // Bottom Segoe Fluent Icon (warm champagne gold)
    wchar_t glyph[2]{ 0, 0 };
    if (kind_ == EdgeHudKind::Brightness) {
        glyph[0] = L'\uE706'; // Brightness sun
    } else if (percent_ <= 0) {
        glyph[0] = L'\uE74F'; // Mute
    } else if (percent_ <= 33) {
        glyph[0] = L'\uE993'; // Volume 1
    } else if (percent_ <= 66) {
        glyph[0] = L'\uE994'; // Volume 2
    } else {
        glyph[0] = L'\uE995'; // Volume 3
    }
    br->SetColor(cIcon);
    if (tfIcon_) {
        rt_->DrawTextW(glyph, 1, tfIcon_.Get(), D2D1::RectF(2.0f, 146.0f, kHudW - 2.0f, 170.0f), br.Get());
    }

    if (rt_->EndDraw() == D2DERR_RECREATE_TARGET) DiscardDeviceResources();
}

LRESULT CALLBACK EdgeHud::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    EdgeHud* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = reinterpret_cast<EdgeHud*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<EdgeHud*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->HandleMessage(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT EdgeHud::HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd_, &ps);
        Render();
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_TIMER:
        if (wp == kTimerAutoHide) Hide();
        return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

} // namespace turbox
