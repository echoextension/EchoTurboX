// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <cstdint>

namespace turbox {

class TrayIconRenderer {
public:
    TrayIconRenderer();
    ~TrayIconRenderer();

    bool Initialize();
    // Renders crisp high-DPI transparent HICON showing integer temperature (or "--" if invalid).
    // Caller owns the returned HICON and must call DestroyIcon.
    HICON RenderTempIcon(int tempC, bool valid, int iconPx, bool lightTaskbar,
                         bool colorByTemp, bool autoColor, uint32_t customColorRgb);

    // Loads crisp high-DPI EchoTurboX application icon (resource ID 101) scaled cleanly to iconPx.
    // Caller owns the returned HICON and must call DestroyIcon.
    HICON RenderAppIcon(HINSTANCE hInst, int iconPx);

private:
    Microsoft::WRL::ComPtr<ID2D1Factory>       d2dFactory_;
    Microsoft::WRL::ComPtr<IDWriteFactory>     dwriteFactory_;
    Microsoft::WRL::ComPtr<IWICImagingFactory> wicFactory_;
};

} // namespace turbox
