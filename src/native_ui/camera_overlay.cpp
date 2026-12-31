// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#include "camera_overlay.h"
#include <shellscalingapi.h>
#include <algorithm>
#include <cmath>
#include <string>

namespace turbox {

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t  kCamOverlayClass[] = L"TurboX_CameraOverlay_Wnd";
constexpr UINT_PTR kTimerAnim         = 401;
constexpr UINT     kFrameMs           = 16;   // ~60 FPS only while visible

// Exact V13 geometry (DIP)
constexpr float kLeftWinW  = 240.0f;
constexpr float kLeftWinH  = 460.0f;
constexpr float kTopWinW   = 680.0f;
constexpr float kTopWinH   = 230.0f;

// Exact V13 timing choreography (ms)
constexpr ULONGLONG kEjectLeftMs        = 1000;
constexpr ULONGLONG kEjectRelayGapMs    = 120;
constexpr ULONGLONG kAutoHideMs         = 3500;
constexpr ULONGLONG kEjectGuideRealMs   = 6000;  // Auto-dismiss after 6s if left unattached
constexpr ULONGLONG kEjectGuidePrevMs   = 4500;  // Preview auto-dismiss
constexpr float     kSlideInMs          = 460.0f;
constexpr float     kSlideOutMs         = 340.0f;
constexpr float     kPi                 = 3.14159265358979323846f;

// Smooth cubic-bezier(0.16, 1, 0.3, 1) inspired spring ease-out
float EaseOutExpo(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return (t >= 1.0f) ? 1.0f : (1.0f - std::pow(2.0f, -9.0f * t));
}

float EaseInOutCubic(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return (t < 0.5f) ? (4.0f * t * t * t) : (1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) * 0.5f);
}

D2D1_COLOR_F Rgba(uint32_t rgb, float alpha) {
    return D2D1::ColorF(rgb, std::clamp(alpha, 0.0f, 1.0f));
}

void DrawRadialEllipse(ID2D1RenderTarget* rt, float cx, float cy, float rx, float ry,
                       const D2D1_GRADIENT_STOP* stops, UINT32 count) {
    ComPtr<ID2D1GradientStopCollection> sc;
    if (FAILED(rt->CreateGradientStopCollection(stops, count, sc.GetAddressOf())) || !sc) return;
    ComPtr<ID2D1RadialGradientBrush> br;
    D2D1_RADIAL_GRADIENT_BRUSH_PROPERTIES props =
        D2D1::RadialGradientBrushProperties(D2D1::Point2F(cx, cy), D2D1::Point2F(0, 0), rx, ry);
    if (FAILED(rt->CreateRadialGradientBrush(props, sc.Get(), br.GetAddressOf())) || !br) return;
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rx, ry), br.Get());
}

} // namespace

CameraOverlay::CameraOverlay() = default;

CameraOverlay::~CameraOverlay() {
    Destroy();
}

bool CameraOverlay::Create(HINSTANCE hInst) {
    hInst_ = hInst;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf()))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf())))) return false;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(wicFactory_.GetAddressOf())))) return false;

    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_MEDIUM,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.0f, L"zh-CN", tfLeftVert_.GetAddressOf());
    if (tfLeftVert_) {
        tfLeftVert_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        tfLeftVert_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        tfLeftVert_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    if (FAILED(dwriteFactory_->CreateTextFormat(L"Segoe UI Variable Text", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.0f, L"en-US", tfLeftVertEn_.GetAddressOf()))) {
        dwriteFactory_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                         DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.0f, L"en-US", tfLeftVertEn_.GetAddressOf());
    }
    if (tfLeftVertEn_) {
        tfLeftVertEn_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        tfLeftVertEn_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        tfLeftVertEn_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_MEDIUM,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 13.0f, L"zh-CN", tfTopLabel_.GetAddressOf());
    if (tfTopLabel_) {
        tfTopLabel_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        tfTopLabel_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        tfTopLabel_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    if (FAILED(dwriteFactory_->CreateTextFormat(L"Segoe UI Variable Text", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.5f, L"en-US", tfTopLabelEn_.GetAddressOf()))) {
        dwriteFactory_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                         DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.5f, L"en-US", tfTopLabelEn_.GetAddressOf());
    }
    if (tfTopLabelEn_) {
        tfTopLabelEn_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        tfTopLabelEn_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        tfTopLabelEn_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst_;
    wc.lpszClassName = kCamOverlayClass;
    RegisterClassExW(&wc);

    DWORD exStyle = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    hwndLeft_ = CreateWindowExW(exStyle, kCamOverlayClass, L"TurboX_CamLeft", WS_POPUP,
                                0, 0, 100, 100, nullptr, nullptr, hInst_, this);
    hwndTop_  = CreateWindowExW(exStyle, kCamOverlayClass, L"TurboX_CamTop", WS_POPUP,
                                0, 0, 100, 100, nullptr, nullptr, hInst_, this);

    return (hwndLeft_ != nullptr && hwndTop_ != nullptr);
}

void CameraOverlay::Destroy() {
    HideAll();
    wicLeft_.Reset();
    wicTop_.Reset();
    tfLeftVert_.Reset();
    tfLeftVertEn_.Reset();
    tfTopLabel_.Reset();
    tfTopLabelEn_.Reset();
    wicFactory_.Reset();
    dwriteFactory_.Reset();
    d2dFactory_.Reset();
    if (hwndLeft_) { DestroyWindow(hwndLeft_); hwndLeft_ = nullptr; }
    if (hwndTop_)  { DestroyWindow(hwndTop_);  hwndTop_  = nullptr; }
}

void CameraOverlay::PositionWindows() {
    HMONITOR mon = MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    UINT dx = 96, dy = 96;
    if (SUCCEEDED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy)) && dx > 0) dpi_ = dx;
    float sc = dpi_ / 96.0f;

    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(mon, &mi);
    RECT mr = mi.rcMonitor;

    int newLeftW = static_cast<int>(std::round(kLeftWinW * sc));
    int newLeftH = static_cast<int>(std::round(kLeftWinH * sc));
    int newTopW  = static_cast<int>(std::round(kTopWinW  * sc));
    int newTopH  = static_cast<int>(std::round(kTopWinH  * sc));

    if (newLeftW != leftPxW_ || newLeftH != leftPxH_ || !wicLeft_) {
        leftPxW_ = newLeftW;
        leftPxH_ = newLeftH;
        wicLeft_.Reset();
        if (wicFactory_) {
            wicFactory_->CreateBitmap(static_cast<UINT>(leftPxW_), static_cast<UINT>(leftPxH_),
                                      GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, wicLeft_.GetAddressOf());
        }
    }
    if (newTopW != topPxW_ || newTopH != topPxH_ || !wicTop_) {
        topPxW_ = newTopW;
        topPxH_ = newTopH;
        wicTop_.Reset();
        if (wicFactory_) {
            wicFactory_->CreateBitmap(static_cast<UINT>(topPxW_), static_cast<UINT>(topPxH_),
                                      GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, wicTop_.GetAddressOf());
        }
    }

    // Left slot centered at 48% vertical height (aligned with physical Art 14 left camera slot)
    int monH = mr.bottom - mr.top;
    int monW = mr.right  - mr.left;
    int monTop = static_cast<int>(mr.top);
    int monBot = static_cast<int>(mr.bottom);
    leftWinX_ = static_cast<int>(mr.left);
    leftWinY_ = monTop + static_cast<int>(std::round(monH * 0.48f)) - leftPxH_ / 2;
    leftWinY_ = std::clamp(leftWinY_, monTop, std::max(monTop, monBot - leftPxH_));

    // Top assembly centered flush against physical top magnetic dock bezel
    topWinX_ = mr.left + (monW - topPxW_) / 2;
    topWinY_ = mr.top;
}

void CameraOverlay::Trigger(CameraEvent ev, ThemePref themePref, bool isPreview, bool english) {
    if (!hwndLeft_ || !hwndTop_) return;

    darkMode_ = IsDarkThemeEffective(themePref);
    english_  = english;
    PositionWindows();

    ULONGLONG now = GetTickCount64();
    relayPending_ = false;

    if (ev == CameraEvent::Ejected) {
        // Hide top cleanly if showing something else
        if (topAnim_.active && !topAnim_.hiding) {
            topAnim_.hiding    = true;
            topAnim_.hideStart = now;
        }
        leftTone_            = LeftTone::Ejected;
        leftAnim_.active     = true;
        leftAnim_.hiding     = false;
        leftAnim_.startTick  = now;
        leftAnim_.autoHideAt = now + kEjectLeftMs;

        // Relay to Top magnetic alignment guide after 1000ms + 120ms gap
        relayPending_   = true;
        relayIsPreview_ = isPreview;
        relayFireTick_  = now + kEjectLeftMs + kEjectRelayGapMs;
    } else if (ev == CameraEvent::Front || ev == CameraEvent::Rear || ev == CameraEvent::Detached) {
        if (leftAnim_.active && !leftAnim_.hiding) {
            leftAnim_.hiding    = true;
            leftAnim_.hideStart = now;
        }
        topMode_            = (ev == CameraEvent::Front) ? TopMode::Front
                            : (ev == CameraEvent::Rear)  ? TopMode::Rear
                                                         : TopMode::Detached;
        topAnim_.active     = true;
        topAnim_.hiding     = false;
        topAnim_.startTick  = now;
        topAnim_.autoHideAt = now + kAutoHideMs;
    } else if (ev == CameraEvent::Stored) {
        if (topAnim_.active && !topAnim_.hiding) {
            topAnim_.hiding    = true;
            topAnim_.hideStart = now;
        }
        leftTone_            = LeftTone::Stored;
        leftAnim_.active     = true;
        leftAnim_.hiding     = false;
        leftAnim_.startTick  = now;
        leftAnim_.autoHideAt = now + kAutoHideMs;
    }

    EnsureTickRunning();
    OnAnimTick();
}

void CameraOverlay::HideAll() {
    relayPending_    = false;
    leftAnim_.active = false;
    leftAnim_.hiding = false;
    topAnim_.active  = false;
    topAnim_.hiding  = false;
    if (hwndLeft_) {
        KillTimer(hwndLeft_, kTimerAnim);
        ShowWindow(hwndLeft_, SW_HIDE);
    }
    if (hwndTop_) {
        ShowWindow(hwndTop_, SW_HIDE);
    }
    ticking_ = false;
}

void CameraOverlay::EnsureTickRunning() {
    if (!ticking_ && hwndLeft_) {
        SetTimer(hwndLeft_, kTimerAnim, kFrameMs, nullptr);
        ticking_ = true;
    }
}

void CameraOverlay::StopTickIfIdle() {
    if (!leftAnim_.active && !topAnim_.active && !relayPending_) {
        if (ticking_ && hwndLeft_) {
            KillTimer(hwndLeft_, kTimerAnim);
            ticking_ = false;
        }
    }
}

void CameraOverlay::OnAnimTick() {
    ULONGLONG now = GetTickCount64();

    // Check left->top relay for Ejected state
    if (relayPending_ && now >= relayFireTick_) {
        relayPending_       = false;
        topMode_            = TopMode::Ejected;
        topAnim_.active     = true;
        topAnim_.hiding     = false;
        topAnim_.startTick  = now;
        topAnim_.autoHideAt = now + (relayIsPreview_ ? kEjectGuidePrevMs : kEjectGuideRealMs);
    }

    auto advance = [&](AnimChannel& ch, HWND hw) {
        if (!ch.active) return;
        if (!ch.hiding && ch.autoHideAt > 0 && now >= ch.autoHideAt) {
            ch.hiding    = true;
            ch.hideStart = now;
        }
        if (!ch.hiding) {
            float t = static_cast<float>(now - ch.startTick) / kSlideInMs;
            ch.progress = EaseOutExpo(t);
        } else {
            float t = static_cast<float>(now - ch.hideStart) / kSlideOutMs;
            if (t >= 1.0f) {
                ch.progress = 0.0f;
                ch.active   = false;
                ch.hiding   = false;
                ShowWindow(hw, SW_HIDE);
            } else {
                ch.progress = 1.0f - EaseInOutCubic(t);
            }
        }
    };

    advance(leftAnim_, hwndLeft_);
    advance(topAnim_,  hwndTop_);

    if (leftAnim_.active) RenderLeft(now);
    if (topAnim_.active)  RenderTop(now);

    StopTickIfIdle();
}

void CameraOverlay::BlitWicToLayeredWindow(HWND hwnd, IWICBitmap* bmp, int pxW, int pxH, int winX, int winY) {
    if (!hwnd || !bmp || pxW <= 0 || pxH <= 0) return;

    BITMAPINFO bi{};
    bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth       = pxW;
    bi.bmiHeader.biHeight      = -pxH; // top-down DIB
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    HDC screenDc = GetDC(nullptr);
    HDC memDc    = CreateCompatibleDC(screenDc);
    void* bits   = nullptr;
    HBITMAP hDib = CreateDIBSection(screenDc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (hDib && bits) {
        UINT stride = static_cast<UINT>(pxW) * 4;
        bmp->CopyPixels(nullptr, stride, stride * static_cast<UINT>(pxH), static_cast<BYTE*>(bits));

        HGDIOBJ oldObj = SelectObject(memDc, hDib);
        POINT ptSrc{ 0, 0 };
        POINT ptDst{ winX, winY };
        SIZE  sz{ pxW, pxH };
        BLENDFUNCTION bf{};
        bf.BlendOp             = AC_SRC_OVER;
        bf.SourceConstantAlpha = 255;
        bf.AlphaFormat         = AC_SRC_ALPHA;

        if (!IsWindowVisible(hwnd)) {
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        }
        UpdateLayeredWindow(hwnd, screenDc, &ptDst, &sz, memDc, &ptSrc, 0, &bf, ULW_ALPHA);
        SelectObject(memDc, oldObj);
        DeleteObject(hDib);
    }
    DeleteDC(memDc);
    ReleaseDC(nullptr, screenDc);
}

void CameraOverlay::RenderLeft(ULONGLONG now) {
    if (!wicLeft_ || !d2dFactory_) return;

    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        static_cast<float>(dpi_), static_cast<float>(dpi_)
    );
    ComPtr<ID2D1RenderTarget> rt;
    if (FAILED(d2dFactory_->CreateWicBitmapRenderTarget(wicLeft_.Get(), props, rt.GetAddressOf())) || !rt) return;

    rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

    float p    = leftAnim_.progress;
    float sec  = static_cast<float>(now - leftAnim_.startTick) / 1000.0f;
    float midY = kLeftWinH * 0.5f;

    // Color palette exact match to V13 Scheme 1 + B1 Off-Screen Glow
    bool isEject = (leftTone_ == LeftTone::Ejected);
    uint32_t cPeak = isEject ? (darkMode_ ? 0x7DD3FCu : 0x0284C7u) : (darkMode_ ? 0x6EE7B7u : 0x059669u);
    uint32_t cMain = isEject ? 0x0EA5E9u : 0x10B981u;
    uint32_t cTide = isEject ? 0x38BDF8u : 0x34D399u;
    uint32_t cRing = isEject ? 0x38BDF8u : 0x10B981u;
    uint32_t cCore = isEject ? 0xE0F2FEu : 0xD1FAE5u;
    float peakA    = darkMode_ ? 0.44f : 0.48f;
    float mainA    = darkMode_ ? 0.20f : 0.24f;
    float tideA    = darkMode_ ? 0.34f : 0.38f;

    rt->BeginDraw();
    rt->Clear(D2D1::ColorF(0, 0.0f));

    // 1. Off-screen B1 Tide Glow (breathing core + 2 staggered waves from left screen edge x=0)
    float coreCycle = 0.5f - 0.5f * std::cos(sec * (2.0f * kPi / 3.8f));
    float coreOp    = (0.62f + 0.38f * coreCycle) * p;
    float coreRx    = (112.0f + 26.0f * coreCycle);
    float coreRy    = (146.0f + 28.0f * coreCycle);
    float coreCx    = -26.0f + 10.0f * coreCycle - (1.0f - p) * 18.0f;

    D2D1_GRADIENT_STOP coreStops[4] = {
        { 0.00f, Rgba(cPeak, peakA * coreOp) },
        { 0.32f, Rgba(cMain, mainA * coreOp) },
        { 0.68f, Rgba(cMain, 0.045f * coreOp) },
        { 1.00f, Rgba(cMain, 0.0f) }
    };
    DrawRadialEllipse(rt.Get(), coreCx, midY, coreRx, coreRy, coreStops, 4);

    for (int w = 0; w < 2; ++w) {
        float phase = std::fmod(sec / 3.8f + w * 0.5f, 1.0f);
        float wOp = 0.0f;
        if (phase < 0.26f)      wOp = (phase / 0.26f) * 0.85f;
        else if (phase < 0.64f) wOp = 0.85f - ((phase - 0.26f) / 0.38f) * 0.50f;
        else                    wOp = 0.35f * (1.0f - (phase - 0.64f) / 0.36f);
        wOp *= p;
        if (wOp <= 0.01f) continue;

        float rx = 95.0f + 115.0f * phase;
        float ry = 130.0f + 120.0f * phase;
        float cx = -34.0f + 24.0f * phase - (1.0f - p) * 18.0f;
        D2D1_GRADIENT_STOP waveStops[4] = {
            { 0.00f, Rgba(cMain, tideA * wOp) },
            { 0.38f, Rgba(cTide, 0.16f * wOp) },
            { 0.72f, Rgba(cMain, 0.035f * wOp) },
            { 1.00f, Rgba(cMain, 0.0f) }
        };
        DrawRadialEllipse(rt.Get(), cx, midY, rx, ry, waveStops, 4);
    }

    // 2. Vertical Obsidian Pill (34 x 134 DIP at x = 10 DIP)
    float pillW = 34.0f;
    float pillH = 134.0f;
    float pillX = 10.0f - (1.0f - p) * 48.0f;
    float pillY = midY - pillH * 0.5f;

    // Soft ambient shadow
    D2D1_GRADIENT_STOP shStops[2] = {
        { 0.0f, Rgba(0x040914u, 0.28f * p) },
        { 1.0f, Rgba(0x040914u, 0.0f) }
    };
    DrawRadialEllipse(rt.Get(), pillX + pillW * 0.5f + 2.0f, midY + 4.0f, pillW * 0.85f, pillH * 0.58f, shStops, 2);

    D2D1_ROUNDED_RECT pillRr = D2D1::RoundedRect(D2D1::RectF(pillX, pillY, pillX + pillW, pillY + pillH), 17.0f, 17.0f);
    ComPtr<ID2D1SolidColorBrush> bgBr, rimBr, ringBr, coreBr, txtBr;
    rt->CreateSolidColorBrush(Rgba(0x0A0D14u, 0.96f * p), bgBr.GetAddressOf());
    rt->CreateSolidColorBrush(Rgba(0xFFFFFFu, 0.15f * p), rimBr.GetAddressOf());
    rt->FillRoundedRectangle(pillRr, bgBr.Get());
    rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(pillX + 0.5f, pillY + 0.5f, pillX + pillW - 0.5f, pillY + pillH - 0.5f), 16.5f, 16.5f), rimBr.Get(), 1.0f);

    // Pulsing micro-halo at top of vertical pill
    float pulse = 0.5f - 0.5f * std::cos(sec * (2.0f * kPi / 2.0f));
    float haloCx = pillX + pillW * 0.5f;
    float haloCy = pillY + 19.0f;
    float haloR  = 5.6f + 0.4f * pulse;
    rt->CreateSolidColorBrush(Rgba(cRing, (0.84f + 0.16f * pulse) * p), ringBr.GetAddressOf());
    rt->CreateSolidColorBrush(Rgba(cCore, 0.98f * p), coreBr.GetAddressOf());
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(haloCx, haloCy), haloR, haloR), ringBr.Get(), 1.5f);
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(haloCx, haloCy), 2.1f, 2.1f), coreBr.Get());

    // Vertical text: zh-CN stacks 6 upright chars; en rotates -90 deg cleanly along the pill spine
    if (english_ && tfLeftVertEn_) {
        rt->CreateSolidColorBrush(Rgba(0xFFFFFFu, 0.95f * p), txtBr.GetAddressOf());
        const wchar_t* label = isEject ? L"Ejected" : L"Stored";
        float tx = pillX + pillW * 0.5f;
        float ty = pillY + 33.0f + (pillH - 45.0f) * 0.5f;
        rt->SetTransform(D2D1::Matrix3x2F::Rotation(-90.0f, D2D1::Point2F(tx, ty)));
        D2D1_RECT_F tr = D2D1::RectF(tx - 44.0f, ty - 16.0f, tx + 44.0f, ty + 16.0f);
        rt->DrawTextW(label, static_cast<UINT32>(wcslen(label)), tfLeftVertEn_.Get(), tr, txtBr.Get());
        rt->SetTransform(D2D1::Matrix3x2F::Identity());
    } else if (tfLeftVert_) {
        rt->CreateSolidColorBrush(Rgba(0xFFFFFFu, 0.95f * p), txtBr.GetAddressOf());
        const wchar_t* label = isEject ? L"摄像头已弹出" : L"摄像头已收纳";
        float startY = pillY + 33.0f;
        float stepY  = 15.0f;
        for (int i = 0; i < 6 && label[i]; ++i) {
            D2D1_RECT_F chRc = D2D1::RectF(pillX, startY + i * stepY, pillX + pillW, startY + (i + 1) * stepY);
            rt->DrawTextW(&label[i], 1, tfLeftVert_.Get(), chRc, txtBr.Get());
        }
    }

    if (SUCCEEDED(rt->EndDraw())) {
        BlitWicToLayeredWindow(hwndLeft_, wicLeft_.Get(), leftPxW_, leftPxH_, leftWinX_, leftWinY_);
    }
}

void CameraOverlay::DrawTopIconEjected(ID2D1RenderTarget* rt, float cx, float cy, float phaseSec) {
    // Glowing cyan aura
    D2D1_GRADIENT_STOP glowStops[3] = {
        { 0.00f, Rgba(0x7DD3FCu, 0.48f) },
        { 0.70f, Rgba(0x38BDF8u, 0.14f) },
        { 1.00f, Rgba(0x38BDF8u, 0.0f) }
    };
    DrawRadialEllipse(rt, cx, cy, 10.5f, 10.5f, glowStops, 3);

    ComPtr<ID2D1SolidColorBrush> ring1, ring2, arcBr, coreBr;
    rt->CreateSolidColorBrush(Rgba(0x7DD3FCu, 0.25f), ring1.GetAddressOf());
    rt->CreateSolidColorBrush(Rgba(0xBAE6FDu, 0.18f), ring2.GetAddressOf());
    rt->CreateSolidColorBrush(Rgba(0x38BDF8u, 0.96f), arcBr.GetAddressOf());
    rt->CreateSolidColorBrush(Rgba(0xBAE6FDu, 0.98f), coreBr.GetAddressOf());

    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 8.4f, 8.4f), ring1.Get(), 1.25f);
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 6.2f, 6.2f), ring2.Get(), 0.7f);

    // Spinning 235-degree magnetic alignment arc (3.6s per rotation)
    float baseAngle = std::fmod(phaseSec * (2.0f * kPi / 3.6f), 2.0f * kPi) - kPi * 0.5f;
    ComPtr<ID2D1PathGeometry> geo;
    if (SUCCEEDED(d2dFactory_->CreatePathGeometry(geo.GetAddressOf())) && geo) {
        ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(geo->Open(sink.GetAddressOf())) && sink) {
            float r = 8.4f;
            float a0 = baseAngle;
            float a1 = baseAngle + 235.0f * (kPi / 180.0f);
            D2D1_POINT_2F p0 = D2D1::Point2F(cx + r * std::cos(a0), cy + r * std::sin(a0));
            D2D1_POINT_2F p1 = D2D1::Point2F(cx + r * std::cos(a1), cy + r * std::sin(a1));
            sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
            sink->AddArc(D2D1::ArcSegment(p1, D2D1::SizeF(r, r), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
            sink->EndFigure(D2D1_FIGURE_END_OPEN);
            sink->Close();

            ComPtr<ID2D1StrokeStyle> ss;
            D2D1_STROKE_STYLE_PROPERTIES ssp = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND);
            d2dFactory_->CreateStrokeStyle(ssp, nullptr, 0, ss.GetAddressOf());
            rt->DrawGeometry(geo.Get(), arcBr.Get(), 1.7f, ss.Get());
        }
    }

    float pulse = 0.5f - 0.5f * std::cos(phaseSec * (2.0f * kPi / 2.0f));
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 2.65f + 0.25f * pulse, 2.65f + 0.25f * pulse), coreBr.Get());
}

void CameraOverlay::DrawTopIconFront(ID2D1RenderTarget* rt, float cx, float cy, float phaseSec) {
    float pulse = 0.5f - 0.5f * std::cos(phaseSec * (2.0f * kPi / 2.8f));
    D2D1_GRADIENT_STOP auraStops[3] = {
        { 0.45f, Rgba(0x10B981u, 0.50f + 0.10f * pulse) },
        { 0.78f, Rgba(0x2DD4BFu, 0.20f) },
        { 1.00f, Rgba(0x10B981u, 0.0f) }
    };
    DrawRadialEllipse(rt, cx, cy, 10.5f, 10.5f, auraStops, 3);

    ComPtr<ID2D1SolidColorBrush> ringBr, innerRingBr, darkBr, aperBr, spec1Br, spec2Br;
    rt->CreateSolidColorBrush(Rgba(0x2DD4BFu, 0.95f), ringBr.GetAddressOf());
    rt->CreateSolidColorBrush(Rgba(0xA7F3D0u, 0.40f), innerRingBr.GetAddressOf());
    rt->CreateSolidColorBrush(Rgba(0x050811u, 1.0f),  darkBr.GetAddressOf());
    rt->CreateSolidColorBrush(Rgba(0x2DD4BFu, 0.48f), aperBr.GetAddressOf());
    rt->CreateSolidColorBrush(Rgba(0xE6FFFAu, 0.92f), spec1Br.GetAddressOf());
    rt->CreateSolidColorBrush(Rgba(0x5EEAD4u, 0.76f), spec2Br.GetAddressOf());

    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 8.6f, 8.6f), ringBr.Get(), 1.35f);
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 6.7f, 6.7f), innerRingBr.Get(), 0.7f);
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 5.6f, 5.6f), darkBr.Get());

    // Coated optical glass lens
    D2D1_GRADIENT_STOP lensStops[4] = {
        { 0.00f, Rgba(0x38BDF8u, 0.68f) },
        { 0.36f, Rgba(0x1E3A8Au, 0.88f) },
        { 0.74f, Rgba(0x090D1Au, 1.00f) },
        { 1.00f, Rgba(0x03050Au, 1.00f) }
    };
    DrawRadialEllipse(rt, cx - 1.1f, cy - 1.2f, 4.6f, 4.6f, lensStops, 4);

    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 2.1f, 2.1f), darkBr.Get());
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 2.1f, 2.1f), aperBr.Get(), 0.65f);
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx - 1.6f, cy - 1.8f), 1.15f, 1.15f), spec1Br.Get());
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + 1.7f, cy + 1.8f), 0.55f, 0.55f), spec2Br.Get());
}

void CameraOverlay::DrawTopIconRear(ID2D1RenderTarget* rt, float cx, float cy, float phaseSec) {
    float breath = 0.86f + 0.14f * (0.5f - 0.5f * std::cos(phaseSec * (2.0f * kPi / 2.6f)));
    float ox = cx;
    float oy = cy + 5.0f;

    // 76-degree upward glacial beam cone
    ComPtr<ID2D1PathGeometry> cone;
    if (SUCCEEDED(d2dFactory_->CreatePathGeometry(cone.GetAddressOf())) && cone) {
        ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(cone->Open(sink.GetAddressOf())) && sink) {
            D2D1_POINT_2F pL = D2D1::Point2F(cx - 7.5f, cy - 6.5f);
            D2D1_POINT_2F pR = D2D1::Point2F(cx + 7.5f, cy - 6.5f);
            sink->BeginFigure(D2D1::Point2F(ox, oy), D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine(pL);
            sink->AddArc(D2D1::ArcSegment(pR, D2D1::SizeF(13.5f, 13.5f), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();

            D2D1_GRADIENT_STOP bs[3] = {
                { 0.00f, Rgba(0x7DD3FCu, 0.60f * breath) },
                { 0.55f, Rgba(0x38BDF8u, 0.26f * breath) },
                { 1.00f, Rgba(0x38BDF8u, 0.03f * breath) }
            };
            ComPtr<ID2D1GradientStopCollection> sc;
            ComPtr<ID2D1LinearGradientBrush> lb;
            if (SUCCEEDED(rt->CreateGradientStopCollection(bs, 3, sc.GetAddressOf())) &&
                SUCCEEDED(rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(ox, oy), D2D1::Point2F(ox, cy - 8.5f)), sc.Get(), lb.GetAddressOf()))) {
                rt->FillGeometry(cone.Get(), lb.Get());
            }
        }
    }

    ComPtr<ID2D1SolidColorBrush> edgeBr, arc1Br, arc2Br, barBr, dotBr;
    rt->CreateSolidColorBrush(Rgba(0xBAE6FDu, 0.78f * breath), edgeBr.GetAddressOf());
    rt->CreateSolidColorBrush(Rgba(0xBAE6FDu, 0.85f * breath), arc1Br.GetAddressOf());
    rt->CreateSolidColorBrush(Rgba(0x7DD3FCu, 0.55f * breath), arc2Br.GetAddressOf());
    rt->CreateSolidColorBrush(Rgba(0xE0F2FEu, 0.96f),          barBr.GetAddressOf());
    rt->CreateSolidColorBrush(Rgba(0xE0F2FEu, 1.00f),          dotBr.GetAddressOf());

    ComPtr<ID2D1StrokeStyle> ss;
    d2dFactory_->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND), nullptr, 0, ss.GetAddressOf());

    rt->DrawLine(D2D1::Point2F(ox, oy), D2D1::Point2F(cx - 7.5f, cy - 6.5f), edgeBr.Get(), 1.2f, ss.Get());
    rt->DrawLine(D2D1::Point2F(ox, oy), D2D1::Point2F(cx + 7.5f, cy - 6.5f), edgeBr.Get(), 1.2f, ss.Get());

    // Two concentric radar wave arcs inside cone
    auto drawWaveArc = [&](float r, float xSpan, float yOff, ID2D1SolidColorBrush* br, float w) {
        ComPtr<ID2D1PathGeometry> g;
        if (SUCCEEDED(d2dFactory_->CreatePathGeometry(g.GetAddressOf())) && g) {
            ComPtr<ID2D1GeometrySink> s;
            if (SUCCEEDED(g->Open(s.GetAddressOf())) && s) {
                s->BeginFigure(D2D1::Point2F(cx - xSpan, cy + yOff), D2D1_FIGURE_BEGIN_HOLLOW);
                s->AddArc(D2D1::ArcSegment(D2D1::Point2F(cx + xSpan, cy + yOff), D2D1::SizeF(r, r), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
                s->EndFigure(D2D1_FIGURE_END_OPEN);
                s->Close();
                rt->DrawGeometry(g.Get(), br, w, ss.Get());
            }
        }
    };
    drawWaveArc(5.6f, 3.2f,  0.2f, arc1Br.Get(), 1.15f);
    drawWaveArc(9.4f, 5.4f, -3.2f, arc2Br.Get(), 1.05f);

    // Bottom screen bar + center dot
    rt->DrawLine(D2D1::Point2F(cx - 6.5f, cy + 5.5f), D2D1::Point2F(cx + 6.5f, cy + 5.5f), barBr.Get(), 2.0f, ss.Get());
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + 4.8f), 1.15f, 1.15f), dotBr.Get());
}

void CameraOverlay::DrawTopIconDetached(ID2D1RenderTarget* rt, float cx, float cy, float phaseSec) {
    // Soft coral-rose aura + bottom magnetic dock bar + gently upward-lifting separating arrow
    D2D1_GRADIENT_STOP auraStops[3] = {
        { 0.00f, Rgba(0xFB7185u, 0.44f) },
        { 0.62f, Rgba(0xF43F5Eu, 0.16f) },
        { 1.00f, Rgba(0xF43F5Eu, 0.00f) }
    };
    DrawRadialEllipse(rt, cx, cy + 0.5f, 10.2f, 10.2f, auraStops, 3);

    float wave   = 0.5f - 0.5f * std::cos(phaseSec * (2.0f * kPi / 2.4f));
    float lift   = 0.7f - 1.9f * wave;
    float arrowA = 0.88f + 0.12f * wave;

    ComPtr<ID2D1StrokeStyle> ss;
    D2D1_STROKE_STYLE_PROPERTIES ssp = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
    d2dFactory_->CreateStrokeStyle(ssp, nullptr, 0, ss.GetAddressOf());

    // Upward separating arrow (vertical shaft + open chevron)
    D2D1_GRADIENT_STOP aStops[3] = {
        { 0.00f, Rgba(0xFDA4AFu, arrowA) },
        { 0.55f, Rgba(0xFFE4E6u, arrowA) },
        { 1.00f, Rgba(0xFFFFFFu, arrowA) }
    };
    ComPtr<ID2D1GradientStopCollection> asc;
    ComPtr<ID2D1LinearGradientBrush> arrowBr;
    if (SUCCEEDED(rt->CreateGradientStopCollection(aStops, 3, asc.GetAddressOf())) &&
        SUCCEEDED(rt->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(cx, cy + 2.5f + lift), D2D1::Point2F(cx, cy - 6.8f + lift)),
            asc.Get(), arrowBr.GetAddressOf()))) {
        rt->DrawLine(D2D1::Point2F(cx, cy + 2.0f + lift), D2D1::Point2F(cx, cy - 5.9f + lift), arrowBr.Get(), 1.8f, ss.Get());
        ComPtr<ID2D1PathGeometry> chev;
        if (SUCCEEDED(d2dFactory_->CreatePathGeometry(chev.GetAddressOf())) && chev) {
            ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(chev->Open(sink.GetAddressOf())) && sink) {
                sink->BeginFigure(D2D1::Point2F(cx - 4.3f, cy - 1.9f + lift), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(D2D1::Point2F(cx, cy - 6.3f + lift));
                sink->AddLine(D2D1::Point2F(cx + 4.3f, cy - 1.9f + lift));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                rt->DrawGeometry(chev.Get(), arrowBr.Get(), 1.8f, ss.Get());
            }
        }
    }

    // Anchored bottom magnetic bezel dock bar
    D2D1_GRADIENT_STOP bStops[3] = {
        { 0.00f, Rgba(0xFDA4AFu, 0.76f) },
        { 0.50f, Rgba(0xFFF1F2u, 0.96f) },
        { 1.00f, Rgba(0xFDA4AFu, 0.76f) }
    };
    ComPtr<ID2D1GradientStopCollection> bsc;
    ComPtr<ID2D1LinearGradientBrush> barBr;
    if (SUCCEEDED(rt->CreateGradientStopCollection(bStops, 3, bsc.GetAddressOf())) &&
        SUCCEEDED(rt->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(cx - 6.5f, cy + 6.4f), D2D1::Point2F(cx + 6.5f, cy + 6.4f)),
            bsc.Get(), barBr.GetAddressOf()))) {
        rt->DrawLine(D2D1::Point2F(cx - 6.5f, cy + 6.4f), D2D1::Point2F(cx + 6.5f, cy + 6.4f), barBr.Get(), 2.0f, ss.Get());
    }
}

void CameraOverlay::RenderTop(ULONGLONG now) {
    if (!wicTop_ || !d2dFactory_) return;

    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        static_cast<float>(dpi_), static_cast<float>(dpi_)
    );
    ComPtr<ID2D1RenderTarget> rt;
    if (FAILED(d2dFactory_->CreateWicBitmapRenderTarget(wicTop_.Get(), props, rt.GetAddressOf())) || !rt) return;

    rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

    float p    = topAnim_.progress;
    float sec  = static_cast<float>(now - topAnim_.startTick) / 1000.0f;
    float midX = kTopWinW * 0.5f;

    uint32_t cPeak = 0x0284C7u, cMain = 0x0EA5E9u, cTide = 0x38BDF8u;
    const wchar_t* label = english_ ? L"Camera Ready to Dock" : L"摄像头等待吸附";
    if (topMode_ == TopMode::Ejected) {
        cPeak = darkMode_ ? 0x7DD3FCu : 0x0284C7u;
        cMain = 0x0EA5E9u;
        cTide = 0x38BDF8u;
        label = english_ ? L"Camera Ready to Dock" : L"摄像头等待吸附";
    } else if (topMode_ == TopMode::Front) {
        cPeak = darkMode_ ? 0x6EE7B7u : 0x059669u;
        cMain = 0x10B981u;
        cTide = 0x34D399u;
        label = english_ ? L"Front Camera Docked" : L"前置摄像头已吸附";
    } else if (topMode_ == TopMode::Rear) {
        cPeak = darkMode_ ? 0x93C5FDu : 0x2563EBu;
        cMain = 0x3B82F6u;
        cTide = 0x60A5FAu;
        label = english_ ? L"Rear Camera Docked" : L"后置摄像头已吸附";
    } else {
        cPeak = darkMode_ ? 0xFDA4AFu : 0xE11D48u;
        cMain = 0xF43F5Eu;
        cTide = 0xFB7185u;
        label = english_ ? L"Camera Detached" : L"摄像头已分离";
    }
    float peakA = darkMode_ ? 0.44f : 0.56f;
    float mainA = darkMode_ ? 0.20f : 0.34f;
    float tideA = darkMode_ ? 0.36f : 0.46f;

    rt->BeginDraw();
    rt->Clear(D2D1::ColorF(0, 0.0f));

    // 1. Off-screen B1 Top Aurora (breathing core + 2 staggered waves pouring from top bezel y=0)
    float coreCycle = 0.5f - 0.5f * std::cos(sec * (2.0f * kPi / 3.8f));
    float coreOp    = (0.62f + 0.38f * coreCycle) * p;
    float coreRx    = (185.0f + 42.0f * coreCycle);
    float coreRy    = (108.0f + 22.0f * coreCycle);
    float coreCy    = -32.0f + 10.0f * coreCycle - (1.0f - p) * 18.0f;

    D2D1_GRADIENT_STOP coreStops[4] = {
        { 0.00f, Rgba(cPeak, peakA * coreOp) },
        { 0.34f, Rgba(cMain, mainA * coreOp) },
        { 0.70f, Rgba(cMain, 0.045f * coreOp) },
        { 1.00f, Rgba(cMain, 0.0f) }
    };
    DrawRadialEllipse(rt.Get(), midX, coreCy, coreRx, coreRy, coreStops, 4);

    for (int w = 0; w < 2; ++w) {
        float phase = std::fmod(sec / 3.8f + w * 0.5f, 1.0f);
        float wOp = 0.0f;
        if (phase < 0.26f)      wOp = (phase / 0.26f) * 0.86f;
        else if (phase < 0.64f) wOp = 0.86f - ((phase - 0.26f) / 0.38f) * 0.50f;
        else                    wOp = 0.36f * (1.0f - (phase - 0.64f) / 0.36f);
        wOp *= p;
        if (wOp <= 0.01f) continue;

        float rx = 160.0f + 175.0f * phase;
        float ry = 88.0f  + 112.0f * phase;
        float cy = -42.0f + 24.0f  * phase - (1.0f - p) * 18.0f;
        D2D1_GRADIENT_STOP waveStops[4] = {
            { 0.00f, Rgba(cMain, tideA * wOp) },
            { 0.40f, Rgba(cTide, 0.18f * wOp) },
            { 0.72f, Rgba(cMain, 0.038f * wOp) },
            { 1.00f, Rgba(cMain, 0.0f) }
        };
        DrawRadialEllipse(rt.Get(), midX, cy, rx, ry, waveStops, 4);
    }

    // 2. Equal-Width Top Obsidian Pill (168 DIP zh-CN / 188 DIP en, fixed left icon + centered right text)
    float pillW = english_ ? 188.0f : 168.0f;
    float pillH = 36.0f;
    float pillX = midX - pillW * 0.5f;
    float pillY = 10.0f - (1.0f - p) * 48.0f;

    D2D1_GRADIENT_STOP shStops[2] = {
        { 0.0f, Rgba(0x040914u, 0.30f * p) },
        { 1.0f, Rgba(0x040914u, 0.0f) }
    };
    DrawRadialEllipse(rt.Get(), midX, pillY + pillH * 0.5f + 5.0f, pillW * 0.58f, pillH * 0.85f, shStops, 2);

    D2D1_ROUNDED_RECT pillRr = D2D1::RoundedRect(D2D1::RectF(pillX, pillY, pillX + pillW, pillY + pillH), 18.0f, 18.0f);
    ComPtr<ID2D1SolidColorBrush> bgBr, rimBr, txtBr;
    rt->CreateSolidColorBrush(Rgba(0x0A0D14u, 0.96f * p), bgBr.GetAddressOf());
    rt->CreateSolidColorBrush(Rgba(0xFFFFFFu, 0.16f * p), rimBr.GetAddressOf());
    rt->FillRoundedRectangle(pillRr, bgBr.Get());
    rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(pillX + 0.5f, pillY + 0.5f, pillX + pillW - 0.5f, pillY + pillH - 0.5f), 17.5f, 17.5f), rimBr.Get(), 1.0f);

    // 3. Bespoke 22x22 Vector Icon + Centered Label (uniform fade-out opacity via D2D Layer)
    ComPtr<ID2D1Layer> iconLayer;
    bool pushedLayer = false;
    if (p < 0.995f && SUCCEEDED(rt->CreateLayer(iconLayer.GetAddressOf())) && iconLayer) {
        rt->PushLayer(D2D1::LayerParameters(
            D2D1::RectF(pillX, pillY, pillX + pillW, pillY + pillH),
            nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), p), iconLayer.Get());
        pushedLayer = true;
    }

    float iconCx = pillX + 20.0f;
    float iconCy = pillY + pillH * 0.5f;
    if (topMode_ == TopMode::Ejected)       DrawTopIconEjected(rt.Get(), iconCx, iconCy, sec);
    else if (topMode_ == TopMode::Front)    DrawTopIconFront(rt.Get(), iconCx, iconCy, sec);
    else if (topMode_ == TopMode::Rear)     DrawTopIconRear(rt.Get(), iconCx, iconCy, sec);
    else                                    DrawTopIconDetached(rt.Get(), iconCx, iconCy, sec);

    if (pushedLayer) {
        rt->PopLayer();
    }

    IDWriteTextFormat* tfTop = (english_ && tfTopLabelEn_) ? tfTopLabelEn_.Get() : tfTopLabel_.Get();
    if (tfTop) {
        rt->CreateSolidColorBrush(Rgba(0xFFFFFFu, 0.95f * p), txtBr.GetAddressOf());
        D2D1_RECT_F tr = D2D1::RectF(pillX + 37.0f, pillY - 0.5f, pillX + pillW - 12.0f, pillY + pillH - 0.5f);
        rt->DrawTextW(label, static_cast<UINT32>(wcslen(label)), tfTop, tr, txtBr.Get());
    }

    if (SUCCEEDED(rt->EndDraw())) {
        BlitWicToLayeredWindow(hwndTop_, wicTop_.Get(), topPxW_, topPxH_, topWinX_, topWinY_);
    }
}

LRESULT CALLBACK CameraOverlay::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    auto* self = reinterpret_cast<CameraOverlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self && msg == WM_TIMER && wp == kTimerAnim) {
        self->OnAnimTick();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace turbox
