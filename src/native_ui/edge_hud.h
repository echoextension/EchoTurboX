// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include "../core/settings.h"

namespace turbox {

enum class EdgeHudKind {
    Brightness,
    Volume
};

// Contract Q3: Pure native Direct2D 0ms layered vertical glass HUD anchored 22px from screen left/right edge
// in unified Winter Silver Ceramic x Black-Gold palette (never shifts with performance mode).
class EdgeHud {
public:
    EdgeHud();
    ~EdgeHud();

    bool Create(HINSTANCE hInst);
    void ShowValue(EdgeHudKind kind, int percent, ThemePref themePref, SkinId skinId = SkinId::Winter, UiStyle uiStyle = UiStyle::Mica);
    void Hide();

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp);

    bool EnsureDeviceResources();
    void DiscardDeviceResources();
    void PositionWindow(EdgeHudKind kind);
    void Render();

    HINSTANCE   hInst_    = nullptr;
    HWND        hwnd_     = nullptr;
    UINT        dpi_      = 96;
    bool        darkMode_ = false;
    SkinId      skinId_   = SkinId::Winter;
    UiStyle     uiStyle_  = UiStyle::Mica;
    EdgeHudKind kind_     = EdgeHudKind::Brightness;
    int         percent_  = 50;

    Microsoft::WRL::ComPtr<ID2D1Factory>          d2dFactory_;
    Microsoft::WRL::ComPtr<IDWriteFactory>        dwriteFactory_;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> rt_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat>     tfNum_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat>     tfIcon_;
};

} // namespace turbox
