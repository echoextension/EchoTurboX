// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#include "color_wheel.h"
#include "../core/skin_palette.h"
#include <dwmapi.h>
#include <shellscalingapi.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif

namespace turbox {

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kWheelClassName[] = L"TurboX_ColorWheel_Wnd";
constexpr float kDlgW = 280.0f;
constexpr float kDlgH = 382.0f;
constexpr float kPi   = 3.14159265358979323846f;

constexpr uint32_t kPresetColors[6] = {
    0x00F5F7FA,
    0x00141923,
    0x00D4A853,
    0x0038BDF8,
    0x003DD69C,
    0x00C084FC
};

uint32_t HsvToRgb(float h, float s, float v) {
    h = std::fmod(h, 360.0f);
    if (h < 0.0f) h += 360.0f;
    s = std::clamp(s, 0.0f, 1.0f);
    v = std::clamp(v, 0.0f, 1.0f);
    float c = v * s;
    float x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    float m = v - c;
    float r = 0, g = 0, b = 0;
    if (h < 60)       { r = c; g = x; b = 0; }
    else if (h < 120) { r = x; g = c; b = 0; }
    else if (h < 180) { r = 0; g = c; b = x; }
    else if (h < 240) { r = 0; g = x; b = c; }
    else if (h < 300) { r = x; g = 0; b = c; }
    else              { r = c; g = 0; b = x; }
    uint32_t R = static_cast<uint32_t>(std::round((r + m) * 255.0f));
    uint32_t G = static_cast<uint32_t>(std::round((g + m) * 255.0f));
    uint32_t B = static_cast<uint32_t>(std::round((b + m) * 255.0f));
    return (R << 16) | (G << 8) | B;
}

void RgbToHsv(uint32_t rgb, float& h, float& s, float& v) {
    float r = ((rgb >> 16) & 0xFF) / 255.0f;
    float g = ((rgb >> 8) & 0xFF) / 255.0f;
    float b = (rgb & 0xFF) / 255.0f;
    float mx = std::max({ r, g, b });
    float mn = std::min({ r, g, b });
    float d = mx - mn;
    v = mx;
    s = (mx > 1e-5f) ? (d / mx) : 0.0f;
    if (d < 1e-5f)       h = 0.0f;
    else if (mx == r)    h = 60.0f * std::fmod(((g - b) / d), 6.0f);
    else if (mx == g)    h = 60.0f * (((b - r) / d) + 2.0f);
    else                 h = 60.0f * (((r - g) / d) + 4.0f);
    if (h < 0.0f) h += 360.0f;
}

bool PtInRF(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

} // namespace

ColorWheelDialog::ColorWheelDialog() = default;

ColorWheelDialog::~ColorWheelDialog() {
    DiscardDeviceResources();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

bool ColorWheelDialog::Create(HINSTANCE hInst,
                              std::function<void(uint32_t)> onLivePreview,
                              std::function<void(uint32_t)> onCommit,
                              std::function<void(uint32_t)> onCancel) {
    hInst_         = hInst;
    onLivePreview_ = std::move(onLivePreview);
    onCommit_      = std::move(onCommit);
    onCancel_      = std::move(onCancel);

    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf()))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf())))) return false;

    auto mk = [&](const wchar_t* face, const wchar_t* loc, DWRITE_FONT_WEIGHT w, float sz, DWRITE_TEXT_ALIGNMENT al, ComPtr<IDWriteTextFormat>& out) {
        if (FAILED(dwriteFactory_->CreateTextFormat(face, nullptr, w, DWRITE_FONT_STYLE_NORMAL,
                                                    DWRITE_FONT_STRETCH_NORMAL, sz, loc, out.GetAddressOf())) &&
            wcscmp(face, L"Segoe UI Variable Text") == 0) {
            dwriteFactory_->CreateTextFormat(L"Segoe UI", nullptr, w, DWRITE_FONT_STYLE_NORMAL,
                                             DWRITE_FONT_STRETCH_NORMAL, sz, loc, out.GetAddressOf());
        }
        if (out) {
            out->SetTextAlignment(al);
            out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
    };
    mk(L"Microsoft YaHei UI",     L"zh-CN", DWRITE_FONT_WEIGHT_BOLD,      14.0f, DWRITE_TEXT_ALIGNMENT_LEADING, tfTitle_);
    mk(L"Microsoft YaHei UI",     L"zh-CN", DWRITE_FONT_WEIGHT_NORMAL,    11.0f, DWRITE_TEXT_ALIGNMENT_LEADING, tfSmall_);
    mk(L"Microsoft YaHei UI",     L"zh-CN", DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.0f, DWRITE_TEXT_ALIGNMENT_CENTER,  tfBtn_);
    mk(L"Segoe UI Variable Text", L"en-US", DWRITE_FONT_WEIGHT_BOLD,      14.0f, DWRITE_TEXT_ALIGNMENT_LEADING, tfTitleEn_);
    mk(L"Segoe UI Variable Text", L"en-US", DWRITE_FONT_WEIGHT_NORMAL,    11.0f, DWRITE_TEXT_ALIGNMENT_LEADING, tfSmallEn_);
    mk(L"Segoe UI Variable Text", L"en-US", DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.0f, DWRITE_TEXT_ALIGNMENT_CENTER,  tfBtnEn_);
    mk(L"Bahnschrift",            L"en-US", DWRITE_FONT_WEIGHT_SEMI_BOLD, 18.0f, DWRITE_TEXT_ALIGNMENT_CENTER,  tfPreview_);

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst_;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kWheelClassName;
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        kWheelClassName, L"自定义托盘颜色",
        WS_POPUP, 0, 0, 280, 382,
        nullptr, nullptr, hInst_, this
    );
    if (!hwnd_) return false;

    dpi_ = GetDpiForWindow(hwnd_);
    if (dpi_ == 0) dpi_ = 96;

    DWORD corner = DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    return true;
}

void ColorWheelDialog::SetLanguage(bool english) {
    english_ = english;
    if (hwnd_) {
        SetWindowTextW(hwnd_, english_ ? L"Custom Tray Color" : L"自定义托盘颜色");
        if (IsWindowVisible(hwnd_)) {
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }
}

void ColorWheelDialog::Show(const RECT* anchorRect, uint32_t initialRgb, int currentTempC, ThemePref themePref,
                            bool dockRightOfAnchor, SkinId skinId, UiStyle uiStyle, bool english) {
    if (!hwnd_) return;
    initialRgb_   = initialRgb & 0x00FFFFFFu;
    previewTempC_ = (currentTempC > 0) ? currentTempC : 42;
    committed_    = false;
    RgbToHsv(initialRgb_, hue_, sat_, val_);
    wheelBmpVal_  = -1.0f;

    darkMode_ = IsDarkThemeEffective(themePref);
    english_  = english;
    skinId_   = skinId;
    uiStyle_  = uiStyle;
    SetWindowTextW(hwnd_, english_ ? L"Custom Tray Color" : L"自定义托盘颜色");
    BOOL dm = darkMode_ ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dm, sizeof(dm));
    const SkinPalette pal = SkinPaletteFor(skinId_, darkMode_, uiStyle_);
    COLORREF borderCol = RgbToColorRef(pal.wheelBorder);
    DwmSetWindowAttribute(hwnd_, DWMWA_BORDER_COLOR, &borderCol, sizeof(borderCol));

    POINT pt{};
    if (anchorRect && anchorRect->right > anchorRect->left) {
        pt.x = (anchorRect->left + anchorRect->right) / 2;
        pt.y = (anchorRect->top + anchorRect->bottom) / 2;
    } else {
        GetCursorPos(&pt);
    }

    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    UINT dx = 96, dy = 96;
    if (SUCCEEDED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy)) && dx > 0) dpi_ = dx;
    float sc = dpi_ / 96.0f;

    int w = static_cast<int>(std::round(kDlgW * sc));
    int h = static_cast<int>(std::round(kDlgH * sc));
    int margin = static_cast<int>(std::round(12.0f * sc));

    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(mon, &mi);
    RECT wa = mi.rcWork;

    int x = pt.x - w / 2;
    int y = wa.bottom - h - margin;
    if (dockRightOfAnchor && anchorRect && anchorRect->right > anchorRect->left) {
        int rightX = anchorRect->right + margin;
        int leftX  = anchorRect->left - w - margin;
        if (rightX + w <= wa.right - margin) {
            x = rightX;
        } else if (leftX >= wa.left + margin) {
            x = leftX;
        } else {
            x = wa.right - w - margin;
        }
        y = anchorRect->top + static_cast<int>(std::round(112.0f * sc));
    }

    if (x + w > wa.right - margin) x = wa.right - w - margin;
    if (x < wa.left + margin) x = wa.left + margin;
    if (y + h > wa.bottom - margin) y = wa.bottom - h - margin;
    if (y < wa.top + margin) y = wa.top + margin;

    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, w, h, SWP_SHOWWINDOW);
    SetForegroundWindow(hwnd_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void ColorWheelDialog::Hide() {
    if (hwnd_ && IsWindowVisible(hwnd_)) {
        ShowWindow(hwnd_, SW_HIDE);
        dragMode_ = DragMode::None;
        hoverId_  = HitId::None;
    }
}

bool ColorWheelDialog::IsVisible() const {
    return hwnd_ && IsWindowVisible(hwnd_);
}

uint32_t ColorWheelDialog::CurrentRgb() const {
    return HsvToRgb(hue_, sat_, val_);
}

bool ColorWheelDialog::EnsureDeviceResources() {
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
        wheelBmp_.Reset();
        wheelBmpVal_ = -1.0f;
    }
    return SUCCEEDED(hr);
}

void ColorWheelDialog::DiscardDeviceResources() {
    wheelBmp_.Reset();
    rt_.Reset();
}

void ColorWheelDialog::BuildWheelBitmap() {
    if (!rt_) return;
    if (wheelBmp_ && std::fabs(wheelBmpVal_ - val_) < 0.005f) return;

    const int dim = 256;
    const float half = dim * 0.5f;
    const float rad  = half - 2.0f;
    std::vector<uint32_t> pixels(dim * dim, 0);

    for (int py = 0; py < dim; ++py) {
        float dy = (py + 0.5f) - half;
        for (int px = 0; px < dim; ++px) {
            float dx = (px + 0.5f) - half;
            float dist = std::sqrt(dx * dx + dy * dy);
            if (dist <= rad + 1.0f) {
                float alpha = std::clamp((rad + 1.0f - dist), 0.0f, 1.0f);
                float sat = std::clamp(dist / rad, 0.0f, 1.0f);
                float ang = std::atan2(dy, dx) * (180.0f / kPi);
                if (ang < 0.0f) ang += 360.0f;
                uint32_t rgb = HsvToRgb(ang, sat, val_);
                uint32_t r = static_cast<uint32_t>(((rgb >> 16) & 0xFF) * alpha);
                uint32_t g = static_cast<uint32_t>(((rgb >> 8) & 0xFF) * alpha);
                uint32_t b = static_cast<uint32_t>((rgb & 0xFF) * alpha);
                uint32_t a = static_cast<uint32_t>(alpha * 255.0f);
                pixels[py * dim + px] = (a << 24) | (r << 16) | (g << 8) | b;
            }
        }
    }

    D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)
    );
    wheelBmp_.Reset();
    rt_->CreateBitmap(D2D1::SizeU(dim, dim), pixels.data(), dim * 4, props, wheelBmp_.GetAddressOf());
    wheelBmpVal_ = val_;
}

void ColorWheelDialog::Render() {
    if (!EnsureDeviceResources()) return;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    D2D1_SIZE_U pxSz = D2D1::SizeU(std::max<UINT32>(1, rc.right - rc.left), std::max<UINT32>(1, rc.bottom - rc.top));
    if (rt_->GetPixelSize().width != pxSz.width || rt_->GetPixelSize().height != pxSz.height) {
        rt_->Resize(pxSz);
    }
    rt_->SetDpi(static_cast<float>(dpi_), static_cast<float>(dpi_));

    BuildWheelBitmap();

    // Synced with active Art 14 hardware skin, theme, and UI style (Mica / Art14)
    const SkinPalette pal      = SkinPaletteFor(skinId_, darkMode_, uiStyle_);
    const D2D1_COLOR_F cBg     = D2D1::ColorF(pal.wheelBg);
    const D2D1_COLOR_F cBorder = D2D1::ColorF(pal.wheelBorder);
    const D2D1_COLOR_F cText   = D2D1::ColorF(pal.wheelText);
    const D2D1_COLOR_F cMuted  = D2D1::ColorF(pal.wheelMuted);
    const D2D1_COLOR_F cAccent = D2D1::ColorF(pal.wheelAccent);
    const D2D1_COLOR_F cAccTxt = D2D1::ColorF(pal.wheelAccTxt);
    const D2D1_COLOR_F cBtnBg  = D2D1::ColorF(pal.wheelBtnBg);
    const D2D1_COLOR_F cBtnHov = D2D1::ColorF(pal.wheelBtnHov);

    ComPtr<ID2D1SolidColorBrush> br;
    rt_->CreateSolidColorBrush(cText, br.GetAddressOf());

    auto fillRR = [&](D2D1_RECT_F r, float rad, D2D1_COLOR_F col) {
        br->SetColor(col);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), br.Get());
    };
    auto strokeRR = [&](D2D1_RECT_F r, float rad, D2D1_COLOR_F col, float w = 1.0f) {
        br->SetColor(col);
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(r, rad, rad), br.Get(), w);
    };
    auto drawTxt = [&](const std::wstring& s, IDWriteTextFormat* f, D2D1_RECT_F r, D2D1_COLOR_F col) {
        if (!f) return;
        br->SetColor(col);
        rt_->DrawTextW(s.c_str(), static_cast<UINT32>(s.size()), f, r, br.Get());
    };

    const uint32_t curRgb = CurrentRgb();
    const bool lightTb = IsSystemTaskbarLight();

    rt_->BeginDraw();
    rt_->Clear(cBg);
    strokeRR(D2D1::RectF(0.5f, 0.5f, kDlgW - 0.5f, kDlgH - 0.5f), 8.0f, cBorder);

    const float pad = 16.0f;
    IDWriteTextFormat* fTitle = (english_ && tfTitleEn_) ? tfTitleEn_.Get() : tfTitle_.Get();
    IDWriteTextFormat* fSmall = (english_ && tfSmallEn_) ? tfSmallEn_.Get() : tfSmall_.Get();
    IDWriteTextFormat* fBtn   = (english_ && tfBtnEn_)   ? tfBtnEn_.Get()   : tfBtn_.Get();
    drawTxt(english_ ? L"Custom Tray Color" : L"自定义托盘颜色", fTitle, D2D1::RectF(pad, 14.0f, 196.0f, 34.0f), cText);

    D2D1_RECT_F rcPrev = D2D1::RectF(kDlgW - pad - 44.0f, 11.0f, kDlgW - pad, 37.0f);
    fillRR(rcPrev, 6.0f, lightTb ? D2D1::ColorF(0xE8ECF2) : D2D1::ColorF(0x14161B));
    strokeRR(rcPrev, 6.0f, cBorder);
    drawTxt(std::to_wstring(previewTempC_), tfPreview_.Get(), rcPrev, D2D1::ColorF(curRgb));

    if (wheelBmp_) {
        D2D1_RECT_F dst = D2D1::RectF(wheelCx_ - wheelR_, wheelCy_ - wheelR_, wheelCx_ + wheelR_, wheelCy_ + wheelR_);
        rt_->DrawBitmap(wheelBmp_.Get(), dst, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    }

    float radAng = hue_ * (kPi / 180.0f);
    float selX = wheelCx_ + std::cos(radAng) * sat_ * wheelR_;
    float selY = wheelCy_ + std::sin(radAng) * sat_ * wheelR_;
    br->SetColor(D2D1::ColorF(curRgb));
    rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(selX, selY), 6.5f, 6.5f), br.Get());
    br->SetColor(D2D1::ColorF(0x000000, 0.7f));
    rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(selX, selY), 7.5f, 7.5f), br.Get(), 1.5f);
    br->SetColor(D2D1::ColorF(0xFFFFFF));
    rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(selX, selY), 6.0f, 6.0f), br.Get(), 2.0f);

    float barY = 240.0f;
    wchar_t hexBuf[48]{};
    swprintf_s(hexBuf, english_ ? L"Brightness %d%%   #%06X" : L"明度 %d%%   #%06X",
               static_cast<int>(std::round(val_ * 100.0f)), curRgb);
    drawTxt(hexBuf, fSmall, D2D1::RectF(pad, barY - 16.0f, kDlgW - pad, barY - 1.0f), cMuted);

    rcValBar_ = D2D1::RectF(pad, barY + 2.0f, kDlgW - pad, barY + 18.0f);
    D2D1_GRADIENT_STOP stops[2] = {
        { 0.0f, D2D1::ColorF(0x000000) },
        { 1.0f, D2D1::ColorF(HsvToRgb(hue_, sat_, 1.0f)) }
    };
    ComPtr<ID2D1GradientStopCollection> stopCol;
    ComPtr<ID2D1LinearGradientBrush> gradBr;
    if (SUCCEEDED(rt_->CreateGradientStopCollection(stops, 2, stopCol.GetAddressOf())) &&
        SUCCEEDED(rt_->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(rcValBar_.left, 0), D2D1::Point2F(rcValBar_.right, 0)),
            stopCol.Get(), gradBr.GetAddressOf()))) {
        rt_->FillRoundedRectangle(D2D1::RoundedRect(rcValBar_, 8.0f, 8.0f), gradBr.Get());
    }
    strokeRR(rcValBar_, 8.0f, cBorder);

    float kx = rcValBar_.left + val_ * (rcValBar_.right - rcValBar_.left);
    float ky = (rcValBar_.top + rcValBar_.bottom) * 0.5f;
    br->SetColor(D2D1::ColorF(0xFFFFFF));
    rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(kx, ky), 8.0f, 8.0f), br.Get());
    br->SetColor(cBorder);
    rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(kx, ky), 8.0f, 8.0f), br.Get(), 1.5f);

    float py = 282.0f;
    drawTxt(english_ ? L"Presets" : L"常用预设", fSmall, D2D1::RectF(pad, py - 16.0f, 120.0f, py - 1.0f), cMuted);
    float swSize = 26.0f;
    float swGap  = (kDlgW - pad * 2.0f - swSize * 6.0f) / 5.0f;
    for (int i = 0; i < 6; ++i) {
        float sx = pad + i * (swSize + swGap);
        rcPresets_[i] = D2D1::RectF(sx, py + 2.0f, sx + swSize, py + 2.0f + swSize);
        fillRR(rcPresets_[i], 13.0f, D2D1::ColorF(kPresetColors[i]));
        bool selected = (curRgb == kPresetColors[i]);
        strokeRR(rcPresets_[i], 13.0f, selected ? cAccent : cBorder, selected ? 2.2f : 1.0f);
    }

    float btnY = 334.0f;
    float btnH = 32.0f;
    float btnW = (kDlgW - pad * 2.0f - 10.0f) * 0.5f;
    rcBtnCancel_ = D2D1::RectF(pad, btnY, pad + btnW, btnY + btnH);
    rcBtnOk_     = D2D1::RectF(pad + btnW + 10.0f, btnY, kDlgW - pad, btnY + btnH);

    fillRR(rcBtnCancel_, 7.0f, hoverId_ == HitId::BtnCancel ? cBtnHov : cBtnBg);
    strokeRR(rcBtnCancel_, 7.0f, cBorder);
    drawTxt(english_ ? L"Cancel" : L"取消", fBtn, rcBtnCancel_, cText);

    fillRR(rcBtnOk_, 7.0f, cAccent);
    drawTxt(english_ ? L"OK" : L"确定", fBtn, rcBtnOk_, cAccTxt);

    if (rt_->EndDraw() == D2DERR_RECREATE_TARGET) DiscardDeviceResources();
}

void ColorWheelDialog::UpdateFromWheel(float x, float y) {
    float dx = x - wheelCx_;
    float dy = y - wheelCy_;
    float dist = std::sqrt(dx * dx + dy * dy);
    sat_ = std::clamp(dist / wheelR_, 0.0f, 1.0f);
    hue_ = std::atan2(dy, dx) * (180.0f / kPi);
    if (hue_ < 0.0f) hue_ += 360.0f;
    if (onLivePreview_) onLivePreview_(CurrentRgb());
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void ColorWheelDialog::UpdateFromValueBar(float x) {
    val_ = std::clamp((x - rcValBar_.left) / (rcValBar_.right - rcValBar_.left), 0.12f, 1.0f);
    if (onLivePreview_) onLivePreview_(CurrentRgb());
    InvalidateRect(hwnd_, nullptr, FALSE);
}

ColorWheelDialog::HitId ColorWheelDialog::HitTest(float x, float y) const {
    if (PtInRF(rcBtnOk_, x, y))     return HitId::BtnOk;
    if (PtInRF(rcBtnCancel_, x, y)) return HitId::BtnCancel;
    for (int i = 0; i < 6; ++i) {
        if (PtInRF(rcPresets_[i], x, y)) return static_cast<HitId>(static_cast<int>(HitId::Preset0) + i);
    }
    return HitId::None;
}

LRESULT CALLBACK ColorWheelDialog::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    ColorWheelDialog* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = reinterpret_cast<ColorWheelDialog*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<ColorWheelDialog*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->HandleMessage(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT ColorWheelDialog::HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
    float sc = dpi_ / 96.0f;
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

    case WM_LBUTTONDOWN: {
        float x = GET_X_LPARAM(lp) / sc;
        float y = GET_Y_LPARAM(lp) / sc;
        float dx = x - wheelCx_, dy = y - wheelCy_;
        if (dx * dx + dy * dy <= (wheelR_ + 8.0f) * (wheelR_ + 8.0f)) {
            dragMode_ = DragMode::Wheel;
            SetCapture(hwnd_);
            UpdateFromWheel(x, y);
            return 0;
        }
        D2D1_RECT_F barHit = D2D1::RectF(rcValBar_.left - 8.0f, rcValBar_.top - 8.0f, rcValBar_.right + 8.0f, rcValBar_.bottom + 8.0f);
        if (PtInRF(barHit, x, y)) {
            dragMode_ = DragMode::ValueBar;
            SetCapture(hwnd_);
            UpdateFromValueBar(x);
            return 0;
        }
        HitId h = HitTest(x, y);
        if (h >= HitId::Preset0 && h <= HitId::Preset5) {
            int idx = static_cast<int>(h) - static_cast<int>(HitId::Preset0);
            RgbToHsv(kPresetColors[idx], hue_, sat_, val_);
            if (onLivePreview_) onLivePreview_(CurrentRgb());
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        if (h == HitId::BtnOk) {
            committed_ = true;
            uint32_t rgb = CurrentRgb();
            Hide();
            if (onCommit_) onCommit_(rgb);
            return 0;
        }
        if (h == HitId::BtnCancel) {
            committed_ = false;
            Hide();
            if (onCancel_) onCancel_(initialRgb_);
            return 0;
        }
        return 0;
    }

    case WM_MOUSEMOVE: {
        float x = GET_X_LPARAM(lp) / sc;
        float y = GET_Y_LPARAM(lp) / sc;
        if (dragMode_ == DragMode::Wheel) {
            UpdateFromWheel(x, y);
        } else if (dragMode_ == DragMode::ValueBar) {
            UpdateFromValueBar(x);
        } else {
            HitId h = HitTest(x, y);
            if (h != hoverId_) {
                hoverId_ = h;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
        }
        return 0;
    }

    case WM_LBUTTONUP:
        if (dragMode_ != DragMode::None) {
            dragMode_ = DragMode::None;
            ReleaseCapture();
        }
        return 0;

    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) {
            committed_ = false;
            Hide();
            if (onCancel_) onCancel_(initialRgb_);
        } else if (wp == VK_RETURN) {
            committed_ = true;
            uint32_t rgb = CurrentRgb();
            Hide();
            if (onCommit_) onCommit_(rgb);
        }
        return 0;

    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && IsVisible()) {
            Hide();
            if (!committed_ && onCancel_) onCancel_(initialRgb_);
        }
        return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

} // namespace turbox
