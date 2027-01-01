// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#include "webview_host.h"
#include "../core/skin_palette.h"
#include <dwmapi.h>
#include <shellscalingapi.h>
#include <shlobj.h>
#include <algorithm>
#include <atomic>
#include <cmath>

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

constexpr wchar_t kMainWndClass[]   = L"TurboX_Main_Wnd";
constexpr wchar_t kFlyoutWndClass[] = L"TurboX_Flyout_Wnd";
constexpr wchar_t kVirtualHost[]    = L"echoturbox.local";
constexpr float   kMainWidthDip             = 1040.0f;
constexpr float   kMainHeightDip            = 720.0f;
constexpr float   kFlyoutWidthDip           = 388.0f;
constexpr float   kFlyoutHeightCollapsedDip = 256.0f;
constexpr float   kFlyoutHeightExpandedDip  = 338.0f;
constexpr UINT    kMsgBeginDrag             = WM_APP + 91;

bool FileExistsW(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

COREWEBVIEW2_COLOR RgbToWv2Color(uint32_t rgb) {
    return COREWEBVIEW2_COLOR{
        255,
        static_cast<BYTE>((rgb >> 16) & 0xFFu),
        static_cast<BYTE>((rgb >> 8) & 0xFFu),
        static_cast<BYTE>(rgb & 0xFFu)
    };
}

// Minimal zero-dependency COM callback adapter for WebView2 async APIs
template <typename Iface, typename InvokeFn>
class Wv2CallbackBase : public Iface {
public:
    explicit Wv2CallbackBase(InvokeFn fn) : fn_(std::move(fn)) {}
    virtual ~Wv2CallbackBase() = default;

    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(Iface)) {
            *ppv = static_cast<Iface*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

protected:
    InvokeFn          fn_;
    std::atomic<ULONG> ref_{ 1 };
};

template <typename Fn>
class EnvCompletedHandler final : public Wv2CallbackBase<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler, Fn> {
public:
    using Base = Wv2CallbackBase<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler, Fn>;
    explicit EnvCompletedHandler(Fn fn) : Base(std::move(fn)) {}
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT hr, ICoreWebView2Environment* env) override {
        return this->fn_(hr, env);
    }
};
template <typename Fn>
EnvCompletedHandler<Fn>* MakeEnvHandler(Fn fn) { return new EnvCompletedHandler<Fn>(std::move(fn)); }

template <typename Fn>
class CtrlCompletedHandler final : public Wv2CallbackBase<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler, Fn> {
public:
    using Base = Wv2CallbackBase<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler, Fn>;
    explicit CtrlCompletedHandler(Fn fn) : Base(std::move(fn)) {}
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT hr, ICoreWebView2Controller* ctrl) override {
        return this->fn_(hr, ctrl);
    }
};
template <typename Fn>
CtrlCompletedHandler<Fn>* MakeCtrlHandler(Fn fn) { return new CtrlCompletedHandler<Fn>(std::move(fn)); }

template <typename Fn>
class MsgReceivedHandler final : public Wv2CallbackBase<ICoreWebView2WebMessageReceivedEventHandler, Fn> {
public:
    using Base = Wv2CallbackBase<ICoreWebView2WebMessageReceivedEventHandler, Fn>;
    explicit MsgReceivedHandler(Fn fn) : Base(std::move(fn)) {}
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender, ICoreWebView2WebMessageReceivedEventArgs* args) override {
        return this->fn_(sender, args);
    }
};
template <typename Fn>
MsgReceivedHandler<Fn>* MakeMsgHandler(Fn fn) { return new MsgReceivedHandler<Fn>(std::move(fn)); }

} // namespace

WebViewUiHost::WebViewUiHost() = default;

WebViewUiHost::~WebViewUiHost() {
    Shutdown();
}

bool WebViewUiHost::ProbeWebView2Runtime(std::wstring& outVersion) {
    LPWSTR ver = nullptr;
    HRESULT hr = GetAvailableCoreWebView2BrowserVersionString(nullptr, &ver);
    if (SUCCEEDED(hr) && ver) {
        outVersion = ver;
        CoTaskMemFree(ver);
        return true;
    }
    outVersion = L"Unavailable";
    return false;
}

std::wstring WebViewUiHost::GetUserDataFolder() {
    PWSTR localApp = nullptr;
    std::wstring path;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &localApp)) && localApp) {
        path = std::wstring(localApp) + L"\\EchoTurboX\\WebView2";
        CoTaskMemFree(localApp);
    } else {
        wchar_t tmp[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tmp);
        path = std::wstring(tmp) + L"EchoTurboX_WV2";
    }
    return path;
}

std::wstring WebViewUiHost::ResolveUiFolder() {
    std::wstring exe = GetExePath();
    auto slash = exe.find_last_of(L"\\/");
    std::wstring exeDir = (slash != std::wstring::npos) ? exe.substr(0, slash) : L".";

    std::wstring primary = exeDir + L"\\ui";
    if (FileExistsW(primary + L"\\main.html") && FileExistsW(primary + L"\\flyout.html")) {
        return primary;
    }

    auto parentSlash = exeDir.find_last_of(L"\\/");
    if (parentSlash != std::wstring::npos) {
        std::wstring parentUi = exeDir.substr(0, parentSlash) + L"\\ui";
        if (FileExistsW(parentUi + L"\\main.html") && FileExistsW(parentUi + L"\\flyout.html")) {
            return parentUi;
        }
    }
    return primary;
}

bool WebViewUiHost::ProbeUiAssets(std::wstring& outInfo) {
    std::wstring dir = ResolveUiFolder();
    bool hasMain   = FileExistsW(dir + L"\\main.html");
    bool hasFlyout = FileExistsW(dir + L"\\flyout.html");
    outInfo = dir + L" (main=" + (hasMain ? L"1" : L"0") + L", flyout=" + (hasFlyout ? L"1" : L"0") + L")";
    return hasMain && hasFlyout;
}

bool WebViewUiHost::CheckUiAssetsOrAlert(bool showAlert) {
    std::wstring dir = uiFolder_.empty() ? ResolveUiFolder() : uiFolder_;
    bool hasMain   = FileExistsW(dir + L"\\main.html");
    bool hasFlyout = FileExistsW(dir + L"\\flyout.html");
    if (hasMain && hasFlyout) return true;

    if (showAlert && !missingUiAlerted_) {
        missingUiAlerted_ = true;
        const bool en = PRIMARYLANGID(GetUserDefaultUILanguage()) != LANG_CHINESE;
        std::wstring msg = en
            ? (L"External UI resource folder not found (ui\\main.html / ui\\flyout.html).\n\n"
               L"Please keep the ui\\ folder next to EchoTurboX.exe, or run python scripts\\generate_ui.py to regenerate it.\n\n"
               L"Checked path:\n" + dir)
            : (L"未找到外置界面资源目录（ui\\main.html / ui\\flyout.html）。\n\n"
               L"请确保同级 ui\\ 文件夹与 EchoTurboX.exe 放在一起，或运行 python scripts\\generate_ui.py 重新生成。\n\n"
               L"当前查找路径：\n" + dir);
        MessageBoxW(ownerHwnd_, msg.c_str(),
                    en ? L"EchoTurboX - Missing UI Resources" : L"EchoTurboX - 缺少界面资源",
                    MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
    }
    return false;
}

bool WebViewUiHost::Initialize(HINSTANCE hInst, HWND ownerHostHwnd, MessageCallback onMessage) {
    hInst_     = hInst;
    ownerHwnd_ = ownerHostHwnd;
    onMessage_ = std::move(onMessage);
    uiFolder_  = ResolveUiFolder();

    main_.isFlyout   = false;
    main_.fileName   = L"main.html";
    flyout_.isFlyout = true;
    flyout_.fileName = L"flyout.html";

    if (!CreateNativeWindows()) return false;
    // Start warming WebView2 environment + flyout silently at boot only if external ui\ assets exist
    if (CheckUiAssetsOrAlert(false)) {
        EnsureEnvironment();
    }
    return true;
}

void WebViewUiHost::Shutdown() {
    if (main_.controller)   { main_.controller->Close(); main_.controller.Reset(); }
    if (flyout_.controller) { flyout_.controller->Close(); flyout_.controller.Reset(); }
    main_.webview.Reset();
    flyout_.webview.Reset();
    env_.Reset();

    if (main_.hwnd)   { DestroyWindow(main_.hwnd); main_.hwnd = nullptr; }
    if (flyout_.hwnd) { DestroyWindow(flyout_.hwnd); flyout_.hwnd = nullptr; }
}

bool WebViewUiHost::CreateNativeWindows() {
    HICON appIcon = LoadIconW(hInst_, MAKEINTRESOURCEW(101));

    WNDCLASSEXW wcMain{};
    wcMain.cbSize        = sizeof(wcMain);
    wcMain.style         = CS_HREDRAW | CS_VREDRAW;
    wcMain.lpfnWndProc   = MainWndProc;
    wcMain.hInstance     = hInst_;
    wcMain.hIcon         = appIcon;
    wcMain.hIconSm       = appIcon;
    wcMain.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wcMain.lpszClassName = kMainWndClass;
    RegisterClassExW(&wcMain);

    // Fixed-size borderless flagship window using official Win11 DWM custom-frame pattern
    // (WS_THICKFRAME | WS_CAPTION + WM_NCCALCSIZE=0 + DwmExtendFrameIntoClientArea gives native
    //  single-layer Fluent elevation shadow & crisp DWMWA_BORDER_COLOR without any double-ghost shadow;
    //  WM_NCHITTEST locks HTCLIENT so window stays non-resizable and without Maximize per Contract Q2).
    main_.hwnd = CreateWindowExW(
        WS_EX_APPWINDOW,
        kMainWndClass,
        L"EchoTurboX",
        WS_POPUP | WS_THICKFRAME | WS_CAPTION | WS_MINIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN,
        100, 100, static_cast<int>(kMainWidthDip), static_cast<int>(kMainHeightDip),
        nullptr, nullptr, hInst_, this
    );
    if (!main_.hwnd) return false;

    DWORD corner = DWMWCP_ROUND;
    DwmSetWindowAttribute(main_.hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    MARGINS frameExt = { 0, 0, 1, 0 };
    DwmExtendFrameIntoClientArea(main_.hwnd, &frameExt);

    WNDCLASSEXW wcFly{};
    wcFly.cbSize        = sizeof(wcFly);
    wcFly.style         = CS_HREDRAW | CS_VREDRAW;
    wcFly.lpfnWndProc   = FlyoutWndProc;
    wcFly.hInstance     = hInst_;
    wcFly.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wcFly.lpszClassName = kFlyoutWndClass;
    RegisterClassExW(&wcFly);

    HMONITOR primMon = MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    UINT pdx = 96, pdy = 96;
    if (SUCCEEDED(GetDpiForMonitor(primMon, MDT_EFFECTIVE_DPI, &pdx, &pdy)) && pdx > 0) {
        flyout_.dpi = pdx;
    }
    float fsc = flyout_.dpi / 96.0f;
    int fw = static_cast<int>(std::round(kFlyoutWidthDip * fsc));
    int fh = static_cast<int>(std::round(FlyoutHeightDip() * fsc));

    flyout_.hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        kFlyoutWndClass,
        L"EchoTurboX",
        WS_POPUP | WS_CLIPCHILDREN,
        0, 0, fw, fh,
        nullptr, nullptr, hInst_, this
    );
    if (!flyout_.hwnd) return false;
    DwmSetWindowAttribute(flyout_.hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    DwmExtendFrameIntoClientArea(flyout_.hwnd, &frameExt);
    return true;
}

void WebViewUiHost::EnsureEnvironment() {
    if (env_ || envCreating_) return;
    envCreating_ = true;

    std::wstring udf = GetUserDataFolder();
    auto* handler = MakeEnvHandler([this](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
        envCreating_ = false;
        if (SUCCEEDED(hr) && env) {
            env_ = env;
            if (main_.wantShow && !main_.controller && !main_.creating) EnsureSurfaceWebView(SurfaceKind::Main);
            // Always pre-warm the compact tray flyout silently so first hover is instant with zero white plate
            if (!flyout_.controller && !flyout_.creating)               EnsureSurfaceWebView(SurfaceKind::Flyout);
        }
        return S_OK;
    });

    HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(nullptr, udf.c_str(), nullptr, handler);
    handler->Release();
    if (FAILED(hr)) {
        envCreating_ = false;
    }
}

void WebViewUiHost::EnsureSurfaceWebView(SurfaceKind kind) {
    Surface& s = (kind == SurfaceKind::Main) ? main_ : flyout_;
    if (s.controller || s.creating || !s.hwnd) return;
    if (!env_) {
        EnsureEnvironment();
        return;
    }

    s.creating = true;
    auto* handler = MakeCtrlHandler([this, kind](HRESULT hr, ICoreWebView2Controller* ctrl) -> HRESULT {
        Surface& surf = (kind == SurfaceKind::Main) ? main_ : flyout_;
        surf.creating = false;
        if (SUCCEEDED(hr) && ctrl) {
            AttachController(kind, ctrl);
        }
        return S_OK;
    });

    HRESULT hr = env_->CreateCoreWebView2Controller(s.hwnd, handler);
    handler->Release();
    if (FAILED(hr)) {
        s.creating = false;
    }
}

void WebViewUiHost::AttachController(SurfaceKind kind, ICoreWebView2Controller* ctrl) {
    Surface& s = (kind == SurfaceKind::Main) ? main_ : flyout_;
    s.controller = ctrl;
    ctrl->get_CoreWebView2(&s.webview);
    if (!s.webview) return;

    ComPtr<ICoreWebView2Settings> settings;
    if (SUCCEEDED(s.webview->get_Settings(&settings)) && settings) {
        settings->put_AreDevToolsEnabled(FALSE);
        settings->put_AreDefaultContextMenusEnabled(FALSE);
        settings->put_IsZoomControlEnabled(FALSE);
        settings->put_IsStatusBarEnabled(FALSE);
        settings->put_IsBuiltInErrorPageEnabled(FALSE);

        ComPtr<ICoreWebView2Settings5> settings5;
        if (SUCCEEDED(settings.As(&settings5)) && settings5) {
            settings5->put_IsPinchZoomEnabled(FALSE);
        }
    }
    ctrl->put_ZoomFactor(1.0);

    EventRegistrationToken tok{};
    auto* msgHandler = MakeMsgHandler([this, kind](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
        LPWSTR rawJson = nullptr;
        if (SUCCEEDED(args->get_WebMessageAsJson(&rawJson)) && rawJson) {
            std::wstring msg(rawJson);
            CoTaskMemFree(rawJson);

            Surface& surf = (kind == SurfaceKind::Main) ? main_ : flyout_;
            if (msg.find(L"\"ready\"") != std::wstring::npos) {
                surf.ready = true;
                if (!lastStateJson_.empty() && surf.webview) {
                    surf.webview->PostWebMessageAsJson(lastStateJson_.c_str());
                    surf.hasStatePushed = true;
                }
                if (!surf.pendingNavPage.empty() && surf.webview) {
                    std::wstring nav = L"{\"type\":\"navigate\",\"page\":\"" + surf.pendingNavPage + L"\"}";
                    surf.webview->PostWebMessageAsJson(nav.c_str());
                    surf.pendingNavPage.clear();
                }
                if (kind == SurfaceKind::Flyout && surf.pendingShow && surf.wantShow) {
                    RevealPendingFlyout();
                }
            } else if (msg.find(L"\"dragWindow\"") != std::wstring::npos && kind == SurfaceKind::Main) {
                PostMessageW(main_.hwnd, kMsgBeginDrag, 0, 0);
            } else if (onMessage_) {
                onMessage_(msg);
            }
        }
        return S_OK;
    });
    s.webview->add_WebMessageReceived(msgHandler, &tok);
    msgHandler->Release();

    ApplyBackgroundAndBounds(s);

    // Map external <exeDir>\ui\ cleanly to https://echoturbox.local/ so UI updates & local ui/badges/*.png
    // load under strict same-origin CSP without embedding HTML inside EchoTurboX.exe.
    ComPtr<ICoreWebView2_3> wv3;
    if (SUCCEEDED(s.webview.As(&wv3)) && wv3 && !uiFolder_.empty()) {
        wv3->SetVirtualHostNameToFolderMapping(
            kVirtualHost, uiFolder_.c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
    }
    std::wstring url = L"https://" + std::wstring(kVirtualHost) + L"/" + s.fileName +
                       L"?v=" + std::to_wstring(GetTickCount64());
    s.webview->Navigate(url.c_str());

    // Keep flyout controller warm (IsVisible=TRUE while HWND is SW_HIDE) so its GPU frame stays ready for 0ms reveal
    if (s.isFlyout || s.wantShow) {
        s.controller->put_IsVisible(TRUE);
    } else {
        s.controller->put_IsVisible(FALSE);
    }
}

void WebViewUiHost::ApplyBackgroundAndBounds(Surface& s) {
    if (!s.controller || !s.hwnd) return;
    RECT rc{};
    GetClientRect(s.hwnd, &rc);
    if (rc.left != s.lastBounds.left || rc.top != s.lastBounds.top ||
        rc.right != s.lastBounds.right || rc.bottom != s.lastBounds.bottom) {
        s.controller->put_Bounds(rc);
        s.lastBounds = rc;
    }

    const SkinPalette pal = SkinPaletteFor(skinId_, s.darkMode, uiStyle_);
    const uint32_t bgRgb  = s.isFlyout ? pal.flyoutBg : pal.mainBg;
    if (bgRgb != s.lastBgRgb) {
        ComPtr<ICoreWebView2Controller2> ctrl2;
        if (SUCCEEDED(s.controller.As(&ctrl2)) && ctrl2) {
            // Sync initial surface paint with the active Art 14 skin & theme to prevent any open flash
            ctrl2->put_DefaultBackgroundColor(RgbToWv2Color(bgRgb));
        }
        s.lastBgRgb = bgRgb;
    }
}

void WebViewUiHost::RevealPendingFlyout() {
    if (!flyout_.hwnd || !flyout_.pendingShow || !flyout_.wantShow) return;
    flyout_.pendingShow = false;
    int x = flyout_.pendingRect.left;
    int y = flyout_.pendingRect.top;
    int w = flyout_.pendingRect.right - flyout_.pendingRect.left;
    int h = flyout_.pendingRect.bottom - flyout_.pendingRect.top;
    UINT swpFlags = SWP_SHOWWINDOW | (flyout_.pendingActivate ? 0 : SWP_NOACTIVATE);
    SetWindowPos(flyout_.hwnd, HWND_TOPMOST, x, y, w, h, swpFlags);
    ApplyBackgroundAndBounds(flyout_);
    if (flyout_.pendingActivate) {
        SetForegroundWindow(flyout_.hwnd);
    }
}

void WebViewUiHost::ShowMainWindow(ThemePref themePref, SkinId skinId, UiStyle uiStyle, const wchar_t* initialPage) {
    if (!main_.hwnd) return;
    if (!CheckUiAssetsOrAlert(true)) return;
    HideFlyout();

    themePref_     = themePref;
    skinId_        = skinId;
    uiStyle_       = uiStyle;
    main_.darkMode = IsDarkThemeEffective(themePref);
    main_.wantShow = true;

    const SkinPalette pal = SkinPaletteFor(skinId_, main_.darkMode, uiStyle_);
    BOOL dm = main_.darkMode ? TRUE : FALSE;
    DwmSetWindowAttribute(main_.hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dm, sizeof(dm));
    COLORREF borderCol = RgbToColorRef(pal.mainBorder);
    DwmSetWindowAttribute(main_.hwnd, DWMWA_BORDER_COLOR, &borderCol, sizeof(borderCol));

    // Center cleanly on primary monitor work area if hidden
    if (!IsWindowVisible(main_.hwnd)) {
        HMONITOR mon = MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
        UINT dx = 96, dy = 96;
        if (SUCCEEDED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy)) && dx > 0) main_.dpi = dx;
        float sc = main_.dpi / 96.0f;

        MONITORINFO mi{ sizeof(mi) };
        GetMonitorInfoW(mon, &mi);
        RECT wa = mi.rcWork;

        int maxW = (wa.right - wa.left) - static_cast<int>(std::round(40.0f * sc));
        int maxH = (wa.bottom - wa.top) - static_cast<int>(std::round(40.0f * sc));
        int w = std::min(static_cast<int>(std::round(kMainWidthDip * sc)), maxW);
        int h = std::min(static_cast<int>(std::round(kMainHeightDip * sc)), maxH);
        int x = wa.left + ((wa.right - wa.left) - w) / 2;
        int y = wa.top + ((wa.bottom - wa.top) - h) / 2;
        SetWindowPos(main_.hwnd, HWND_TOP, x, y, w, h, SWP_SHOWWINDOW | SWP_FRAMECHANGED);
    } else if (IsIconic(main_.hwnd)) {
        ShowWindow(main_.hwnd, SW_RESTORE);
    }

    SetForegroundWindow(main_.hwnd);

    if (!main_.controller) {
        if (initialPage && *initialPage) main_.pendingNavPage = initialPage;
        EnsureSurfaceWebView(SurfaceKind::Main);
    } else {
        main_.controller->put_IsVisible(TRUE);
        ApplyBackgroundAndBounds(main_);
        if (initialPage && *initialPage && main_.ready && main_.webview) {
            std::wstring nav = L"{\"type\":\"navigate\",\"page\":\"" + std::wstring(initialPage) + L"\"}";
            main_.webview->PostWebMessageAsJson(nav.c_str());
        }
        if (main_.ready && !lastStateJson_.empty() && main_.webview) {
            main_.webview->PostWebMessageAsJson(lastStateJson_.c_str());
            main_.hasStatePushed = true;
        }
    }
}

void WebViewUiHost::MinimizeMainWindow() {
    // Contract Q2: Minimize shrinks into taskbar (stays in taskbar & Alt+Tab)
    if (main_.hwnd && IsWindowVisible(main_.hwnd)) {
        ShowWindow(main_.hwnd, SW_MINIMIZE);
    }
}

void WebViewUiHost::HideMainWindowToTray() {
    // Contract Q2: Close hides completely to tray (disappears from taskbar & Alt+Tab).
    // Stop compositing via put_IsVisible(FALSE) without calling TrySuspend(), which would freeze
    // the shared echoturbox.local renderer process and cause a 1-2s white-board delay on tray hover.
    main_.wantShow = false;
    if (main_.hwnd && IsWindowVisible(main_.hwnd)) {
        ShowWindow(main_.hwnd, SW_HIDE);
    }
    if (main_.controller) {
        main_.controller->put_IsVisible(FALSE);
    }
}

bool WebViewUiHost::IsMainWindowVisible() const {
    return main_.hwnd && IsWindowVisible(main_.hwnd) && !IsIconic(main_.hwnd);
}

bool WebViewUiHost::IsMainWindowForeground() const {
    return IsMainWindowVisible() && (GetForegroundWindow() == main_.hwnd);
}

bool WebViewUiHost::GetMainWindowRect(RECT& outRect) const {
    if (!main_.hwnd || !IsWindowVisible(main_.hwnd) || IsIconic(main_.hwnd)) return false;
    return GetWindowRect(main_.hwnd, &outRect) != FALSE;
}

void WebViewUiHost::PrepareFlyout(const std::wstring& stateJson, ThemePref themePref, SkinId skinId, UiStyle uiStyle) {
    if (!flyout_.hwnd || !CheckUiAssetsOrAlert(false)) return;
    themePref_       = themePref;
    skinId_          = skinId;
    uiStyle_         = uiStyle;
    flyout_.darkMode = IsDarkThemeEffective(themePref);
    if (!stateJson.empty()) {
        lastStateJson_ = stateJson;
    }

    if (!flyout_.controller) {
        EnsureSurfaceWebView(SurfaceKind::Flyout);
        return;
    }
    flyout_.controller->put_IsVisible(TRUE);
    ApplyBackgroundAndBounds(flyout_);
    if (flyout_.ready && flyout_.webview && !lastStateJson_.empty()) {
        flyout_.webview->PostWebMessageAsJson(lastStateJson_.c_str());
        flyout_.hasStatePushed = true;
    }
}

float WebViewUiHost::FlyoutHeightDip() const {
    return flyoutWarmExpanded_ ? kFlyoutHeightExpandedDip : kFlyoutHeightCollapsedDip;
}

void WebViewUiHost::SetFlyoutWarmExpanded(bool expanded) {
    if (flyoutWarmExpanded_ == expanded) return;
    flyoutWarmExpanded_ = expanded;
    if (!flyout_.hwnd) return;

    HMONITOR mon = MonitorFromWindow(flyout_.hwnd, MONITOR_DEFAULTTONEAREST);
    UINT dx = 96, dy = 96;
    if (SUCCEEDED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy)) && dx > 0) {
        flyout_.dpi = dx;
    }
    const float sc     = flyout_.dpi / 96.0f;
    const int   w      = static_cast<int>(std::round(kFlyoutWidthDip * sc));
    const int   h      = static_cast<int>(std::round(FlyoutHeightDip() * sc));
    const int   margin = static_cast<int>(std::round(10.0f * sc));

    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(mon, &mi);
    const RECT wa = mi.rcWork;

    if (flyout_.pendingShow && flyout_.wantShow) {
        const int x = flyout_.pendingRect.left;
        int y = flyout_.pendingRect.bottom - h;
        if (y < wa.top + margin) y = wa.top + margin;
        flyout_.pendingRect = { x, y, x + w, y + h };
        SetWindowPos(flyout_.hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
        ApplyBackgroundAndBounds(flyout_);
        return;
    }

    if (IsWindowVisible(flyout_.hwnd)) {
        RECT rc{};
        if (GetWindowRect(flyout_.hwnd, &rc)) {
            // Keep left edge & taskbar-anchored bottom edge fixed; expand/collapse smoothly upward
            const int x = rc.left;
            int y = rc.bottom - h;
            if (y < wa.top + margin) y = wa.top + margin;
            SetWindowPos(flyout_.hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
            ApplyBackgroundAndBounds(flyout_);
        }
        return;
    }

    SetWindowPos(flyout_.hwnd, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    ApplyBackgroundAndBounds(flyout_);
}

void WebViewUiHost::ShowFlyoutNearTray(const RECT* trayRect, ThemePref themePref, SkinId skinId, UiStyle uiStyle, bool activate) {
    if (!flyout_.hwnd || !CheckUiAssetsOrAlert(false)) return;
    themePref_       = themePref;
    skinId_          = skinId;
    uiStyle_         = uiStyle;
    flyout_.darkMode = IsDarkThemeEffective(themePref);
    flyout_.wantShow = true;

    const SkinPalette pal = SkinPaletteFor(skinId_, flyout_.darkMode, uiStyle_);
    BOOL dm = flyout_.darkMode ? TRUE : FALSE;
    DwmSetWindowAttribute(flyout_.hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dm, sizeof(dm));
    COLORREF borderCol = RgbToColorRef(pal.flyoutBorder);
    DwmSetWindowAttribute(flyout_.hwnd, DWMWA_BORDER_COLOR, &borderCol, sizeof(borderCol));

    POINT anchor{};
    if (trayRect && trayRect->right > trayRect->left) {
        anchor.x = (trayRect->left + trayRect->right) / 2;
        anchor.y = trayRect->top;
    } else {
        GetCursorPos(&anchor);
    }

    HMONITOR mon = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
    UINT dx = 96, dy = 96;
    if (SUCCEEDED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy)) && dx > 0) flyout_.dpi = dx;
    float sc = flyout_.dpi / 96.0f;

    int w = static_cast<int>(std::round(kFlyoutWidthDip * sc));
    int h = static_cast<int>(std::round(FlyoutHeightDip() * sc));
    int margin = static_cast<int>(std::round(10.0f * sc));

    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(mon, &mi);
    RECT wa = mi.rcWork;

    int x = anchor.x - w / 2;
    int y = wa.bottom - h - margin;
    if (x + w > wa.right - margin) x = wa.right - w - margin;
    if (x < wa.left + margin) x = wa.left + margin;
    if (y < wa.top + margin) y = wa.top + margin;

    if (!flyout_.controller || !flyout_.ready) {
        // Never show a blank white HWND while WebView2 is still cold-loading; reveal once "ready" arrives.
        flyout_.pendingShow     = true;
        flyout_.pendingActivate = activate;
        flyout_.pendingRect     = { x, y, x + w, y + h };
        SetWindowPos(flyout_.hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
        EnsureSurfaceWebView(SurfaceKind::Flyout);
        return;
    }

    flyout_.pendingShow = false;
    flyout_.controller->put_IsVisible(TRUE);
    if (!lastStateJson_.empty() && flyout_.webview) {
        flyout_.webview->PostWebMessageAsJson(lastStateJson_.c_str());
        flyout_.hasStatePushed = true;
    }

    UINT swpFlags = SWP_SHOWWINDOW | (activate ? 0 : SWP_NOACTIVATE);
    SetWindowPos(flyout_.hwnd, HWND_TOPMOST, x, y, w, h, swpFlags);
    ApplyBackgroundAndBounds(flyout_);
    if (activate) {
        SetForegroundWindow(flyout_.hwnd);
    }
}

void WebViewUiHost::HideFlyout() {
    flyout_.wantShow    = false;
    flyout_.pendingShow = false;
    if (flyout_.hwnd && IsWindowVisible(flyout_.hwnd)) {
        ShowWindow(flyout_.hwnd, SW_HIDE);
    }
}

bool WebViewUiHost::IsFlyoutVisible() const {
    return flyout_.hwnd && IsWindowVisible(flyout_.hwnd);
}

bool WebViewUiHost::IsFlyoutPendingShow() const {
    return flyout_.pendingShow && flyout_.wantShow;
}

bool WebViewUiHost::GetFlyoutRect(RECT& outRect) const {
    if (!flyout_.hwnd || !IsWindowVisible(flyout_.hwnd)) return false;
    return GetWindowRect(flyout_.hwnd, &outRect) != FALSE;
}

void WebViewUiHost::BroadcastStateJson(const std::wstring& json) {
    lastStateJson_ = json;
    if (main_.ready && main_.webview && IsWindowVisible(main_.hwnd) && !IsIconic(main_.hwnd)) {
        main_.webview->PostWebMessageAsJson(json.c_str());
        main_.hasStatePushed = true;
    }
    if (flyout_.ready && flyout_.webview && (IsWindowVisible(flyout_.hwnd) || !flyout_.hasStatePushed)) {
        flyout_.webview->PostWebMessageAsJson(json.c_str());
        flyout_.hasStatePushed = true;
    }
}

void WebViewUiHost::PostMainWindowJson(const std::wstring& json) {
    if (main_.ready && main_.webview && IsWindowVisible(main_.hwnd) && !IsIconic(main_.hwnd)) {
        main_.webview->PostWebMessageAsJson(json.c_str());
    }
}

void WebViewUiHost::UpdateAppearance(ThemePref themePref, SkinId skinId, UiStyle uiStyle) {
    themePref_ = themePref;
    skinId_    = skinId;
    uiStyle_   = uiStyle;
    bool dk = IsDarkThemeEffective(themePref);
    BOOL dm = dk ? TRUE : FALSE;
    const SkinPalette pal = SkinPaletteFor(skinId_, dk, uiStyle_);
    COLORREF mainBorder   = RgbToColorRef(pal.mainBorder);
    COLORREF flyoutBorder = RgbToColorRef(pal.flyoutBorder);
    main_.darkMode   = dk;
    flyout_.darkMode = dk;
    if (main_.hwnd) {
        DwmSetWindowAttribute(main_.hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dm, sizeof(dm));
        DwmSetWindowAttribute(main_.hwnd, DWMWA_BORDER_COLOR, &mainBorder, sizeof(mainBorder));
        ApplyBackgroundAndBounds(main_);
    }
    if (flyout_.hwnd) {
        DwmSetWindowAttribute(flyout_.hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dm, sizeof(dm));
        DwmSetWindowAttribute(flyout_.hwnd, DWMWA_BORDER_COLOR, &flyoutBorder, sizeof(flyoutBorder));
        ApplyBackgroundAndBounds(flyout_);
        // Mark stale so the next BroadcastStateJson refreshes the hidden pre-warmed flyout frame once
        flyout_.hasStatePushed = false;
    }
}

LRESULT CALLBACK WebViewUiHost::MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    auto* self = reinterpret_cast<WebViewUiHost*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleSurfaceMsg(SurfaceKind::Main, hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK WebViewUiHost::FlyoutWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    auto* self = reinterpret_cast<WebViewUiHost*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleSurfaceMsg(SurfaceKind::Flyout, hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT WebViewUiHost::HandleSurfaceMsg(SurfaceKind kind, HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    Surface& s = (kind == SurfaceKind::Main) ? main_ : flyout_;
    switch (msg) {
    case WM_NCCALCSIZE:
        if (kind == SurfaceKind::Main && wp == TRUE) {
            // Remove standard Win32 titlebar/thickframe while preserving native Win11 Fluent shadow & border
            return 0;
        }
        break;

    case WM_NCHITTEST:
        if (kind == SurfaceKind::Main) {
            // Keep main window strictly fixed-size (no edge resize handles)
            return HTCLIENT;
        }
        break;

    case WM_NCACTIVATE:
        if (kind == SurfaceKind::Main) {
            return DefWindowProcW(hwnd, msg, wp, -1);
        }
        break;

    case WM_ERASEBKGND: {
        RECT rc{};
        GetClientRect(hwnd, &rc);
        const SkinPalette pal = SkinPaletteFor(skinId_, s.darkMode, uiStyle_);
        HBRUSH br = CreateSolidBrush(RgbToColorRef(s.isFlyout ? pal.flyoutBg : pal.mainBg));
        FillRect(reinterpret_cast<HDC>(wp), &rc, br);
        DeleteObject(br);
        return 1;
    }

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        const SkinPalette pal = SkinPaletteFor(skinId_, s.darkMode, uiStyle_);
        HBRUSH br = CreateSolidBrush(RgbToColorRef(s.isFlyout ? pal.flyoutBg : pal.mainBg));
        FillRect(hdc, &ps.rcPaint, br);
        DeleteObject(br);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_SIZE:
        ApplyBackgroundAndBounds(s);
        return 0;

    case WM_DPICHANGED: {
        s.dpi = HIWORD(wp);
        auto* rc = reinterpret_cast<const RECT*>(lp);
        SetWindowPos(hwnd, nullptr, rc->left, rc->top, rc->right - rc->left, rc->bottom - rc->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        ApplyBackgroundAndBounds(s);
        return 0;
    }

    case kMsgBeginDrag:
        if (kind == SurfaceKind::Main) {
            ReleaseCapture();
            SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
        }
        return 0;

    case WM_ACTIVATE:
        if (kind == SurfaceKind::Flyout && LOWORD(wp) == WA_INACTIVE && IsWindowVisible(hwnd)) {
            HideFlyout();
        }
        return 0;

    case WM_CLOSE:
        // Clicking Alt+F4 or taskbar close hides cleanly to tray instead of terminating background service
        if (kind == SurfaceKind::Main) HideMainWindowToTray();
        else HideFlyout();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace turbox
