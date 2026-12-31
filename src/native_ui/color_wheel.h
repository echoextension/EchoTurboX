// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <cstdint>
#include <functional>

#include "../core/settings.h"

namespace turbox {

class ColorWheelDialog {
public:
    ColorWheelDialog();
    ~ColorWheelDialog();

    bool Create(HINSTANCE hInst,
                std::function<void(uint32_t)> onLivePreview,
                std::function<void(uint32_t)> onCommit,
                std::function<void(uint32_t)> onCancel);

    void Show(const RECT* anchorRect, uint32_t initialRgb, int currentTempC, ThemePref themePref,
              bool dockRightOfAnchor = false, SkinId skinId = SkinId::Winter, UiStyle uiStyle = UiStyle::Mica,
              bool english = false);
    void SetLanguage(bool english);
    void Hide();
    bool IsVisible() const;

private:
    enum class DragMode { None, Wheel, ValueBar };
    enum class HitId { None, BtnOk, BtnCancel, Preset0, Preset1, Preset2, Preset3, Preset4, Preset5 };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp);

    bool EnsureDeviceResources();
    void DiscardDeviceResources();
    void BuildWheelBitmap();
    void Render();

    void UpdateFromWheel(float x, float y);
    void UpdateFromValueBar(float x);
    uint32_t CurrentRgb() const;
    HitId HitTest(float x, float y) const;

    HWND      hwnd_     = nullptr;
    HINSTANCE hInst_    = nullptr;
    UINT      dpi_      = 96;
    bool      darkMode_ = false;
    bool      english_  = false;
    SkinId    skinId_   = SkinId::Winter;
    UiStyle   uiStyle_  = UiStyle::Mica;

    std::function<void(uint32_t)> onLivePreview_;
    std::function<void(uint32_t)> onCommit_;
    std::function<void(uint32_t)> onCancel_;

    uint32_t initialRgb_   = 0x000067C0;
    int      previewTempC_ = 42;
    float    hue_          = 208.0f;
    float    sat_          = 1.0f;
    float    val_          = 0.75f;
    bool     committed_    = false;

    DragMode dragMode_ = DragMode::None;
    HitId    hoverId_  = HitId::None;

    float       wheelCx_ = 140.0f;
    float       wheelCy_ = 138.0f;
    float       wheelR_  = 86.0f;
    D2D1_RECT_F rcValBar_{};
    D2D1_RECT_F rcPresets_[6]{};
    D2D1_RECT_F rcBtnOk_{};
    D2D1_RECT_F rcBtnCancel_{};

    Microsoft::WRL::ComPtr<ID2D1Factory>          d2dFactory_;
    Microsoft::WRL::ComPtr<IDWriteFactory>        dwriteFactory_;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> rt_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap>           wheelBmp_;
    float                                         wheelBmpVal_ = -1.0f;

    Microsoft::WRL::ComPtr<IDWriteTextFormat> tfTitle_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> tfSmall_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> tfBtn_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> tfTitleEn_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> tfSmallEn_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> tfBtnEn_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> tfPreview_;
};

} // namespace turbox
