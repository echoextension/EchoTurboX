// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#include "tray_icon.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace turbox {

using Microsoft::WRL::ComPtr;

TrayIconRenderer::TrayIconRenderer() = default;
TrayIconRenderer::~TrayIconRenderer() = default;

bool TrayIconRenderer::Initialize() {
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf()))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf())))) return false;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(wicFactory_.GetAddressOf())))) return false;
    return true;
}

HICON TrayIconRenderer::RenderTempIcon(int tempC, bool valid, int iconPx, bool lightTaskbar,
                                       bool colorByTemp, bool autoColor, uint32_t customColorRgb) {
    if (!d2dFactory_ || !dwriteFactory_ || !wicFactory_) return nullptr;

    iconPx = std::clamp(iconPx, 16, 64);

    std::wstring text = valid ? std::to_wstring(std::clamp(tempC, 0, 199)) : L"--";

    // Follow taskbar light/dark contrast when trayColorAuto is enabled, otherwise use custom RGB
    uint32_t baseRgb = autoColor ? (lightTaskbar ? 0x00141923u : 0x00F4F7FBu) : (customColorRgb & 0x00FFFFFFu);
    D2D1_COLOR_F color = D2D1::ColorF(baseRgb, 1.0f);
    if (colorByTemp && valid) {
        if (tempC >= 80) {
            color = lightTaskbar ? D2D1::ColorF(0xD92D20, 1.0f) : D2D1::ColorF(0xFF5A5F, 1.0f);
        } else if (tempC >= 65) {
            color = lightTaskbar ? D2D1::ColorF(0xC46D00, 1.0f) : D2D1::ColorF(0xFFC53D, 1.0f);
        }
    }

    ComPtr<IWICBitmap> wicBmp;
    if (FAILED(wicFactory_->CreateBitmap(static_cast<UINT>(iconPx), static_cast<UINT>(iconPx),
                                         GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, wicBmp.GetAddressOf()))) {
        return nullptr;
    }

    D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f, 96.0f
    );
    ComPtr<ID2D1RenderTarget> rt;
    if (FAILED(d2dFactory_->CreateWicBitmapRenderTarget(wicBmp.Get(), rtProps, rt.GetAddressOf()))) return nullptr;

    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

    const wchar_t* fontName = L"Bahnschrift";
    float fontSize = (text.size() >= 3) ? (iconPx * 0.64f) : (iconPx * 0.84f);
    DWRITE_FONT_STRETCH stretch = (text.size() >= 3) ? DWRITE_FONT_STRETCH_CONDENSED : DWRITE_FONT_STRETCH_SEMI_CONDENSED;

    ComPtr<IDWriteTextLayout> layout;
    auto buildLayout = [&](float sz) -> bool {
        ComPtr<IDWriteTextFormat> f2;
        if (FAILED(dwriteFactory_->CreateTextFormat(fontName, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                                    DWRITE_FONT_STYLE_NORMAL, stretch, sz, L"en-US", f2.GetAddressOf()))) {
            if (FAILED(dwriteFactory_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_BOLD,
                                                        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, sz * 0.92f, L"en-US", f2.GetAddressOf()))) {
                return false;
            }
        }
        f2->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        f2->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        f2->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        return SUCCEEDED(dwriteFactory_->CreateTextLayout(
            text.c_str(), static_cast<UINT32>(text.size()),
            f2.Get(), static_cast<float>(iconPx), static_cast<float>(iconPx),
            layout.ReleaseAndGetAddressOf()));
    };

    if (!buildLayout(fontSize)) return nullptr;
    DWRITE_TEXT_METRICS tm{};
    if (SUCCEEDED(layout->GetMetrics(&tm)) && tm.widthIncludingTrailingWhitespace > iconPx - 1.0f) {
        float scale = (iconPx - 1.0f) / tm.widthIncludingTrailingWhitespace;
        buildLayout(std::max(9.0f, fontSize * scale));
    }

    DWRITE_OVERHANG_METRICS ov{};
    float drawY = 0.0f;
    if (SUCCEEDED(layout->GetOverhangMetrics(&ov))) {
        float inkTop = -ov.top;
        float inkBottom = static_cast<float>(iconPx) + ov.bottom;
        drawY = std::round((static_cast<float>(iconPx) * 0.5f) - (inkTop + inkBottom) * 0.5f);
    } else if (SUCCEEDED(layout->GetMetrics(&tm))) {
        drawY = std::round((static_cast<float>(iconPx) - tm.height) * 0.5f);
    }

    ComPtr<ID2D1SolidColorBrush> brush;
    if (FAILED(rt->CreateSolidColorBrush(color, brush.GetAddressOf()))) return nullptr;

    rt->BeginDraw();
    rt->Clear(D2D1::ColorF(0, 0.0f));
    rt->DrawTextLayout(D2D1::Point2F(0.0f, drawY), layout.Get(), brush.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE);
    if (FAILED(rt->EndDraw())) return nullptr;

    BITMAPV5HEADER bi{};
    bi.bV5Size        = sizeof(BITMAPV5HEADER);
    bi.bV5Width       = iconPx;
    bi.bV5Height      = -iconPx;
    bi.bV5Planes      = 1;
    bi.bV5BitCount    = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask     = 0x00FF0000;
    bi.bV5GreenMask   = 0x0000FF00;
    bi.bV5BlueMask    = 0x000000FF;
    bi.bV5AlphaMask   = 0xFF000000;

    void* dibBits = nullptr;
    HDC screenDc = GetDC(nullptr);
    HBITMAP hColor = CreateDIBSection(screenDc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &dibBits, nullptr, 0);
    ReleaseDC(nullptr, screenDc);
    if (!hColor || !dibBits) {
        if (hColor) DeleteObject(hColor);
        return nullptr;
    }

    UINT stride = static_cast<UINT>(iconPx) * 4;
    if (FAILED(wicBmp->CopyPixels(nullptr, stride, stride * static_cast<UINT>(iconPx), static_cast<BYTE*>(dibBits)))) {
        DeleteObject(hColor);
        return nullptr;
    }

    HBITMAP hMask = CreateBitmap(iconPx, iconPx, 1, 1, nullptr);
    if (!hMask) {
        DeleteObject(hColor);
        return nullptr;
    }

    ICONINFO ii{};
    ii.fIcon    = TRUE;
    ii.hbmMask  = hMask;
    ii.hbmColor = hColor;
    HICON hIcon = CreateIconIndirect(&ii);

    DeleteObject(hMask);
    DeleteObject(hColor);
    return hIcon;
}

HICON TrayIconRenderer::RenderAppIcon(HINSTANCE hInst, int iconPx) {
    iconPx = std::clamp(iconPx, 16, 64);

    // Load 256px (fallback 128px) source, trim transparent outer margin via IWICBitmapClipper,
    // and downsample full-bleed into iconPx x iconPx so the superellipse fills 100% of the Win11 16 DIP tray slot.
    if (wicFactory_) {
        HICON srcIcon = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(101), IMAGE_ICON,
                                                      256, 256, LR_DEFAULTCOLOR));
        if (!srcIcon) {
            srcIcon = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(101), IMAGE_ICON,
                                                    128, 128, LR_DEFAULTCOLOR));
        }
        if (srcIcon) {
            ComPtr<IWICBitmap> srcBmp;
            ComPtr<IWICFormatConverter> srcConv;
            HICON scaledIcon = nullptr;
            if (SUCCEEDED(wicFactory_->CreateBitmapFromHICON(srcIcon, srcBmp.GetAddressOf())) &&
                SUCCEEDED(wicFactory_->CreateFormatConverter(srcConv.GetAddressOf())) &&
                SUCCEEDED(srcConv->Initialize(srcBmp.Get(), GUID_WICPixelFormat32bppBGRA,
                                              WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
                UINT sw = 0, sh = 0;
                if (SUCCEEDED(srcConv->GetSize(&sw, &sh)) && sw >= 16 && sh >= 16) {
                    const UINT srcStride = sw * 4;
                    std::vector<uint8_t> px(static_cast<size_t>(srcStride) * sh, 0);
                    WICRect clipRect{ 0, 0, static_cast<INT>(sw), static_cast<INT>(sh) };

                    if (SUCCEEDED(srcConv->CopyPixels(nullptr, srcStride, static_cast<UINT>(px.size()), px.data()))) {
                        UINT minX = sw, minY = sh, maxX = 0, maxY = 0;
                        for (UINT y = 0; y < sh; ++y) {
                            const uint8_t* row = px.data() + static_cast<size_t>(y) * srcStride;
                            for (UINT x = 0; x < sw; ++x) {
                                if (row[x * 4 + 3] > 24) {
                                    if (x < minX) minX = x;
                                    if (y < minY) minY = y;
                                    if (x > maxX) maxX = x;
                                    if (y > maxY) maxY = y;
                                }
                            }
                        }
                        if (maxX > minX && maxY > minY) {
                            const UINT bw = maxX - minX + 1;
                            const UINT bh = maxY - minY + 1;
                            const UINT side = std::max(bw, bh);
                            const INT cx = static_cast<INT>(minX + maxX + 1) / 2;
                            const INT cy = static_cast<INT>(minY + maxY + 1) / 2;
                            INT rx = std::clamp(cx - static_cast<INT>(side / 2), 0, static_cast<INT>(sw - side));
                            INT ry = std::clamp(cy - static_cast<INT>(side / 2), 0, static_cast<INT>(sh - side));
                            clipRect = { rx, ry, static_cast<INT>(side), static_cast<INT>(side) };
                        }
                    }

                    ComPtr<IWICBitmapClipper> clipper;
                    ComPtr<IWICBitmapScaler> scaler;
                    ComPtr<IWICFormatConverter> outConv;
                    if (SUCCEEDED(wicFactory_->CreateBitmapClipper(clipper.GetAddressOf())) &&
                        SUCCEEDED(clipper->Initialize(srcConv.Get(), &clipRect)) &&
                        SUCCEEDED(wicFactory_->CreateBitmapScaler(scaler.GetAddressOf())) &&
                        SUCCEEDED(scaler->Initialize(clipper.Get(), static_cast<UINT>(iconPx), static_cast<UINT>(iconPx),
                                                     WICBitmapInterpolationModeHighQualityCubic)) &&
                        SUCCEEDED(wicFactory_->CreateFormatConverter(outConv.GetAddressOf())) &&
                        SUCCEEDED(outConv->Initialize(scaler.Get(), GUID_WICPixelFormat32bppBGRA,
                                                      WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
                        BITMAPV5HEADER bi{};
                        bi.bV5Size        = sizeof(BITMAPV5HEADER);
                        bi.bV5Width       = iconPx;
                        bi.bV5Height      = -iconPx;
                        bi.bV5Planes      = 1;
                        bi.bV5BitCount    = 32;
                        bi.bV5Compression = BI_BITFIELDS;
                        bi.bV5RedMask     = 0x00FF0000;
                        bi.bV5GreenMask   = 0x0000FF00;
                        bi.bV5BlueMask    = 0x000000FF;
                        bi.bV5AlphaMask   = 0xFF000000;

                        void* dibBits = nullptr;
                        HDC screenDc = GetDC(nullptr);
                        HBITMAP hColor = CreateDIBSection(screenDc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &dibBits, nullptr, 0);
                        ReleaseDC(nullptr, screenDc);
                        if (hColor && dibBits) {
                            UINT stride = static_cast<UINT>(iconPx) * 4;
                            if (SUCCEEDED(outConv->CopyPixels(nullptr, stride, stride * static_cast<UINT>(iconPx),
                                                              static_cast<BYTE*>(dibBits)))) {
                                HBITMAP hMask = CreateBitmap(iconPx, iconPx, 1, 1, nullptr);
                                if (hMask) {
                                    ICONINFO ii{};
                                    ii.fIcon    = TRUE;
                                    ii.hbmMask  = hMask;
                                    ii.hbmColor = hColor;
                                    scaledIcon  = CreateIconIndirect(&ii);
                                    DeleteObject(hMask);
                                }
                            }
                            DeleteObject(hColor);
                        } else if (hColor) {
                            DeleteObject(hColor);
                        }
                    }
                }
            }
            DestroyIcon(srcIcon);
            if (scaledIcon) return scaledIcon;
        }
    }

    return static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(101), IMAGE_ICON, iconPx, iconPx, LR_DEFAULTCOLOR));
}

} // namespace turbox
