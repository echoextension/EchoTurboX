// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <string>

#include "../core/settings.h"

namespace turbox {

// Pure native Direct2D bottom-center pill Toast for AC/DC power switches (2400ms auto-hide).
class PowerToast {
public:
    PowerToast();
    ~PowerToast();

    bool Create(HINSTANCE hInst);
    void Show(bool onAcPower, const std::wstring& message, ThemePref themePref, SkinId skinId = SkinId::Winter, UiStyle uiStyle = UiStyle::Mica, bool english = false);
    void Hide();

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp);

    bool EnsureDeviceResources();
    void DiscardDeviceResources();
    void Render();

    HINSTANCE    hInst_     = nullptr;
    HWND         hwnd_      = nullptr;
    UINT         dpi_       = 96;
    bool         darkMode_  = false;
    bool         english_   = false;
    SkinId       skinId_    = SkinId::Winter;
    UiStyle      uiStyle_   = UiStyle::Mica;
    bool         onAcPower_ = true;
    float        widthDip_  = 240.0f;
    std::wstring message_;

    Microsoft::WRL::ComPtr<ID2D1Factory>          d2dFactory_;
    Microsoft::WRL::ComPtr<IDWriteFactory>        dwriteFactory_;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> rt_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat>     tfText_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat>     tfTextEn_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat>     tfIcon_;
};

} // namespace turbox
