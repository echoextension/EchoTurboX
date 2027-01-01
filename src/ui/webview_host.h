// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#pragma once
#include <windows.h>
#include <wrl/client.h>
#include <functional>
#include <string>

#include <WebView2.h>
#include "../core/settings.h"

namespace turbox {

class WebViewUiHost {
public:
    using MessageCallback = std::function<void(const std::wstring& jsonMsg)>;

    WebViewUiHost();
    ~WebViewUiHost();

    bool Initialize(HINSTANCE hInst, HWND ownerHostHwnd, MessageCallback onMessage);
    void Shutdown();

    // Main Window (fixed 1040x720 DIP, no Maximize; Minimize -> taskbar, Close -> hide to tray)
    void ShowMainWindow(ThemePref themePref, SkinId skinId = SkinId::Winter, UiStyle uiStyle = UiStyle::Mica, const wchar_t* initialPage = nullptr);
    void MinimizeMainWindow();
    void HideMainWindowToTray();
    bool IsMainWindowVisible() const;
    bool IsMainWindowForeground() const;
    bool GetMainWindowRect(RECT& outRect) const;

    // Compact Tray Quick Flyout (topmost tool window anchored above tray icon)
    void PrepareFlyout(const std::wstring& stateJson, ThemePref themePref, SkinId skinId = SkinId::Winter, UiStyle uiStyle = UiStyle::Mica);
    void ShowFlyoutNearTray(const RECT* trayRect, ThemePref themePref, SkinId skinId = SkinId::Winter, UiStyle uiStyle = UiStyle::Mica, bool activate = false);
    void SetFlyoutWarmExpanded(bool expanded);
    void HideFlyout();
    bool IsFlyoutVisible() const;
    bool IsFlyoutPendingShow() const;
    bool GetFlyoutRect(RECT& outRect) const;

    // Push live JSON state snapshot to any currently visible (or ready) surface
    void BroadcastStateJson(const std::wstring& json);
    void PostMainWindowJson(const std::wstring& json);
    void UpdateAppearance(ThemePref themePref, SkinId skinId, UiStyle uiStyle = UiStyle::Mica);

    static bool ProbeWebView2Runtime(std::wstring& outVersion);
    static bool ProbeUiAssets(std::wstring& outInfo);

private:
    enum class SurfaceKind { Main, Flyout };

    struct Surface {
        HWND                                     hwnd            = nullptr;
        UINT                                     dpi             = 96;
        bool                                     darkMode        = false;
        bool                                     creating        = false;
        bool                                     ready           = false;
        bool                                     wantShow        = false;
        bool                                     hasStatePushed  = false;
        bool                                     pendingShow     = false;
        bool                                     pendingActivate = false;
        RECT                                     pendingRect{};
        RECT                                     lastBounds{};
        uint32_t                                 lastBgRgb       = 0xFFFFFFFFu;
        bool                                     isFlyout        = false;
        std::wstring                             fileName;
        std::wstring                             pendingNavPage;
        Microsoft::WRL::ComPtr<ICoreWebView2Controller> controller;
        Microsoft::WRL::ComPtr<ICoreWebView2>           webview;
    };

    static LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK FlyoutWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandleSurfaceMsg(SurfaceKind kind, HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    bool CreateNativeWindows();
    void EnsureEnvironment();
    void EnsureSurfaceWebView(SurfaceKind kind);
    void AttachController(SurfaceKind kind, ICoreWebView2Controller* ctrl);
    void ApplyBackgroundAndBounds(Surface& s);
    void RevealPendingFlyout();
    float FlyoutHeightDip() const;
    bool CheckUiAssetsOrAlert(bool showAlert);
    static std::wstring ResolveUiFolder();
    static std::wstring GetUserDataFolder();

    HINSTANCE        hInst_              = nullptr;
    HWND             ownerHwnd_          = nullptr;
    MessageCallback  onMessage_;
    ThemePref        themePref_          = ThemePref::System;
    SkinId           skinId_             = SkinId::Winter;
    UiStyle          uiStyle_            = UiStyle::Mica;
    bool             flyoutWarmExpanded_ = false;
    bool             missingUiAlerted_   = false;
    std::wstring     uiFolder_;
    std::wstring     lastStateJson_;

    bool                                             envCreating_ = false;
    Microsoft::WRL::ComPtr<ICoreWebView2Environment> env_;
    Surface                                          main_;
    Surface                                          flyout_;
};

} // namespace turbox
