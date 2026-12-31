// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include "../camera/camera_monitor.h"
#include "../core/settings.h"

namespace turbox {

// Pure native C++ Direct2D + UpdateLayeredWindow edge-lighting overlay for HONOR MagicBook Art 14
// magnetic camera (1:1 faithful to V13 Scheme 1 + Off-Screen B1 Tide Glow & Left-to-Top Relay).
class CameraOverlay {
public:
    CameraOverlay();
    ~CameraOverlay();

    bool Create(HINSTANCE hInst);
    void Destroy();

    // Trigger edge animation for one of the 5 states (isPreview shortens Ejected top-guide hold)
    void Trigger(CameraEvent ev, ThemePref themePref, bool isPreview = false, bool english = false);
    void SetLanguage(bool english) { english_ = english; }
    void HideAll();

private:
    enum class LeftTone { Ejected, Stored };
    enum class TopMode  { Ejected, Front, Rear, Detached };

    struct AnimChannel {
        bool      active       = false;
        bool      hiding       = false;
        ULONGLONG startTick    = 0;
        ULONGLONG hideStart    = 0;
        ULONGLONG autoHideAt   = 0; // 0 = no auto-hide yet
        float     progress     = 0.0f; // 0..1 slide/alpha visibility
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    void OnAnimTick();
    void EnsureTickRunning();
    void StopTickIfIdle();

    void PositionWindows();
    void RenderLeft(ULONGLONG now);
    void RenderTop(ULONGLONG now);
    void BlitWicToLayeredWindow(HWND hwnd, IWICBitmap* bmp, int pxW, int pxH, int winX, int winY);

    void DrawTopIconEjected(ID2D1RenderTarget* rt, float cx, float cy, float phaseSec);
    void DrawTopIconFront(ID2D1RenderTarget* rt, float cx, float cy, float phaseSec);
    void DrawTopIconRear(ID2D1RenderTarget* rt, float cx, float cy, float phaseSec);
    void DrawTopIconDetached(ID2D1RenderTarget* rt, float cx, float cy, float phaseSec);

    HINSTANCE hInst_     = nullptr;
    HWND      hwndLeft_  = nullptr;
    HWND      hwndTop_   = nullptr;
    UINT      dpi_       = 96;
    bool      darkMode_  = false;
    bool      english_   = false;
    bool      ticking_   = false;

    int       leftWinX_ = 0, leftWinY_ = 0, leftPxW_ = 0, leftPxH_ = 0;
    int       topWinX_  = 0, topWinY_  = 0, topPxW_  = 0, topPxH_  = 0;

    LeftTone    leftTone_ = LeftTone::Ejected;
    TopMode     topMode_  = TopMode::Ejected;
    AnimChannel leftAnim_;
    AnimChannel topAnim_;

    // Relay timer for Ejected: Left slot (1000ms) -> 120ms gap -> Top magnetic alignment guide
    bool        relayPending_   = false;
    bool        relayIsPreview_ = false;
    ULONGLONG   relayFireTick_  = 0;

    Microsoft::WRL::ComPtr<ID2D1Factory>       d2dFactory_;
    Microsoft::WRL::ComPtr<IDWriteFactory>     dwriteFactory_;
    Microsoft::WRL::ComPtr<IWICImagingFactory> wicFactory_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat>  tfLeftVert_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat>  tfLeftVertEn_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat>  tfTopLabel_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat>  tfTopLabelEn_;
    Microsoft::WRL::ComPtr<IWICBitmap>         wicLeft_;
    Microsoft::WRL::ComPtr<IWICBitmap>         wicTop_;
};

} // namespace turbox
