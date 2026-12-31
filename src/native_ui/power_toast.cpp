// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#include "power_toast.h"
#include "../core/skin_palette.h"
#include <dwmapi.h>
#include <shellscalingapi.h>
#include <algorithm>
#include <cmath>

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

constexpr wchar_t  kToastClass[]  = L"TurboX_PowerToast_Wnd";
constexpr float    kToastH        = 38.0f;
constexpr float    kToastBottom   = 18.0f;
constexpr UINT_PTR kTimerHide     = 201;
constexpr UINT     kAutoHideMs    = 2400;

} // namespace

PowerToast::PowerToast() = default;

PowerToast::~PowerToast() {
    DiscardDeviceResources();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

bool PowerToast::Create(HINSTANCE hInst) {
    hInst_ = hInst;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf()))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf())))) return false;

    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.5f, L"zh-CN", tfText_.GetAddressOf());
    if (tfText_) {
        tfText_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        tfText_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        tfText_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    if (FAILED(dwriteFactory_->CreateTextFormat(L"Segoe UI Variable Text", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.5f, L"en-US", tfTextEn_.GetAddressOf()))) {
        dwriteFactory_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                         DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.5f, L"en-US", tfTextEn_.GetAddressOf());
    }
    if (tfTextEn_) {
        tfTextEn_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        tfTextEn_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        tfTextEn_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    if (FAILED(dwriteFactory_->CreateTextFormat(L"Segoe Fluent Icons", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 14.5f, L"en-US", tfIcon_.GetAddressOf()))) {
        dwriteFactory_->CreateTextFormat(L"Segoe MDL2 Assets", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                         DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 14.5f, L"en-US", tfIcon_.GetAddressOf());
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
    wc.lpszClassName = kToastClass;
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_LAYERED,
        kToastClass, L"TurboX_Toast",
        WS_POPUP, 0, 0, 240, static_cast<int>(kToastH),
        nullptr, nullptr, hInst_, this
    );
    if (!hwnd_) return false;

    SetLayeredWindowAttributes(hwnd_, 0, 244, LWA_ALPHA);
    DWORD corner = DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    return true;
}

void PowerToast::Show(bool onAcPower, const std::wstring& message, ThemePref themePref, SkinId skinId, UiStyle uiStyle, bool english) {
    if (!hwnd_) return;
    onAcPower_ = onAcPower;
    message_   = message;
    darkMode_  = IsDarkThemeEffective(themePref);
    english_   = english;
    skinId_    = skinId;
    uiStyle_   = uiStyle;

    BOOL dm = darkMode_ ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dm, sizeof(dm));

    // Measure text width cleanly
    float textW = 180.0f;
    IDWriteTextFormat* tfCur = (english_ && tfTextEn_) ? tfTextEn_.Get() : tfText_.Get();
    if (dwriteFactory_ && tfCur) {
        ComPtr<IDWriteTextLayout> lay;
        if (SUCCEEDED(dwriteFactory_->CreateTextLayout(message_.c_str(), static_cast<UINT32>(message_.size()),
                                                       tfCur, 600.0f, kToastH, lay.GetAddressOf()))) {
            DWRITE_TEXT_METRICS tm{};
            if (SUCCEEDED(lay->GetMetrics(&tm))) textW = tm.widthIncludingTrailingWhitespace;
        }
    }
    widthDip_ = std::clamp(textW + 52.0f, 180.0f, 440.0f);

    HMONITOR mon = MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    UINT dx = 96, dy = 96;
    if (SUCCEEDED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy)) && dx > 0) dpi_ = dx;
    float sc = dpi_ / 96.0f;

    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(mon, &mi);
    RECT wa = mi.rcWork;

    int w = static_cast<int>(std::round(widthDip_ * sc));
    int h = static_cast<int>(std::round(kToastH * sc));
    int x = (wa.left + wa.right - w) / 2;
    int y = wa.bottom - h - static_cast<int>(std::round(kToastBottom * sc));

    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetTimer(hwnd_, kTimerHide, kAutoHideMs, nullptr);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void PowerToast::Hide() {
    if (hwnd_) {
        KillTimer(hwnd_, kTimerHide);
        if (IsWindowVisible(hwnd_)) ShowWindow(hwnd_, SW_HIDE);
    }
}

bool PowerToast::EnsureDeviceResources() {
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

void PowerToast::DiscardDeviceResources() {
    rt_.Reset();
}

void PowerToast::Render() {
    if (!EnsureDeviceResources()) return;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    D2D1_SIZE_U pxSz = D2D1::SizeU(std::max<UINT32>(1, rc.right - rc.left), std::max<UINT32>(1, rc.bottom - rc.top));
    if (rt_->GetPixelSize().width != pxSz.width || rt_->GetPixelSize().height != pxSz.height) {
        rt_->Resize(pxSz);
    }
    rt_->SetDpi(static_cast<float>(dpi_), static_cast<float>(dpi_));

    const SkinPalette pal      = SkinPaletteFor(skinId_, darkMode_, uiStyle_);
    const D2D1_COLOR_F cBg     = D2D1::ColorF(pal.toastBg);
    const D2D1_COLOR_F cBorder = D2D1::ColorF(pal.toastBorder);
    const D2D1_COLOR_F cText   = D2D1::ColorF(pal.toastText);
    const D2D1_COLOR_F cAccent = D2D1::ColorF(pal.toastIcon);

    ComPtr<ID2D1SolidColorBrush> br;
    rt_->CreateSolidColorBrush(cText, br.GetAddressOf());

    rt_->BeginDraw();
    rt_->Clear(cBg);

    br->SetColor(cBorder);
    rt_->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(0.6f, 0.6f, widthDip_ - 0.6f, kToastH - 0.6f), 9.0f, 9.0f), br.Get(), 1.2f);

    wchar_t glyph[2]{ onAcPower_ ? L'\uE945' : L'\uE83F', 0 }; // Lightning/Plug vs Battery
    br->SetColor(cAccent);
    if (tfIcon_) {
        rt_->DrawTextW(glyph, 1, tfIcon_.Get(), D2D1::RectF(12.0f, 0.0f, 34.0f, kToastH), br.Get());
    }

    br->SetColor(cText);
    IDWriteTextFormat* tfCur = (english_ && tfTextEn_) ? tfTextEn_.Get() : tfText_.Get();
    if (tfCur) {
        rt_->DrawTextW(message_.c_str(), static_cast<UINT32>(message_.size()), tfCur,
                       D2D1::RectF(36.0f, 0.0f, widthDip_ - 12.0f, kToastH), br.Get());
    }

    if (rt_->EndDraw() == D2DERR_RECREATE_TARGET) DiscardDeviceResources();
}

LRESULT CALLBACK PowerToast::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    PowerToast* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = reinterpret_cast<PowerToast*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<PowerToast*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->HandleMessage(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT PowerToast::HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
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
        if (wp == kTimerHide) Hide();
        return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

} // namespace turbox
