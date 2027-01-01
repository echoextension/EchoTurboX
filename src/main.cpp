// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <objbase.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>
#include <thread>

#include "core/settings.h"
#include "display/warm_filter.h"
#include "power/scheduler.h"
#include "power/power_overlay.h"
#include "power/display_refresh.h"
#include "telemetry/telemetry.h"
#include "touch/haptic_col05.h"
#include "touch/touchpad.h"
#include "touch/controllers.h"
#include "camera/camera_monitor.h"
#include "native_ui/tray_icon.h"
#include "native_ui/color_wheel.h"
#include "native_ui/edge_hud.h"
#include "native_ui/power_toast.h"
#include "native_ui/camera_overlay.h"
#include "native_ui/screen_blanker.h"
#include "ui/webview_host.h"

namespace {

constexpr wchar_t  kAppVersion[]       = L"1.0.4";
constexpr wchar_t  kHostClass[]        = L"TurboX_TrayHost_Wnd";
constexpr wchar_t  kSingleInstMutex[]  = L"Local\\EchoTurboX_SingleInstance_v1";
constexpr UINT     kTrayIconId         = 3001;
constexpr UINT     kMsgTrayIcon        = WM_APP + 30;
constexpr UINT     kMsgHardwareTick    = WM_APP + 31;
constexpr UINT     kMsgCameraEvent     = WM_APP + 32;
constexpr UINT     kMsgCornerAction    = WM_APP + 33;
constexpr UINT     kMsgHonorFnKey      = WM_APP + 34;
constexpr UINT     kMsgHwAuthDone      = WM_APP + 35;
constexpr int      kHotkeyQuickBlank   = 9001;
constexpr UINT_PTR kTimerTelemetry     = 1;
constexpr UINT_PTR kTimerWatchdog      = 2;
constexpr UINT_PTR kTimerWakeHaptic    = 3;
constexpr UINT_PTR kTimerFastInit      = 4;
constexpr UINT_PTR  kTimerFlyoutHover       = 5;
constexpr UINT_PTR  kTimerHoverIntent       = 6;
constexpr UINT_PTR  kTimerCamUsbCheck       = 7;
constexpr ULONGLONG kHoverDwellMs           = 700; // Must stay continuously inside exact tray icon for 700ms
constexpr ULONGLONG kFlyoutQuickDismissMs   = 350; // Fast dismiss if cursor never moved into flyout
constexpr ULONGLONG kFlyoutEnteredDismissMs = 750; // Forgiving delay after cursor actually interacted with flyout

// Tray context menu IDs
constexpr UINT kCmdOpenMain     = 4001;
constexpr UINT kCmdModeQuiet    = 4002;
constexpr UINT kCmdModeBalance  = 4003;
constexpr UINT kCmdModePerf     = 4004;
constexpr UINT kCmdPickColor    = 4005;
constexpr UINT kCmdResetMinMax  = 4006;
constexpr UINT kCmdPauseResume  = 4007;
constexpr UINT kCmdExit         = 4008;
constexpr UINT kCmdQuickBlank   = 4009;
constexpr UINT kCmdToggleHdr    = 4010;
constexpr UINT kCmdToggleWarm   = 4011;

UINT                   g_msgTaskbarCreated = 0;
UINT                   g_msgWakeUp         = 0;
HHOOK                  g_mouseHook         = nullptr;
std::atomic<bool>      g_suppressMouseMove{ false };
std::atomic<int>       g_armedCorner{ 0 };
std::atomic<bool>      g_swallowingCornerClick{ false };
std::atomic<ULONGLONG> g_swallowClickUntilTick{ 0 };

struct AppState;
AppState* g_app = nullptr;

bool IsBlankerActiveNow();

LRESULT CALLBACK LowLevelMouseProc(int nCode, WPARAM wp, LPARAM lp) {
    if (nCode == HC_ACTION) {
        auto* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
        if (ms && (ms->flags & LLMHF_INJECTED) == 0) {
            if (wp == WM_MOUSEMOVE && g_suppressMouseMove.load(std::memory_order_relaxed)) {
                return 1;
            }
            if (!IsBlankerActiveNow()) {
                const ULONGLONG now = GetTickCount64();
                if (wp == WM_LBUTTONDOWN && g_armedCorner.load(std::memory_order_relaxed) != 0) {
                    g_swallowingCornerClick.store(true, std::memory_order_relaxed);
                    g_swallowClickUntilTick.store(now + 1200, std::memory_order_relaxed);
                    return 1;
                }
                if (wp == WM_LBUTTONUP && g_swallowingCornerClick.load(std::memory_order_relaxed)) {
                    g_swallowingCornerClick.store(false, std::memory_order_relaxed);
                    if (now <= g_swallowClickUntilTick.load(std::memory_order_relaxed)) {
                        return 1;
                    }
                }
            }
        }
    }
    return CallNextHookEx(g_mouseHook, nCode, wp, lp);
}

struct AppState {
    HINSTANCE hInst   = nullptr;
    HWND      hwnd    = nullptr;
    HICON     curIcon = nullptr;
    bool      trayAdded    = false;
    bool      menuOpen     = false;
    bool      hwSyncMode   = false;
    bool      hasLastPower = false;
    bool      lastOnBattery = false;

    bool         quickBlankHotkeyRegistered = false;
    bool         quickBlankHotkeyConflict   = false;
    std::wstring quickBlankConflictText;

    int                  lastTempInt      = -999;
    bool                 lastTempValid    = false;
    bool                 lastLightTaskbar = false;
    bool                 lastColorByTemp  = true;
    bool                 lastTrayAuto     = true;
    uint32_t             lastTrayRgb      = 0xFFFFFFFFu;
    int                  lastIconPx       = 0;
    turbox::TrayIconMode lastTrayIconMode = turbox::TrayIconMode::Temp;
    ULONGLONG lastFlyoutTick        = 0;
    ULONGLONG flyoutLeaveTick       = 0;
    ULONGLONG hoverEnterTick        = 0;
    ULONGLONG suppressHoverUntilTick = 0;
    bool      hoverIntentArmed      = false;
    bool      cursorEnteredFlyout   = false;
    RECT      lastTrayRect{};
    std::atomic<bool> hwAuthBusy{ false };

    turbox::AppSettings              settings;
    turbox::SmartScheduler           scheduler;
    turbox::PowerOverlayController   overlay;
    turbox::DisplayRefreshController display;
    turbox::WarmFilterController     warmFilter;
    turbox::TelemetryReader          telemetry;
    turbox::HonorCol05Controller     col05;
    turbox::TouchpadEdgeEngine       touchpad;
    turbox::BrightnessController     brightness;
    turbox::VolumeController         volume;
    turbox::MagneticCameraMonitor    cameraMonitor;
    turbox::TrayIconRenderer         trayRenderer;
    turbox::ColorWheelDialog         colorWheel;
    turbox::EdgeHud                  edgeHud;
    turbox::PowerToast               powerToast;
    turbox::CameraOverlay            cameraOverlay;
    turbox::ScreenBlanker            screenBlanker;
    turbox::WebViewUiHost            uiHost;
    HWINEVENTHOOK                    fgHook = nullptr;
};

bool IsBlankerActiveNow() {
    return g_app != nullptr && g_app->screenBlanker.IsActive();
}

std::wstring JsonEscape(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size() + 4);
    for (wchar_t ch : s) {
        if (ch == L'\\')      out += L"\\\\";
        else if (ch == L'"')  out += L"\\\"";
        else if (ch >= 0x20)  out += ch;
    }
    return out;
}

bool IsModifierOnlyVk(uint32_t vk) {
    switch (vk) {
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
    case VK_MENU: case VK_LMENU: case VK_RMENU:
    case VK_LWIN: case VK_RWIN:
        return true;
    default:
        return false;
    }
}

void SyncQuickBlankHotkey(AppState* app) {
    if (!app || !app->hwnd) return;
    UnregisterHotKey(app->hwnd, kHotkeyQuickBlank);
    app->quickBlankHotkeyRegistered = false;
    app->quickBlankHotkeyConflict   = false;
    app->quickBlankConflictText.clear();

    const uint32_t mods = app->settings.quickBlankHotkeyMods & (MOD_ALT | MOD_CONTROL | MOD_SHIFT | MOD_WIN);
    const uint32_t vk   = app->settings.quickBlankHotkeyVk & 0xFFu;
    if (vk == 0 || mods == 0 || IsModifierOnlyVk(vk)) return;

    if (RegisterHotKey(app->hwnd, kHotkeyQuickBlank, mods | MOD_NOREPEAT, vk)) {
        app->quickBlankHotkeyRegistered = true;
    } else {
        app->quickBlankHotkeyConflict = true;
        app->quickBlankConflictText   = turbox::FormatHotkeyLabel(mods, vk, false, turbox::IsEnglishLanguage(app->settings.langPref));
    }
}

bool IsProtectedShellWindow(HWND hwnd) {
    wchar_t cls[96]{};
    if (GetClassNameW(hwnd, cls, static_cast<int>(std::size(cls))) <= 0) return true;
    static constexpr const wchar_t* kProtected[] = {
        L"Progman",
        L"WorkerW",
        L"Shell_TrayWnd",
        L"Shell_SecondaryTrayWnd",
        L"NotifyIconOverflowWindow",
        L"TopLevelWindowForOverflowXamlIsland",
        L"Windows.UI.Core.CoreWindow",
        L"ApplicationManager_ImmersiveShellWindow",
        L"Xaml_WindowedPopupClass",
        L"MultitaskingViewFrame",
        L"TaskListThumbnailWnd",
        L"TurboX_OledBlanker_Wnd",
        L"TurboX_TrayHost_Wnd",
        L"TurboX_Flyout_Wnd"
    };
    for (const wchar_t* name : kProtected) {
        if (wcscmp(cls, name) == 0) return true;
    }
    return false;
}

bool IsNormalVisibleAppWindow(AppState* app, HWND root) {
    if (!root || !IsWindow(root) || !IsWindowVisible(root) || !IsWindowEnabled(root) || IsIconic(root)) return false;
    if (root == app->hwnd || root == app->screenBlanker.Hwnd()) return false;
    if (IsProtectedShellWindow(root)) return false;

    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(root, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return false;
    }

    LONG_PTR exStyle = GetWindowLongPtrW(root, GWL_EXSTYLE);
    if ((exStyle & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) != 0) return false;
    if ((exStyle & WS_EX_LAYERED) != 0) {
        BYTE alpha = 255;
        DWORD lwaFlags = 0;
        if (GetLayeredWindowAttributes(root, nullptr, &alpha, &lwaFlags) &&
            (lwaFlags & LWA_ALPHA) != 0 && alpha == 0) {
            return false;
        }
    }

    RECT rc{};
    if (!GetWindowRect(root, &rc) || (rc.right - rc.left) < 40 || (rc.bottom - rc.top) < 30) {
        return false;
    }
    return true;
}

bool SupportsCornerAction(HWND root, turbox::CornerAction action) {
    LONG_PTR style = GetWindowLongPtrW(root, GWL_STYLE);
    if (action == turbox::CornerAction::LeftMinimize) {
        return (style & WS_MINIMIZEBOX) != 0;
    }
    if (action == turbox::CornerAction::RightClose) {
        if ((style & WS_SYSMENU) == 0) return false;
        HMENU sysMenu = GetSystemMenu(root, FALSE);
        if (sysMenu) {
            UINT state = GetMenuState(sysMenu, SC_CLOSE, MF_BYCOMMAND);
            if (state != static_cast<UINT>(-1) && (state & (MF_DISABLED | MF_GRAYED)) != 0) {
                return false;
            }
        }
        return true;
    }
    return false;
}

HWND FindTopVisibleZOrderTarget(AppState* app, turbox::CornerAction action) {
    struct EnumCtx {
        AppState*            app;
        turbox::CornerAction action;
        HWND                 found = nullptr;
    } ctx{ app, action, nullptr };

    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<EnumCtx*>(lp);
        if (IsNormalVisibleAppWindow(c->app, h) && SupportsCornerAction(h, c->action)) {
            c->found = h;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));

    return ctx.found;
}

void SyncTouchpadEngine(AppState* app) {
    if (!app) return;
    const bool master = app->settings.touchpadGesturesEnabled;
    const bool edgeOn = master && app->settings.edgeGesture;
    const bool leftOn = master && app->settings.cornerLeftMinimize;
    const bool rightOn = master && app->settings.cornerRightClose;
    app->touchpad.SetEnabled(edgeOn);
    app->touchpad.SetCornerOptions(leftOn, rightOn);
    if (!edgeOn) {
        g_suppressMouseMove.store(false, std::memory_order_relaxed);
    }
    if (!leftOn && !rightOn) {
        g_armedCorner.store(0, std::memory_order_relaxed);
    }
}

void ExecuteCornerWindowAction(AppState* app, turbox::CornerAction action) {
    if (!app || app->screenBlanker.IsActive() || !app->settings.touchpadGesturesEnabled) return;
    if (action == turbox::CornerAction::LeftMinimize && !app->settings.cornerLeftMinimize) return;
    if (action == turbox::CornerAction::RightClose   && !app->settings.cornerRightClose)   return;
    if (action == turbox::CornerAction::None) return;

    // Strategy A: honor a valid visible foreground app window first;
    // if foreground is empty/shell/cloaked/minimized/toolwindow, fall back to visual frontmost Z-order window.
    HWND target = nullptr;
    HWND fg     = GetForegroundWindow();
    HWND fgRoot = fg ? GetAncestor(fg, GA_ROOT) : nullptr;
    if (IsNormalVisibleAppWindow(app, fgRoot)) {
        if (!SupportsCornerAction(fgRoot, action)) return;
        target = fgRoot;
    } else {
        target = FindTopVisibleZOrderTarget(app, action);
    }
    if (!target) return;

    if (action == turbox::CornerAction::LeftMinimize) {
        PostMessageW(target, WM_SYSCOMMAND, SC_MINIMIZE, 0);
    } else if (action == turbox::CornerAction::RightClose) {
        PostMessageW(target, WM_SYSCOMMAND, SC_CLOSE, 0);
    }
}

// Minimal strict flat-JSON readers for our embedded UI -> C++ commands
std::wstring JsonGetString(const std::wstring& json, const wchar_t* key) {
    std::wstring pat = std::wstring(L"\"") + key + L"\"";
    auto p = json.find(pat);
    if (p == std::wstring::npos) return L"";
    p = json.find(L':', p + pat.size());
    if (p == std::wstring::npos) return L"";
    auto q1 = json.find(L'"', p + 1);
    if (q1 == std::wstring::npos) return L"";
    auto q2 = json.find(L'"', q1 + 1);
    if (q2 == std::wstring::npos) return L"";
    return json.substr(q1 + 1, q2 - q1 - 1);
}

bool JsonGetBool(const std::wstring& json, const wchar_t* key, bool defVal) {
    std::wstring pat = std::wstring(L"\"") + key + L"\"";
    auto p = json.find(pat);
    if (p == std::wstring::npos) return defVal;
    p = json.find(L':', p + pat.size());
    if (p == std::wstring::npos) return defVal;
    while (p + 1 < json.size() && (json[p + 1] == L' ' || json[p + 1] == L'\t')) ++p;
    if (json.compare(p + 1, 4, L"true") == 0)  return true;
    if (json.compare(p + 1, 5, L"false") == 0) return false;
    return defVal;
}

int JsonGetInt(const std::wstring& json, const wchar_t* key, int defVal) {
    std::wstring pat = std::wstring(L"\"") + key + L"\"";
    auto p = json.find(pat);
    if (p == std::wstring::npos) return defVal;
    p = json.find(L':', p + pat.size());
    if (p == std::wstring::npos) return defVal;
    try {
        return std::stoi(json.substr(p + 1));
    } catch (...) {
        return defVal;
    }
}

turbox::TurboMode ParseModeKey(const std::wstring& s) {
    if (s == L"eco")  return turbox::TurboMode::Quiet;
    if (s == L"perf") return turbox::TurboMode::Perf;
    return turbox::TurboMode::Balance;
}

std::wstring RgbToHex(uint32_t rgb) {
    wchar_t buf[16]{};
    swprintf_s(buf, L"#%06x", rgb & 0x00FFFFFFu);
    return buf;
}

uint32_t HexToRgb(const std::wstring& s, uint32_t defVal) {
    if (s.size() == 7 && s[0] == L'#') {
        try {
            return static_cast<uint32_t>(std::stoul(s.substr(1), nullptr, 16)) & 0x00FFFFFFu;
        } catch (...) {}
    }
    return defVal;
}

int GetTaskbarIconPx() {
    HWND tb = FindWindowW(L"Shell_TrayWnd", nullptr);
    UINT dpi = 96;
    if (tb) {
        dpi = GetDpiForWindow(tb);
    } else {
        HMONITOR mon = MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
        UINT dx = 96, dy = 96;
        if (SUCCEEDED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy))) dpi = dx;
    }
    if (dpi == 0) dpi = 96;
    int px = GetSystemMetricsForDpi(SM_CXSMICON, dpi);
    return (px >= 16) ? px : 16;
}

std::wstring BuildStateJson(AppState* app) {
    const auto& t  = app->telemetry.Snapshot();
    auto st        = app->scheduler.GetStats();
    auto activeM   = turbox::ActiveModeFor(app->settings, t.onBattery);
    bool isDark    = turbox::IsDarkThemeEffective(app->settings.themePref);
    bool useBatt   = t.onBattery && t.batteryRateValid && t.batteryRateW > 0.1;
    double heroW   = useBatt ? t.batteryRateW : t.sysPowerW;
    bool heroOk    = useBatt || t.sysPowerValid;
    int curHz      = app->display.CurrentHz();
    bool hdrSup    = false;
    bool hdrOn     = false;
    app->display.QueryHdrState(hdrSup, hdrOn);
    int curBr      = app->brightness.GetCurrent();
    int curVol     = app->volume.GetCurrent();

    const wchar_t* themePrefStr = turbox::ThemePrefKeyWide(app->settings.themePref);
    const wchar_t* olivePrevStr = (app->settings.olivePrevThemePref == 0) ? L"system"
                                : (app->settings.olivePrevThemePref == 1) ? L"light"
                                : (app->settings.olivePrevThemePref == 2) ? L"dark" : L"";

    auto modeW = [](turbox::TurboMode m) -> const wchar_t* {
        if (m == turbox::TurboMode::Quiet) return L"eco";
        if (m == turbox::TurboMode::Perf)  return L"perf";
        return L"balance";
    };

    const bool isEn = turbox::IsEnglishLanguage(app->settings.langPref);
    std::wostringstream ss;
    ss.imbue(std::locale::classic());
    ss << std::fixed << std::setprecision(2);
    ss << L"{"
       << L"\"type\":\"state\","
       << L"\"appVersion\":\"" << kAppVersion << L"\","
       << L"\"lang\":\"" << (isEn ? L"en" : L"zh-CN") << L"\","
       << L"\"theme\":\"" << (isDark ? L"dark" : L"light") << L"\","
       << L"\"themePref\":\"" << themePrefStr << L"\","
       << L"\"olivePrevThemePref\":\"" << olivePrevStr << L"\","
       << L"\"skin\":\"" << turbox::SkinKeyWide(app->settings.skinId) << L"\","
       << L"\"uiStyle\":\"" << turbox::UiStyleKeyWide(app->settings.uiStyle) << L"\","
       << L"\"cpuBadgeId\":" << app->settings.cpuBadgeId << L","
       << L"\"onBattery\":" << (t.onBattery ? L"true" : L"false") << L","
       << L"\"charging\":" << (t.charging ? L"true" : L"false") << L","
       << L"\"batteryPct\":" << t.batteryPct << L","
       << L"\"schedulerEnabled\":" << (app->settings.schedulerEnabled ? L"true" : L"false") << L","
       << L"\"acMode\":\"" << modeW(app->settings.acMode) << L"\","
       << L"\"dcMode\":\"" << modeW(app->settings.dcMode) << L"\","
       << L"\"activeMode\":\"" << modeW(activeM) << L"\","
       << L"\"auto60OnBattery\":" << (app->settings.auto60OnBattery ? L"true" : L"false") << L","
       << L"\"displayHz\":" << curHz << L","
       << L"\"dualHz\":" << (app->display.SupportsDualHz() ? L"true" : L"false") << L","
       << L"\"hdrSupported\":" << (hdrSup ? L"true" : L"false") << L","
       << L"\"hdrEnabled\":" << ((hdrSup && hdrOn) ? L"true" : L"false") << L","
       << L"\"warmEnabled\":" << (app->settings.warmEnabled ? L"true" : L"false") << L","
       << L"\"warmStrength\":" << app->settings.warmStrength << L","
       << L"\"warmTint\":" << app->settings.warmTint << L","
       << L"\"winNightLightActive\":" << (app->warmFilter.IsWindowsNightLightActive() ? L"true" : L"false") << L","
       << L"\"pkgTemp\":" << t.pkgTemp.current << L","
       << L"\"pkgTempValid\":" << (t.pkgTemp.valid ? L"true" : L"false") << L","
       << L"\"pkgTempLow\":" << t.pkgTemp.low << L","
       << L"\"pkgTempHigh\":" << t.pkgTemp.high << L","
       << L"\"pkgMinMaxValid\":" << (t.pkgTemp.hasMinMax ? L"true" : L"false") << L","
       << L"\"pkgTempFallback\":" << (t.pkgTempFromFallback ? L"true" : L"false") << L","
       << L"\"heroPowerW\":" << heroW << L","
       << L"\"heroPowerValid\":" << (heroOk ? L"true" : L"false") << L","
       << L"\"cpuPowerW\":" << t.cpuTotalPowerW << L","
       << L"\"cpuPowerValid\":" << (t.cpuPowerValid ? L"true" : L"false") << L","
       << L"\"gpuPowerW\":" << t.gpuPowerW << L","
       << L"\"gpuPowerValid\":" << (t.gpuPowerValid ? L"true" : L"false") << L","
       << L"\"cpuTotalLoadPct\":" << t.cpuTotalLoadPct << L","
       << L"\"cpuLoadValid\":" << (t.cpuLoadValid ? L"true" : L"false") << L","
       << L"\"throttledCount\":" << st.throttledProcessCount << L","
       << L"\"audioExemptCount\":" << st.audioExemptCount << L","
       << L"\"pendingRestoreCount\":" << st.pendingRestoreCount << L","
       << L"\"timerCurMs\":" << t.timerCurMs << L","
       << L"\"timerValid\":" << (t.timerValid ? L"true" : L"false") << L","
       << L"\"touchpadGesturesEnabled\":" << (app->settings.touchpadGesturesEnabled ? L"true" : L"false") << L","
       << L"\"edgeGesture\":" << (app->settings.edgeGesture ? L"true" : L"false") << L","
       << L"\"col05Ready\":" << (app->hwSyncMode ? L"true" : L"false") << L","
       << L"\"pressSensitivity\":" << app->settings.pressSensitivity << L","
       << L"\"hapticLevel\":" << app->settings.hapticLevel << L","
       << L"\"cornerLeftMinimize\":" << (app->settings.cornerLeftMinimize ? L"true" : L"false") << L","
       << L"\"cornerRightClose\":" << (app->settings.cornerRightClose ? L"true" : L"false") << L","
       << L"\"cameraHints\":" << (app->settings.cameraHints ? L"true" : L"false") << L","
       << L"\"quickBlankHotkeyMods\":" << app->settings.quickBlankHotkeyMods << L","
       << L"\"quickBlankHotkeyVk\":" << app->settings.quickBlankHotkeyVk << L","
       << L"\"quickBlankHotkeyText\":\"" << JsonEscape(turbox::FormatHotkeyLabel(app->settings.quickBlankHotkeyMods, app->settings.quickBlankHotkeyVk, false, isEn)) << L"\","
       << L"\"quickBlankHotkeyOk\":" << (app->quickBlankHotkeyRegistered ? L"true" : L"false") << L","
       << L"\"quickBlankHotkeyConflict\":" << (app->quickBlankHotkeyConflict ? L"true" : L"false") << L","
       << L"\"quickBlankConflictText\":\"" << JsonEscape(app->quickBlankConflictText) << L"\","
       << L"\"fnKeysEnabled\":" << (app->settings.fnKeysEnabled ? L"true" : L"false") << L","
       << L"\"fnF10Action\":\"" << turbox::FnKeyActionKeyWide(app->settings.fnF10Action) << L"\","
       << L"\"fnF11Action\":\"" << turbox::FnKeyActionKeyWide(app->settings.fnF11Action) << L"\","
       << L"\"fnF12Action\":\"" << turbox::FnKeyActionKeyWide(app->settings.fnF12Action) << L"\","
       << L"\"brightness\":" << curBr << L","
       << L"\"volume\":" << curVol << L","
       << L"\"trayIconMode\":\"" << turbox::TrayIconModeKeyWide(app->settings.trayIconMode) << L"\","
       << L"\"trayColorAuto\":" << (app->settings.trayColorAuto ? L"true" : L"false") << L","
       << L"\"trayCustomColorHex\":\"" << RgbToHex(app->settings.trayCustomColorRgb) << L"\","
       << L"\"colorByTemp\":" << (app->settings.colorByTemp ? L"true" : L"false") << L","
       << L"\"autoStart\":" << (turbox::IsStartupShortcutPresent() ? L"true" : L"false") << L","
       << L"\"powerToastEnabled\":" << (app->settings.powerToastEnabled ? L"true" : L"false") << L","
       << L"\"hwWmiAuthorized\":" << (t.hwWmiAuthorized ? L"true" : L"false") << L","
       << L"\"fansValid\":" << (t.fansValid ? L"true" : L"false") << L","
       << L"\"fan0Rpm\":" << t.fan0Rpm << L","
       << L"\"fan1Rpm\":" << t.fan1Rpm << L","
       << L"\"batteryHealthPct\":" << t.batteryHealthPct << L","
       << L"\"batteryFullWh\":" << t.batteryFullWh << L","
       << L"\"batteryDesignWh\":" << t.batteryDesignWh << L","
       << L"\"batteryCycleCount\":" << t.batteryCycleCount << L","
       << L"\"batteryVendor\":\"" << JsonEscape(t.batteryVendor) << L"\","
       << L"\"batteryTempC\":" << t.batteryTempC << L","
       << L"\"batteryTempValid\":" << (t.batteryTempValid ? L"true" : L"false") << L","
       << L"\"batteryVoltV\":" << t.batteryVoltV << L","
       << L"\"adapterVoltV\":" << t.adapterVoltV << L","
       << L"\"batteryGuardMode\":\"" << JsonEscape(t.batteryGuardMode) << L"\","
       << L"\"batteryChargeStart\":" << t.batteryChargeStart << L","
       << L"\"batteryChargeEnd\":" << t.batteryChargeEnd << L","
       << L"\"batteryChargeOnce\":" << (t.batteryChargeOnce ? L"true" : L"false") << L","
       << L"\"ufsPresent\":" << (t.ufsPresent ? L"true" : L"false") << L","
       << L"\"ufsModel\":\"" << JsonEscape(t.ufsModel) << L"\","
       << L"\"ufsFirmware\":\"" << JsonEscape(t.ufsFirmware) << L"\","
       << L"\"ufsMfgDate\":\"" << JsonEscape(t.ufsMfgDate) << L"\","
       << L"\"ufsSpecVer\":\"" << JsonEscape(t.ufsSpecVer) << L"\","
       << L"\"ufsCapGb\":" << t.ufsCapGb << L","
       << L"\"ufsPreEol\":" << t.ufsPreEol << L","
       << L"\"ufsWearText\":\"" << JsonEscape(t.ufsWearText) << L"\","
       << L"\"ufsRefTempC\":" << t.ufsRefTempC << L","
       << L"\"ufsRefTempValid\":" << (t.ufsRefTempValid ? L"true" : L"false") << L","
       << L"\"ufsThrottled\":" << (t.ufsThrottled ? L"true" : L"false") << L","
       << L"\"ufsWbAvailPct\":" << t.ufsWbAvailPct << L","
       << L"\"ufsWbSizeGb\":" << t.ufsWbSizeGb << L","
       << L"\"ufsWbWearText\":\"" << JsonEscape(t.ufsWbWearText) << L"\","
       << L"\"ufsLinkGear\":" << t.ufsLinkGear << L","
       << L"\"ufsLinkLanes\":" << t.ufsLinkLanes << L","
       << L"\"ufsReadMBs\":" << t.ufsReadMBs << L","
       << L"\"ufsWriteMBs\":" << t.ufsWriteMBs << L","
       << L"\"ufsLatencyMs\":" << t.ufsLatencyMs << L",";

    ss << L"\"tempHistory\":[";
    for (size_t i = 0; i < t.tempHistory.size(); ++i) {
        if (i) ss << L",";
        ss << t.tempHistory[i];
    }
    ss << L"],\"powerHistory\":[";
    for (size_t i = 0; i < t.powerHistory.size(); ++i) {
        if (i) ss << L",";
        ss << t.powerHistory[i];
    }
    ss << L"],\"fanHistory\":[";
    for (size_t i = 0; i < t.fanHistory.size(); ++i) {
        if (i) ss << L",";
        ss << t.fanHistory[i];
    }
    ss << L"],\"clusters\":[";
    for (size_t c = 0; c < t.clusters.size(); ++c) {
        const auto& cl = t.clusters[c];
        if (c) ss << L",";
        ss << L"{"
           << L"\"temp\":" << cl.temp.current << L","
           << L"\"tempValid\":" << (cl.temp.valid ? L"true" : L"false") << L","
           << L"\"freqMhz\":" << cl.freqMhz << L","
           << L"\"freqValid\":" << (cl.freqValid ? L"true" : L"false") << L","
           << L"\"powerW\":" << cl.powerW << L","
           << L"\"powerValid\":" << (cl.powerValid ? L"true" : L"false") << L","
           << L"\"loadPct\":" << cl.loadPct << L","
           << L"\"loadValid\":" << (cl.loadValid ? L"true" : L"false") << L","
           << L"\"coreLoads\":[";
        for (size_t k = 0; k < cl.coreLoads.size(); ++k) {
            if (k) ss << L",";
            ss << cl.coreLoads[k];
        }
        ss << L"],\"coreLoadsValid\":[";
        for (size_t k = 0; k < cl.coreLoadsValid.size(); ++k) {
            if (k) ss << L",";
            ss << (cl.coreLoadsValid[k] ? L"true" : L"false");
        }
        ss << L"]}";
    }
    ss << L"]}";
    return ss.str();
}

void UpdateTrayIcon(AppState* app, bool force, bool usePreviewColor = false, uint32_t previewRgb = 0) {
    const auto& t  = app->telemetry.Snapshot();
    int tempInt    = t.pkgTemp.valid ? static_cast<int>(std::round(t.pkgTemp.current)) : -1;
    bool lightTb   = turbox::IsSystemTaskbarLight();
    int iconPx     = GetTaskbarIconPx();
    bool autoCol   = usePreviewColor ? false : app->settings.trayColorAuto;
    uint32_t rgb   = usePreviewColor ? previewRgb : app->settings.trayCustomColorRgb;
    const turbox::TrayIconMode wantMode = usePreviewColor ? turbox::TrayIconMode::Temp : app->settings.trayIconMode;

    bool needRedraw = force || !app->curIcon ||
                      (wantMode != app->lastTrayIconMode) ||
                      (iconPx != app->lastIconPx);
    if (wantMode == turbox::TrayIconMode::Temp) {
        needRedraw = needRedraw ||
                     (tempInt != app->lastTempInt) ||
                     (t.pkgTemp.valid != app->lastTempValid) ||
                     (lightTb != app->lastLightTaskbar) ||
                     (app->settings.colorByTemp != app->lastColorByTemp) ||
                     (autoCol != app->lastTrayAuto) ||
                     (rgb != app->lastTrayRgb);
    }

    if (needRedraw) {
        HICON next = (wantMode == turbox::TrayIconMode::AppIcon)
            ? app->trayRenderer.RenderAppIcon(app->hInst, iconPx)
            : app->trayRenderer.RenderTempIcon(tempInt, t.pkgTemp.valid, iconPx, lightTb,
                                               app->settings.colorByTemp, autoCol, rgb);
        if (next) {
            if (app->curIcon) DestroyIcon(app->curIcon);
            app->curIcon          = next;
            app->lastTrayIconMode = wantMode;
            app->lastTempInt      = tempInt;
            app->lastTempValid    = t.pkgTemp.valid;
            app->lastLightTaskbar = lightTb;
            app->lastColorByTemp  = app->settings.colorByTemp;
            app->lastTrayAuto     = autoCol;
            app->lastTrayRgb      = rgb;
            app->lastIconPx       = iconPx;
        }
    }

    auto activeM = turbox::ActiveModeFor(app->settings, t.onBattery);
    bool useBatt = t.onBattery && t.batteryRateValid && t.batteryRateW > 0.1;
    double heroW = useBatt ? t.batteryRateW : t.sysPowerW;
    bool heroOk  = useBatt || t.sysPowerValid;
    int hz       = app->display.CurrentHz();

    const bool isEn = turbox::IsEnglishLanguage(app->settings.langPref);
    wchar_t supplyStr[40]{};
    const wchar_t* supplyLabel = isEn
        ? (t.onBattery ? L"Battery" : (t.batteryPct >= 100 ? L"Full" : (t.charging ? L"Charging" : L"AC")))
        : (t.onBattery ? L"电池"    : (t.batteryPct >= 100 ? L"已充满" : (t.charging ? L"充电中" : L"插电")));
    if (t.batteryPct >= 0) {
        swprintf_s(supplyStr, L"%s %d%%", supplyLabel, t.batteryPct);
    } else {
        wcscpy_s(supplyStr, supplyLabel);
    }
    const wchar_t* stateLabel = app->settings.schedulerEnabled
        ? turbox::ModeName(activeM, isEn)
        : (isEn ? L"Paused" : L"已暂停");

    wchar_t tip[128]{};
    if (t.pkgTemp.valid) {
        wchar_t line2[64]{};
        if (t.pkgTemp.hasMinMax) {
            swprintf_s(line2, isEn ? L"Temp %.1f°C (L %.0f° / H %.0f°)" : L"温度 %.1f°C（低 %.0f° / 高 %.0f°）",
                       t.pkgTemp.current, t.pkgTemp.low, t.pkgTemp.high);
        } else {
            swprintf_s(line2, isEn ? L"Temp %.1f°C" : L"温度 %.1f°C", t.pkgTemp.current);
        }

        wchar_t line3[64]{};
        if (heroOk && t.cpuLoadValid) {
            swprintf_s(line3, isEn ? L"Power %.1f W · Load %.0f%% · %d Hz" : L"整机 %.1f W · 负载 %.0f%% · %d Hz", heroW, t.cpuTotalLoadPct, hz);
        } else if (heroOk) {
            swprintf_s(line3, isEn ? L"Power %.1f W · %d Hz" : L"整机 %.1f W · %d Hz", heroW, hz);
        } else if (t.cpuLoadValid) {
            swprintf_s(line3, isEn ? L"Load %.0f%% · %d Hz" : L"负载 %.0f%% · %d Hz", t.cpuTotalLoadPct, hz);
        } else {
            swprintf_s(line3, L"%d Hz", hz);
        }

        swprintf_s(tip, L"EchoTurboX · %s · %s\n%s\n%s", stateLabel, supplyStr, line2, line3);
    } else {
        swprintf_s(tip, isEn ? L"EchoTurboX · %s · %s\nReading sensors..." : L"EchoTurboX · %s · %s\n正在读取传感器...", stateLabel, supplyStr);
    }

    NOTIFYICONDATAW nid{};
    nid.cbSize           = sizeof(nid);
    nid.hWnd             = app->hwnd;
    nid.uID              = kTrayIconId;
    // Omit NIF_SHOWTIP under NOTIFYICON_VERSION_4 so Windows suppresses the plain gray text tooltip
    // and delivers native NIN_POPUPOPEN for our rich hover flyout instead.
    nid.uFlags           = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = kMsgTrayIcon;
    nid.hIcon            = app->curIcon;
    wcsncpy_s(nid.szTip, tip, _TRUNCATE);

    if (!app->trayAdded) {
        if (Shell_NotifyIconW(NIM_ADD, &nid)) {
            app->trayAdded = true;
            nid.uVersion   = NOTIFYICON_VERSION_4;
            Shell_NotifyIconW(NIM_SETVERSION, &nid);
        }
    } else {
        if (!Shell_NotifyIconW(NIM_MODIFY, &nid)) {
            app->trayAdded = false;
            if (Shell_NotifyIconW(NIM_ADD, &nid)) {
                app->trayAdded = true;
                nid.uVersion   = NOTIFYICON_VERSION_4;
                Shell_NotifyIconW(NIM_SETVERSION, &nid);
            }
        }
    }
}

void RemoveTrayIcon(AppState* app) {
    if (app->trayAdded) {
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd   = app->hwnd;
        nid.uID    = kTrayIconId;
        Shell_NotifyIconW(NIM_DELETE, &nid);
        app->trayAdded = false;
    }
    if (app->curIcon) {
        DestroyIcon(app->curIcon);
        app->curIcon = nullptr;
    }
}

void PushUiState(AppState* app) {
    app->uiHost.BroadcastStateJson(BuildStateJson(app));
}

void ApplyPolicyNow(AppState* app, bool forceDisplay = false, bool showToastOnFlip = false) {
    app->telemetry.Sample();
    const auto& t = app->telemetry.Snapshot();

    bool powerFlipped = app->hasLastPower && (app->lastOnBattery != t.onBattery);
    app->hasLastPower  = true;
    app->lastOnBattery = t.onBattery;

    app->scheduler.Tick(app->settings, t.onBattery);
    auto st = app->scheduler.GetStats();
    app->overlay.Update(app->settings, t.onBattery, st.heavyForeground, t.cpuTotalLoadPct, t.maxCoreLoadPct);
    app->display.Update(app->settings, t.onBattery, forceDisplay || powerFlipped);

    if (powerFlipped && showToastOnFlip && app->settings.powerToastEnabled && !app->screenBlanker.IsActive()) {
        const bool isEn = turbox::IsEnglishLanguage(app->settings.langPref);
        auto m = turbox::ActiveModeFor(app->settings, t.onBattery);
        int hz = app->display.CurrentHz();
        wchar_t buf[96]{};
        swprintf_s(buf, L"%s · %s · %d Hz",
                   isEn ? (t.onBattery ? L"On Battery" : L"AC Connected")
                        : (t.onBattery ? L"已切换至电池" : L"已接通电源"),
                   app->settings.schedulerEnabled
                        ? turbox::ModeName(m, isEn)
                        : (isEn ? L"Scheduler Paused" : L"调度已暂停"),
                   hz);
        app->powerToast.Show(!t.onBattery, buf, app->settings.themePref, app->settings.skinId, app->settings.uiStyle, isEn);
    }

    UpdateTrayIcon(app, false);
    PushUiState(app);
}

void ToggleScheduler(AppState* app) {
    // Contract Q1: Pause does NOT mutate saved AC/DC modes or toggles; restores runtime overrides cleanly
    app->settings.schedulerEnabled = !app->settings.schedulerEnabled;
    turbox::SaveSettings(app->settings);
    if (!app->settings.schedulerEnabled) {
        app->scheduler.RestoreAll();
        app->overlay.RestoreOriginal();
        app->display.RestoreOriginal();
    }
    ApplyPolicyNow(app, true, false);
}

void SetActiveSideMode(AppState* app, turbox::TurboMode next) {
    const auto& t = app->telemetry.Snapshot();
    if (t.onBattery) app->settings.dcMode = next;
    else             app->settings.acMode = next;
    turbox::SaveSettings(app->settings);
    ApplyPolicyNow(app, true, false);
}

void OpenColorWheelNearTray(AppState* app) {
    app->uiHost.HideFlyout();
    NOTIFYICONIDENTIFIER id{};
    id.cbSize = sizeof(id);
    id.hWnd   = app->hwnd;
    id.uID    = kTrayIconId;
    RECT trayRc{};
    const RECT* rcPtr = SUCCEEDED(Shell_NotifyIconGetRect(&id, &trayRc)) ? &trayRc : nullptr;
    const auto& t = app->telemetry.Snapshot();
    int curTemp = t.pkgTemp.valid ? static_cast<int>(std::round(t.pkgTemp.current)) : 42;
    app->colorWheel.Show(rcPtr, app->settings.trayCustomColorRgb, curTemp, app->settings.themePref, false, app->settings.skinId, app->settings.uiStyle, turbox::IsEnglishLanguage(app->settings.langPref));
}

void OpenColorWheelDockedToMain(AppState* app) {
    if (app->colorWheel.IsVisible()) {
        app->colorWheel.Hide();
        UpdateTrayIcon(app, true);
        return;
    }
    RECT mainRc{};
    const RECT* rcPtr = app->uiHost.GetMainWindowRect(mainRc) ? &mainRc : nullptr;
    const auto& t = app->telemetry.Snapshot();
    int curTemp = t.pkgTemp.valid ? static_cast<int>(std::round(t.pkgTemp.current)) : 42;
    app->colorWheel.Show(rcPtr, app->settings.trayCustomColorRgb, curTemp, app->settings.themePref, rcPtr != nullptr, app->settings.skinId, app->settings.uiStyle, turbox::IsEnglishLanguage(app->settings.langPref));
}

bool QueryTrayIconRect(AppState* app, RECT& outRc) {
    NOTIFYICONIDENTIFIER id{};
    id.cbSize = sizeof(id);
    id.hWnd   = app->hwnd;
    id.uID    = kTrayIconId;
    if (SUCCEEDED(Shell_NotifyIconGetRect(&id, &outRc)) && outRc.right > outRc.left && outRc.bottom > outRc.top) {
        app->lastTrayRect = outRc;
        return true;
    }
    if (app->lastTrayRect.right > app->lastTrayRect.left) {
        outRc = app->lastTrayRect;
        return true;
    }
    return false;
}

void DismissFlyoutNow(AppState* app) {
    KillTimer(app->hwnd, kTimerFlyoutHover);
    KillTimer(app->hwnd, kTimerHoverIntent);
    app->hoverIntentArmed    = false;
    app->hoverEnterTick      = 0;
    app->flyoutLeaveTick     = 0;
    app->cursorEnteredFlyout = false;
    app->uiHost.HideFlyout();
}

void ShowQuickBlankOverlayNow(AppState* app) {
    if (!app) return;
    DismissFlyoutNow(app);
    if (app->colorWheel.IsVisible()) {
        app->colorWheel.Hide();
        UpdateTrayIcon(app, true);
    }
    app->cameraOverlay.HideAll();
    app->screenBlanker.Show();
}

void TriggerQuickBlank(AppState* app) {
    if (!app) return;
    ShowQuickBlankOverlayNow(app);
}

void SendPrintScreenKey() {
    WORD sc = static_cast<WORD>(MapVirtualKeyW(VK_SNAPSHOT, MAPVK_VK_TO_VSC));
    if (sc == 0) sc = 0x37;
    INPUT in[2]{};
    in[0].type       = INPUT_KEYBOARD;
    in[0].ki.wVk     = VK_SNAPSHOT;
    in[0].ki.wScan   = sc;
    in[0].ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
    in[1].type       = INPUT_KEYBOARD;
    in[1].ki.wVk     = VK_SNAPSHOT;
    in[1].ki.wScan   = sc;
    in[1].ki.dwFlags = KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
}

void SendSnippingShortcut() {
    INPUT in[6]{};
    auto setKey = [](INPUT& x, WORD vk, bool up, bool ext) {
        x.type       = INPUT_KEYBOARD;
        x.ki.wVk     = vk;
        x.ki.wScan   = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
        x.ki.dwFlags = (ext ? KEYEVENTF_EXTENDEDKEY : 0u) | (up ? KEYEVENTF_KEYUP : 0u);
    };
    setKey(in[0], VK_LWIN,   false, true);
    setKey(in[1], VK_LSHIFT, false, false);
    setKey(in[2], 'S',       false, false);
    setKey(in[3], 'S',       true,  false);
    setKey(in[4], VK_LSHIFT, true,  false);
    setKey(in[5], VK_LWIN,   true,  true);
    SendInput(6, in, sizeof(INPUT));
}

void ShowTrayFlyoutOnHover(AppState* app) {
    ULONGLONG now = GetTickCount64();
    if (app->menuOpen || app->screenBlanker.IsActive() || now < app->suppressHoverUntilTick) return;

    KillTimer(app->hwnd, kTimerHoverIntent);
    app->hoverIntentArmed    = false;
    app->hoverEnterTick      = 0;
    app->flyoutLeaveTick     = 0;
    app->cursorEnteredFlyout = false;

    RECT trayRc{};
    const RECT* rcPtr = QueryTrayIconRect(app, trayRc) ? &trayRc : nullptr;
    app->lastFlyoutTick = now;
    app->uiHost.SetFlyoutWarmExpanded(app->settings.warmEnabled);
    PushUiState(app);
    // Non-activating show so hovering over the tray never steals focus from the user's active window
    app->uiHost.ShowFlyoutNearTray(rcPtr, app->settings.themePref, app->settings.skinId, app->settings.uiStyle, false);
    SetTimer(app->hwnd, kTimerFlyoutHover, 60, nullptr);
}

void ArmHoverIntent(AppState* app) {
    ULONGLONG now = GetTickCount64();
    if (app->hoverIntentArmed || app->menuOpen || app->screenBlanker.IsActive() || app->uiHost.IsFlyoutVisible() || now < app->suppressHoverUntilTick) {
        return;
    }
    app->hoverIntentArmed = true;
    app->hoverEnterTick   = now;
    // Push fresh state into the pre-warmed hidden flyout 700ms ahead so reveal is 0ms with zero white flash
    app->uiHost.SetFlyoutWarmExpanded(app->settings.warmEnabled);
    app->uiHost.PrepareFlyout(BuildStateJson(app), app->settings.themePref, app->settings.skinId, app->settings.uiStyle);
    // Poll every 50ms to verify continuous unbroken presence strictly inside exact tray icon bounds
    SetTimer(app->hwnd, kTimerHoverIntent, 50, nullptr);
}

void CheckFlyoutHoverWatchdog(AppState* app) {
    if (!app->uiHost.IsFlyoutVisible() && !app->uiHost.IsFlyoutPendingShow()) {
        KillTimer(app->hwnd, kTimerFlyoutHover);
        app->flyoutLeaveTick     = 0;
        app->cursorEnteredFlyout = false;
        return;
    }

    POINT pt{};
    if (!GetCursorPos(&pt)) return;

    RECT flyRc{};
    bool hasFly  = app->uiHost.GetFlyoutRect(flyRc);
    RECT trayRc{};
    bool hasTray = QueryTrayIconRect(app, trayRc);

    bool insideSafe = false;
    if (hasFly) {
        RECT padFly = flyRc;
        InflateRect(&padFly, 6, 6);
        if (PtInRect(&padFly, pt)) {
            insideSafe = true;
            app->cursorEnteredFlyout = true;
        }
    }
    if (!insideSafe && hasTray) {
        // Strict horizontal bounds so sliding onto adjacent '^' chevron never pins flyout open
        if (PtInRect(&trayRc, pt)) insideSafe = true;
    }
    if (!insideSafe && hasFly && hasTray) {
        // Corridor strictly ABOVE the taskbar (between tray icon top and flyout bottom), never covering adjacent tray icons
        RECT bridge{};
        bridge.left   = std::min(flyRc.left, trayRc.left);
        bridge.right  = std::max(flyRc.right, trayRc.right);
        bridge.top    = flyRc.bottom - 4;
        bridge.bottom = trayRc.top + 2;
        if (bridge.bottom > bridge.top && PtInRect(&bridge, pt)) insideSafe = true;
    }

    if (insideSafe) {
        app->flyoutLeaveTick = 0;
    } else {
        ULONGLONG now = GetTickCount64();
        ULONGLONG limit = app->cursorEnteredFlyout ? kFlyoutEnteredDismissMs : kFlyoutQuickDismissMs;
        if (app->flyoutLeaveTick == 0) {
            app->flyoutLeaveTick = now;
        } else if (now - app->flyoutLeaveTick >= limit) {
            DismissFlyoutNow(app);
        }
    }
}

void OpenMainFromTrayClick(AppState* app) {
    app->suppressHoverUntilTick = GetTickCount64() + 800;
    DismissFlyoutNow(app);
    app->uiHost.ShowMainWindow(app->settings.themePref, app->settings.skinId, app->settings.uiStyle);
    PushUiState(app);
}

void ExecuteHonorFnKeyAction(AppState* app, turbox::HonorFnKey key) {
    if (!app || !app->settings.fnKeysEnabled) return;
    turbox::FnKeyAction act = (key == turbox::HonorFnKey::F10) ? app->settings.fnF10Action
                            : (key == turbox::HonorFnKey::F11) ? app->settings.fnF11Action
                                                               : app->settings.fnF12Action;
    if (act == turbox::FnKeyAction::Off) return;

    if (app->screenBlanker.IsActive()) {
        if (act == turbox::FnKeyAction::QuickBlank) {
            app->screenBlanker.Hide();
        }
        return;
    }

    switch (act) {
    case turbox::FnKeyAction::OpenMain:
        if (app->uiHost.IsMainWindowForeground()) {
            if (app->colorWheel.IsVisible()) { app->colorWheel.Hide(); UpdateTrayIcon(app, true); }
            app->uiHost.HideMainWindowToTray();
        } else {
            OpenMainFromTrayClick(app);
        }
        break;
    case turbox::FnKeyAction::QuickBlank:
        ShowQuickBlankOverlayNow(app);
        break;
    case turbox::FnKeyAction::ToggleHdr: {
        bool hdrSup = false, hdrOn = false;
        if (app->display.QueryHdrState(hdrSup, hdrOn) && hdrSup) {
            app->display.SetHdrEnabled(!hdrOn);
            PushUiState(app);
        }
        break;
    }
    case turbox::FnKeyAction::ToggleWarm: {
        app->settings.warmEnabled = !app->settings.warmEnabled;
        app->warmFilter.Apply(app->settings.warmEnabled, app->settings.warmStrength, app->settings.warmTint);
        app->uiHost.SetFlyoutWarmExpanded(app->settings.warmEnabled);
        turbox::SaveSettings(app->settings);
        PushUiState(app);
        break;
    }
    case turbox::FnKeyAction::TaskMgr:
        ShellExecuteW(nullptr, L"open", L"taskmgr.exe", nullptr, nullptr, SW_SHOWNORMAL);
        break;
    case turbox::FnKeyAction::PrintScreen:
        SendPrintScreenKey();
        break;
    case turbox::FnKeyAction::Snipping:
        SendSnippingShortcut();
        break;
    case turbox::FnKeyAction::Off:
    default:
        break;
    }
}

void ShowTrayContextMenu(AppState* app) {
    if (app->menuOpen) return;
    app->menuOpen = true;
    DismissFlyoutNow(app);

    HMENU menu = CreatePopupMenu();
    if (!menu) { app->menuOpen = false; return; }

    const auto& t = app->telemetry.Snapshot();
    auto activeM  = turbox::ActiveModeFor(app->settings, t.onBattery);

    const bool isEn = turbox::IsEnglishLanguage(app->settings.langPref);
    bool hdrSup = false, hdrOn = false;
    app->display.QueryHdrState(hdrSup, hdrOn);

    AppendMenuW(menu, MF_STRING, kCmdOpenMain, isEn ? L"Open EchoTurboX" : L"打开主窗口");
    SetMenuDefaultItem(menu, kCmdOpenMain, FALSE);
    {
        std::wstring blankLabel = isEn ? L"Blank Screen" : L"一键息屏";
        if (app->settings.quickBlankHotkeyVk != 0 && app->settings.quickBlankHotkeyMods != 0) {
            blankLabel += L"\t";
            blankLabel += turbox::FormatHotkeyLabel(app->settings.quickBlankHotkeyMods, app->settings.quickBlankHotkeyVk, true, isEn);
        }
        AppendMenuW(menu, MF_STRING, kCmdQuickBlank, blankLabel.c_str());
    }
    if (hdrSup) {
        AppendMenuW(menu, MF_STRING | (hdrOn ? MF_CHECKED : 0), kCmdToggleHdr, isEn ? L"HDR Display" : L"HDR 显示");
    }
    AppendMenuW(menu, MF_STRING | (app->settings.warmEnabled ? MF_CHECKED : 0), kCmdToggleWarm,
                isEn ? L"Warm Eye Care" : L"暖色护眼");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (activeM == turbox::TurboMode::Quiet   ? MF_CHECKED : 0), kCmdModeQuiet,   turbox::ModeName(turbox::TurboMode::Quiet, isEn));
    AppendMenuW(menu, MF_STRING | (activeM == turbox::TurboMode::Balance ? MF_CHECKED : 0), kCmdModeBalance, turbox::ModeName(turbox::TurboMode::Balance, isEn));
    AppendMenuW(menu, MF_STRING | (activeM == turbox::TurboMode::Perf    ? MF_CHECKED : 0), kCmdModePerf,    turbox::ModeName(turbox::TurboMode::Perf, isEn));
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    const bool isAppIconMode = (app->settings.trayIconMode == turbox::TrayIconMode::AppIcon);
    AppendMenuW(menu, MF_STRING | (isAppIconMode ? MF_GRAYED : 0), kCmdPickColor, isEn ? L"Custom Tray Color..." : L"自定义托盘颜色...");
    AppendMenuW(menu, MF_STRING, kCmdResetMinMax, isEn ? L"Reset Min / Max Temp" : L"重置最高 / 最低温度");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdPauseResume,
                app->settings.schedulerEnabled
                    ? (isEn ? L"Pause Scheduler"  : L"暂停调度")
                    : (isEn ? L"Resume Scheduler" : L"恢复调度"));
    AppendMenuW(menu, MF_STRING, kCmdExit,        isEn ? L"Exit EchoTurboX" : L"退出 EchoTurboX");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(app->hwnd);
    UINT cmd = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, app->hwnd, nullptr);
    PostMessageW(app->hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
    app->menuOpen = false;

    switch (cmd) {
    case kCmdOpenMain:
        app->uiHost.ShowMainWindow(app->settings.themePref, app->settings.skinId, app->settings.uiStyle);
        PushUiState(app);
        break;
    case kCmdQuickBlank:
        TriggerQuickBlank(app);
        break;
    case kCmdToggleHdr:
        app->display.SetHdrEnabled(!hdrOn);
        PushUiState(app);
        break;
    case kCmdToggleWarm:
        app->settings.warmEnabled = !app->settings.warmEnabled;
        app->warmFilter.Apply(app->settings.warmEnabled, app->settings.warmStrength, app->settings.warmTint);
        app->uiHost.SetFlyoutWarmExpanded(app->settings.warmEnabled);
        turbox::SaveSettings(app->settings);
        PushUiState(app);
        break;
    case kCmdModeQuiet:   SetActiveSideMode(app, turbox::TurboMode::Quiet);   break;
    case kCmdModeBalance: SetActiveSideMode(app, turbox::TurboMode::Balance); break;
    case kCmdModePerf:    SetActiveSideMode(app, turbox::TurboMode::Perf);    break;
    case kCmdPickColor:
        if (app->settings.trayIconMode != turbox::TrayIconMode::AppIcon) {
            OpenColorWheelNearTray(app);
        }
        break;
    case kCmdResetMinMax:
        app->telemetry.ResetMinMax();
        PushUiState(app);
        break;
    case kCmdPauseResume: ToggleScheduler(app); break;
    case kCmdExit:        DestroyWindow(app->hwnd); break;
    default:              break;
    }
}

void LaunchElevatedWmiHelper(AppState* app, bool grant) {
    if (!app || !app->hwnd) return;
    if (app->hwAuthBusy.exchange(true, std::memory_order_acq_rel)) return;

    wchar_t exePath[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) == 0) {
        app->hwAuthBusy.store(false, std::memory_order_release);
        return;
    }

    std::wstring params;
    if (grant) {
        std::wstring sid = turbox::HonorWmiHardware::GetCurrentUserSidString();
        if (sid.empty()) {
            app->hwAuthBusy.store(false, std::memory_order_release);
            return;
        }
        params = L"--grant-wmi-acl " + sid;
    } else {
        params = L"--revoke-wmi-acl";
    }

    SHELLEXECUTEINFOW sei{};
    sei.cbSize       = sizeof(sei);
    sei.fMask        = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    sei.hwnd         = app->hwnd;
    sei.lpVerb       = L"runas";
    sei.lpFile       = exePath;
    sei.lpParameters = params.c_str();
    sei.nShow        = SW_HIDE;

    if (!ShellExecuteExW(&sei) || !sei.hProcess) {
        app->hwAuthBusy.store(false, std::memory_order_release);
        PostMessageW(app->hwnd, kMsgHwAuthDone, 0, 0);
        return;
    }

    HWND hostHwnd = app->hwnd;
    HANDLE hProc  = sei.hProcess;
    std::thread([hostHwnd, hProc]() {
        WaitForSingleObject(hProc, 30000);
        DWORD exitCode = 1;
        GetExitCodeProcess(hProc, &exitCode);
        CloseHandle(hProc);
        PostMessageW(hostHwnd, kMsgHwAuthDone, exitCode == 0 ? 1 : 0, 0);
    }).detach();
}

void HandleWebUiMessage(AppState* app, const std::wstring& json) {
    std::wstring cmd = JsonGetString(json, L"cmd");
    if (cmd.empty()) return;

    const auto& t = app->telemetry.Snapshot();

    if (cmd == L"minimizeWindow") {
        if (app->colorWheel.IsVisible()) { app->colorWheel.Hide(); UpdateTrayIcon(app, true); }
        app->uiHost.MinimizeMainWindow();
    } else if (cmd == L"closeToTray") {
        if (app->colorWheel.IsVisible()) { app->colorWheel.Hide(); UpdateTrayIcon(app, true); }
        app->uiHost.HideMainWindowToTray();
    } else if (cmd == L"openMainWindow") {
        app->suppressHoverUntilTick = GetTickCount64() + 800;
        DismissFlyoutNow(app);
        app->uiHost.ShowMainWindow(app->settings.themePref, app->settings.skinId, app->settings.uiStyle);
        PushUiState(app);
    } else if (cmd == L"hideFlyout") {
        DismissFlyoutNow(app);
    } else if (cmd == L"setMode") {
        SetActiveSideMode(app, ParseModeKey(JsonGetString(json, L"value")));
    } else if (cmd == L"setAcMode") {
        app->settings.acMode = ParseModeKey(JsonGetString(json, L"value"));
        turbox::SaveSettings(app->settings);
        ApplyPolicyNow(app, !t.onBattery, false);
    } else if (cmd == L"setDcMode") {
        app->settings.dcMode = ParseModeKey(JsonGetString(json, L"value"));
        turbox::SaveSettings(app->settings);
        ApplyPolicyNow(app, t.onBattery, false);
    } else if (cmd == L"toggleScheduler") {
        ToggleScheduler(app);
    } else if (cmd == L"setAuto60") {
        app->settings.auto60OnBattery = JsonGetBool(json, L"value", app->settings.auto60OnBattery);
        turbox::SaveSettings(app->settings);
        app->display.OnAuto60Toggled(app->settings, t.onBattery);
        UpdateTrayIcon(app, false);
        PushUiState(app);
    } else if (cmd == L"setManualHz") {
        int hz = JsonGetInt(json, L"value", 120);
        app->display.SetManualHz(hz);
        UpdateTrayIcon(app, false);
        PushUiState(app);
    } else if (cmd == L"setHdrEnabled") {
        bool wantHdr = JsonGetBool(json, L"value", false);
        app->display.SetHdrEnabled(wantHdr);
        PushUiState(app);
    } else if (cmd == L"setTouchpadGestures") {
        app->settings.touchpadGesturesEnabled = JsonGetBool(json, L"value", app->settings.touchpadGesturesEnabled);
        turbox::SaveSettings(app->settings);
        SyncTouchpadEngine(app);
        PushUiState(app);
    } else if (cmd == L"setEdgeGesture") {
        app->settings.edgeGesture = JsonGetBool(json, L"value", app->settings.edgeGesture);
        turbox::SaveSettings(app->settings);
        SyncTouchpadEngine(app);
        PushUiState(app);
    } else if (cmd == L"setPressSensitivity") {
        int val = std::clamp(JsonGetInt(json, L"value", app->settings.pressSensitivity), 0, 1);
        app->settings.pressSensitivity = val;
        turbox::SaveSettings(app->settings);
        if (app->hwSyncMode) {
            app->col05.ApplyPressSensitivity(val);
        }
        PushUiState(app);
    } else if (cmd == L"setHapticLevel") {
        int val = std::clamp(JsonGetInt(json, L"value", app->settings.hapticLevel), 0, 2);
        app->settings.hapticLevel = val;
        turbox::SaveSettings(app->settings);
        if (app->hwSyncMode) {
            app->col05.ApplyHapticLevel(val);
        }
        PushUiState(app);
    } else if (cmd == L"setCornerLeftMinimize") {
        app->settings.cornerLeftMinimize = JsonGetBool(json, L"value", app->settings.cornerLeftMinimize);
        turbox::SaveSettings(app->settings);
        SyncTouchpadEngine(app);
        PushUiState(app);
    } else if (cmd == L"setCornerRightClose") {
        app->settings.cornerRightClose = JsonGetBool(json, L"value", app->settings.cornerRightClose);
        turbox::SaveSettings(app->settings);
        SyncTouchpadEngine(app);
        PushUiState(app);
    } else if (cmd == L"setCameraHints") {
        app->settings.cameraHints = JsonGetBool(json, L"value", app->settings.cameraHints);
        turbox::SaveSettings(app->settings);
        if (!app->settings.cameraHints) {
            app->cameraOverlay.HideAll();
        }
        PushUiState(app);
    } else if (cmd == L"previewCameraHint") {
        if (app->settings.cameraHints && !app->screenBlanker.IsActive()) {
            const bool isEn = turbox::IsEnglishLanguage(app->settings.langPref);
            std::wstring v = JsonGetString(json, L"value");
            if (v == L"ejected")       app->cameraOverlay.Trigger(turbox::CameraEvent::Ejected,  app->settings.themePref, true, isEn);
            else if (v == L"front")    app->cameraOverlay.Trigger(turbox::CameraEvent::Front,    app->settings.themePref, true, isEn);
            else if (v == L"rear")     app->cameraOverlay.Trigger(turbox::CameraEvent::Rear,     app->settings.themePref, true, isEn);
            else if (v == L"detached") app->cameraOverlay.Trigger(turbox::CameraEvent::Detached, app->settings.themePref, true, isEn);
            else if (v == L"stored")   app->cameraOverlay.Trigger(turbox::CameraEvent::Stored,   app->settings.themePref, true, isEn);
        }
    } else if (cmd == L"setWarmEnabled") {
        app->settings.warmEnabled = JsonGetBool(json, L"value", app->settings.warmEnabled);
        app->warmFilter.Apply(app->settings.warmEnabled, app->settings.warmStrength, app->settings.warmTint);
        app->uiHost.SetFlyoutWarmExpanded(app->settings.warmEnabled);
        turbox::SaveSettings(app->settings);
        PushUiState(app);
    } else if (cmd == L"setWarmStrength") {
        const int val = std::clamp(JsonGetInt(json, L"value", app->settings.warmStrength), 1, 100);
        app->settings.warmStrength = val;
        if (app->settings.warmEnabled) {
            app->warmFilter.Apply(true, val, app->settings.warmTint);
        }
        turbox::SaveSettings(app->settings);
        PushUiState(app);
    } else if (cmd == L"setWarmTint") {
        const int val = std::clamp(JsonGetInt(json, L"value", app->settings.warmTint), -20, 20);
        app->settings.warmTint = val;
        if (app->settings.warmEnabled) {
            app->warmFilter.Apply(true, app->settings.warmStrength, val);
        }
        turbox::SaveSettings(app->settings);
        PushUiState(app);
    } else if (cmd == L"beginHotkeyRecord") {
        UnregisterHotKey(app->hwnd, kHotkeyQuickBlank);
    } else if (cmd == L"endHotkeyRecord") {
        SyncQuickBlankHotkey(app);
        PushUiState(app);
    } else if (cmd == L"setQuickBlankHotkey") {
        uint32_t mods = static_cast<uint32_t>(JsonGetInt(json, L"mods", 0)) & (MOD_ALT | MOD_CONTROL | MOD_SHIFT | MOD_WIN);
        uint32_t vk   = static_cast<uint32_t>(JsonGetInt(json, L"vk",   0)) & 0xFFu;
        if (vk == 0) {
            app->settings.quickBlankHotkeyMods = 0;
            app->settings.quickBlankHotkeyVk   = 0;
            turbox::SaveSettings(app->settings);
            SyncQuickBlankHotkey(app);
        } else if (mods != 0 && vk >= 0x08u && vk <= 0xFEu && !IsModifierOnlyVk(vk)) {
            UnregisterHotKey(app->hwnd, kHotkeyQuickBlank);
            const bool testOk = RegisterHotKey(app->hwnd, kHotkeyQuickBlank, mods | MOD_NOREPEAT, vk) != FALSE;
            if (testOk) {
                app->settings.quickBlankHotkeyMods = mods;
                app->settings.quickBlankHotkeyVk   = vk;
                turbox::SaveSettings(app->settings);
                app->quickBlankHotkeyRegistered = true;
                app->quickBlankHotkeyConflict   = false;
                app->quickBlankConflictText.clear();
            } else {
                // Keep previous working hotkey registered while surfacing the exact conflict to UI
                SyncQuickBlankHotkey(app);
                app->quickBlankHotkeyConflict = true;
                app->quickBlankConflictText   = turbox::FormatHotkeyLabel(mods, vk, false, turbox::IsEnglishLanguage(app->settings.langPref));
            }
        }
        PushUiState(app);
    } else if (cmd == L"triggerQuickBlank") {
        TriggerQuickBlank(app);
    } else if (cmd == L"setFnKeysEnabled") {
        app->settings.fnKeysEnabled = JsonGetBool(json, L"value", app->settings.fnKeysEnabled);
        turbox::SaveSettings(app->settings);
        PushUiState(app);
    } else if (cmd == L"setFnKeyAction") {
        std::wstring k = JsonGetString(json, L"key");
        std::wstring v = JsonGetString(json, L"value");
        if (k == L"f10") {
            app->settings.fnF10Action = turbox::ParseFnKeyAction(v, app->settings.fnF10Action);
        } else if (k == L"f11") {
            app->settings.fnF11Action = turbox::ParseFnKeyAction(v, app->settings.fnF11Action);
        } else if (k == L"f12") {
            app->settings.fnF12Action = turbox::ParseFnKeyAction(v, app->settings.fnF12Action);
        }
        turbox::SaveSettings(app->settings);
        PushUiState(app);
    } else if (cmd == L"setBrightness") {
        int val = std::clamp(JsonGetInt(json, L"value", 50), 0, 100);
        app->brightness.SetLevel(val);
        app->edgeHud.ShowValue(turbox::EdgeHudKind::Brightness, val, app->settings.themePref, app->settings.skinId, app->settings.uiStyle);
    } else if (cmd == L"setVolume") {
        int val = std::clamp(JsonGetInt(json, L"value", 50), 0, 100);
        if (app->volume.SetLevel(val)) {
            app->edgeHud.ShowValue(turbox::EdgeHudKind::Volume, val, app->settings.themePref, app->settings.skinId, app->settings.uiStyle);
        }
    } else if (cmd == L"setAppearance") {
        // Atomic skin + themePref + uiStyle + olivePrevThemePref update (single SaveSettings & single DWM refresh)
        std::wstring sk = JsonGetString(json, L"skin");
        if (!sk.empty()) app->settings.skinId = turbox::ParseSkinKey(sk);
        std::wstring tp = JsonGetString(json, L"themePref");
        if (!tp.empty()) app->settings.themePref = turbox::ParseThemePrefKey(tp, app->settings.themePref);
        std::wstring st = JsonGetString(json, L"uiStyle");
        if (!st.empty()) app->settings.uiStyle = turbox::ParseUiStyleKey(st);
        if (json.find(L"\"olivePrevThemePref\"") != std::wstring::npos) {
            std::wstring op = JsonGetString(json, L"olivePrevThemePref");
            if (op == L"system")     app->settings.olivePrevThemePref = 0;
            else if (op == L"light") app->settings.olivePrevThemePref = 1;
            else if (op == L"dark")  app->settings.olivePrevThemePref = 2;
            else                     app->settings.olivePrevThemePref = -1;
        }
        turbox::SaveSettings(app->settings);
        app->uiHost.UpdateAppearance(app->settings.themePref, app->settings.skinId, app->settings.uiStyle);
        PushUiState(app);
    } else if (cmd == L"setUiStyle") {
        app->settings.uiStyle = turbox::ParseUiStyleKey(JsonGetString(json, L"value"));
        turbox::SaveSettings(app->settings);
        app->uiHost.UpdateAppearance(app->settings.themePref, app->settings.skinId, app->settings.uiStyle);
        PushUiState(app);
    } else if (cmd == L"setLanguage") {
        app->settings.langPref = turbox::ParseLangKey(JsonGetString(json, L"value"));
        turbox::SaveSettings(app->settings);
        const bool isEn = turbox::IsEnglishLanguage(app->settings.langPref);
        app->cameraOverlay.SetLanguage(isEn);
        app->colorWheel.SetLanguage(isEn);
        UpdateTrayIcon(app, false);
        PushUiState(app);
    } else if (cmd == L"setThemePref") {
        app->settings.themePref = turbox::ParseThemePrefKey(JsonGetString(json, L"value"), app->settings.themePref);
        app->settings.olivePrevThemePref = -1;
        turbox::SaveSettings(app->settings);
        app->uiHost.UpdateAppearance(app->settings.themePref, app->settings.skinId, app->settings.uiStyle);
        PushUiState(app);
    } else if (cmd == L"setSkin") {
        app->settings.skinId = turbox::ParseSkinKey(JsonGetString(json, L"value"));
        turbox::SaveSettings(app->settings);
        app->uiHost.UpdateAppearance(app->settings.themePref, app->settings.skinId, app->settings.uiStyle);
        PushUiState(app);
    } else if (cmd == L"setCpuBadge") {
        app->settings.cpuBadgeId = std::clamp(JsonGetInt(json, L"value", 0), 0, 2);
        turbox::SaveSettings(app->settings);
        PushUiState(app);
    } else if (cmd == L"setTrayIconMode") {
        app->settings.trayIconMode = turbox::ParseTrayIconMode(JsonGetString(json, L"value"));
        if (app->settings.trayIconMode == turbox::TrayIconMode::AppIcon && app->colorWheel.IsVisible()) {
            app->colorWheel.Hide();
        }
        turbox::SaveSettings(app->settings);
        UpdateTrayIcon(app, true);
        PushUiState(app);
    } else if (cmd == L"openColorWheel") {
        if (app->settings.trayIconMode != turbox::TrayIconMode::AppIcon) {
            OpenColorWheelDockedToMain(app);
        }
    } else if (cmd == L"closeColorWheel") {
        if (app->colorWheel.IsVisible()) {
            app->colorWheel.Hide();
            UpdateTrayIcon(app, true);
        }
    } else if (cmd == L"setTrayColorAuto") {
        if (app->settings.trayIconMode == turbox::TrayIconMode::AppIcon) return;
        if (app->colorWheel.IsVisible()) { app->colorWheel.Hide(); }
        app->settings.trayColorAuto = JsonGetBool(json, L"value", true);
        turbox::SaveSettings(app->settings);
        UpdateTrayIcon(app, true);
        PushUiState(app);
    } else if (cmd == L"setTrayCustomColor") {
        if (app->settings.trayIconMode == turbox::TrayIconMode::AppIcon) return;
        app->settings.trayCustomColorRgb = HexToRgb(JsonGetString(json, L"value"), app->settings.trayCustomColorRgb);
        app->settings.trayColorAuto      = false;
        turbox::SaveSettings(app->settings);
        UpdateTrayIcon(app, true);
        PushUiState(app);
    } else if (cmd == L"setColorByTemp") {
        if (app->settings.trayIconMode == turbox::TrayIconMode::AppIcon) return;
        app->settings.colorByTemp = JsonGetBool(json, L"value", true);
        turbox::SaveSettings(app->settings);
        UpdateTrayIcon(app, true);
        PushUiState(app);
    } else if (cmd == L"openStartupFolder") {
        turbox::OpenStartupFolder();
        PushUiState(app);
    } else if (cmd == L"setPowerToast") {
        app->settings.powerToastEnabled = JsonGetBool(json, L"value", true);
        turbox::SaveSettings(app->settings);
        PushUiState(app);
    } else if (cmd == L"resetMinMax") {
        app->telemetry.ResetMinMax();
        PushUiState(app);
    } else if (cmd == L"authorizeHardware") {
        LaunchElevatedWmiHelper(app, true);
    } else if (cmd == L"revokeHardware") {
        LaunchElevatedWmiHelper(app, false);
    } else if (cmd == L"setBatteryGuardMode") {
        std::wstring modeKey = JsonGetString(json, L"value");
        if (!modeKey.empty()) {
            app->telemetry.SetBatteryGuardMode(modeKey);
            UpdateTrayIcon(app, false);
            PushUiState(app);
        }
    } else if (cmd == L"setBatteryChargeOnce") {
        bool en = JsonGetBool(json, L"value", false);
        app->telemetry.SetBatteryChargeOnce(en);
        UpdateTrayIcon(app, false);
        PushUiState(app);
    } else if (cmd == L"openAboutLink") {
        std::wstring key = JsonGetString(json, L"value");
        const wchar_t* url = nullptr;
        if (key == L"repo") {
            url = L"https://github.com/echoextension/EchoTurboX";
        } else if (key == L"issues") {
            url = L"https://github.com/echoextension/EchoTurboX/issues";
        } else if (key == L"releases") {
            url = L"https://github.com/echoextension/EchoTurboX/releases";
        } else if (key == L"readme") {
            url = turbox::IsEnglishLanguage(app->settings.langPref)
                ? L"https://github.com/echoextension/EchoTurboX/blob/main/README.md"
                : L"https://github.com/echoextension/EchoTurboX/blob/main/README_zh-CN.md";
        }
        if (url) {
            ShellExecuteW(nullptr, L"open", url, nullptr, nullptr, SW_SHOWNORMAL);
        }
    }
}

void CALLBACK ForegroundHookProc(HWINEVENTHOOK, DWORD, HWND fgHwnd, LONG, LONG, DWORD, DWORD) {
    if (g_app && fgHwnd) {
        g_app->scheduler.OnForegroundChanged(fgHwnd);
        if (g_app->settings.schedulerEnabled) {
            auto st = g_app->scheduler.GetStats();
            const auto& t = g_app->telemetry.Snapshot();
            g_app->overlay.Update(g_app->settings, t.onBattery, st.heavyForeground, t.cpuTotalLoadPct, t.maxCoreLoadPct);
        }
    }
}

LRESULT CALLBACK HostWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* app = reinterpret_cast<AppState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (!app) return DefWindowProcW(hwnd, msg, wp, lp);

    if (msg == g_msgTaskbarCreated && g_msgTaskbarCreated != 0) {
        app->trayAdded = false;
        UpdateTrayIcon(app, true);
        return 0;
    }
    if (msg == g_msgWakeUp && g_msgWakeUp != 0) {
        app->uiHost.ShowMainWindow(app->settings.themePref, app->settings.skinId, app->settings.uiStyle);
        PushUiState(app);
        return 0;
    }

    switch (msg) {
    case WM_INPUT:
        app->touchpad.HandleRawInput(reinterpret_cast<HRAWINPUT>(lp));
        return 0;

    case kMsgHardwareTick: {
        if (!app->settings.touchpadGesturesEnabled || !app->settings.edgeGesture || app->screenBlanker.IsActive()) return 0;
        auto edge = static_cast<turbox::HardwareEdge>(wp);
        bool up   = (lp != 0);
        app->touchpad.NotifyHardwareTick(edge == turbox::HardwareEdge::Left ? turbox::EdgeSide::Left : turbox::EdgeSide::Right);
        int delta = up ? turbox::kStepPercent : -turbox::kStepPercent;
        if (edge == turbox::HardwareEdge::Left) {
            int val = app->brightness.StepBy(delta);
            if (val >= 0) {
                app->edgeHud.ShowValue(turbox::EdgeHudKind::Brightness, val, app->settings.themePref, app->settings.skinId, app->settings.uiStyle);
                if (app->uiHost.IsMainWindowVisible()) {
                    wchar_t msgBuf[64]{};
                    swprintf_s(msgBuf, L"{\"type\":\"hw\",\"kind\":\"brightness\",\"value\":%d}", val);
                    app->uiHost.PostMainWindowJson(msgBuf);
                }
            }
        } else {
            int val = app->volume.StepBy(delta);
            if (val >= 0) {
                app->edgeHud.ShowValue(turbox::EdgeHudKind::Volume, val, app->settings.themePref, app->settings.skinId, app->settings.uiStyle);
                if (app->uiHost.IsMainWindowVisible()) {
                    wchar_t msgBuf[64]{};
                    swprintf_s(msgBuf, L"{\"type\":\"hw\",\"kind\":\"volume\",\"value\":%d}", val);
                    app->uiHost.PostMainWindowJson(msgBuf);
                }
            }
        }
        return 0;
    }

    case kMsgCornerAction:
        ExecuteCornerWindowAction(app, static_cast<turbox::CornerAction>(wp));
        return 0;

    case kMsgHonorFnKey:
        ExecuteHonorFnKeyAction(app, static_cast<turbox::HonorFnKey>(wp));
        return 0;

    case kMsgHwAuthDone:
        app->hwAuthBusy.store(false, std::memory_order_release);
        app->telemetry.RefreshHonorWmiAuth();
        UpdateTrayIcon(app, false);
        PushUiState(app);
        return 0;

    case WM_HOTKEY:
        if (static_cast<int>(wp) == kHotkeyQuickBlank) {
            TriggerQuickBlank(app);
        }
        return 0;

    case kMsgCameraEvent: {
        if (app->settings.cameraHints && !app->screenBlanker.IsActive()) {
            auto ev = static_cast<turbox::CameraEvent>(wp);
            app->cameraOverlay.Trigger(ev, app->settings.themePref, false, turbox::IsEnglishLanguage(app->settings.langPref));
        }
        return 0;
    }

    case WM_DEVICECHANGE:
        SetTimer(hwnd, kTimerCamUsbCheck, 80, nullptr);
        return TRUE;

    case WM_POWERBROADCAST:
        if (wp == PBT_APMPOWERSTATUSCHANGE) {
            ApplyPolicyNow(app, true, true);
        } else if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) {
            app->warmFilter.RefreshIfActive();
            SetTimer(hwnd, kTimerWakeHaptic, 1500, nullptr);
        }
        return TRUE;

    case WM_SETTINGCHANGE:
    case WM_DISPLAYCHANGE:
    case WM_DPICHANGED:
        if (msg == WM_DISPLAYCHANGE) {
            app->display.OnDisplayTopologyChanged();
            app->screenBlanker.OnDisplayChange();
            app->warmFilter.RefreshIfActive();
        }
        app->uiHost.UpdateAppearance(app->settings.themePref, app->settings.skinId, app->settings.uiStyle);
        UpdateTrayIcon(app, true);
        PushUiState(app);
        return 0;

    case WM_TIMER:
        if (wp == kTimerFastInit) {
            KillTimer(hwnd, kTimerFastInit);
            ApplyPolicyNow(app, true, false);
        } else if (wp == kTimerTelemetry) {
            ApplyPolicyNow(app, false, true);
        } else if (wp == kTimerWatchdog) {
            app->touchpad.OnWatchdogTick();
        } else if (wp == kTimerWakeHaptic) {
            KillTimer(hwnd, kTimerWakeHaptic);
            app->warmFilter.RefreshIfActive();
            if (app->hwSyncMode) {
                app->col05.ApplyAllSettings(app->settings.pressSensitivity, app->settings.hapticLevel);
            }
        } else if (wp == kTimerFlyoutHover) {
            CheckFlyoutHoverWatchdog(app);
        } else if (wp == kTimerCamUsbCheck) {
            KillTimer(hwnd, kTimerCamUsbCheck);
            app->cameraMonitor.CheckUsbStateNow();
        } else if (wp == kTimerHoverIntent) {
            POINT pt{};
            RECT trayRc{};
            ULONGLONG now = GetTickCount64();
            bool stillInside = (!app->menuOpen && !app->uiHost.IsFlyoutVisible() &&
                                now >= app->suppressHoverUntilTick &&
                                GetCursorPos(&pt) && QueryTrayIconRect(app, trayRc) &&
                                PtInRect(&trayRc, pt));
            if (!stillInside) {
                // Immediately cancel on any sweep-out frame
                KillTimer(hwnd, kTimerHoverIntent);
                app->hoverIntentArmed = false;
                app->hoverEnterTick   = 0;
            } else if (now - app->hoverEnterTick >= kHoverDwellMs) {
                ShowTrayFlyoutOnHover(app);
            }
        }
        return 0;

    case kMsgTrayIcon: {
        UINT ev = LOWORD(lp);
        if (ev == WM_CONTEXTMENU || ev == WM_RBUTTONUP) {
            ShowTrayContextMenu(app);
        } else if (ev == WM_LBUTTONUP || ev == WM_LBUTTONDBLCLK) {
            OpenMainFromTrayClick(app);
        } else if (ev == NIN_POPUPOPEN || ev == WM_MOUSEMOVE) {
            if (app->uiHost.IsFlyoutVisible()) {
                app->flyoutLeaveTick = 0;
            } else {
                ArmHoverIntent(app);
            }
        } else if (ev == NIN_POPUPCLOSE) {
            KillTimer(hwnd, kTimerHoverIntent);
            app->hoverIntentArmed = false;
            app->hoverEnterTick   = 0;
        }
        return 0;
    }

    case WM_QUERYENDSESSION:
        return TRUE;

    case WM_ENDSESSION:
        if (wp == TRUE) {
            app->warmFilter.Shutdown();
            app->scheduler.Shutdown();
            app->overlay.RestoreOriginal();
            app->display.RestoreOriginal();
        }
        return 0;

    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        KillTimer(hwnd, kTimerFastInit);
        KillTimer(hwnd, kTimerTelemetry);
        KillTimer(hwnd, kTimerWatchdog);
        KillTimer(hwnd, kTimerWakeHaptic);
        KillTimer(hwnd, kTimerFlyoutHover);
        KillTimer(hwnd, kTimerHoverIntent);
        KillTimer(hwnd, kTimerCamUsbCheck);
        UnregisterHotKey(hwnd, kHotkeyQuickBlank);
        if (app->fgHook) { UnhookWinEvent(app->fgHook); app->fgHook = nullptr; }
        app->cameraMonitor.Stop();
        app->cameraOverlay.Destroy();
        app->screenBlanker.Destroy();
        app->col05.StopReader();
        g_suppressMouseMove.store(false, std::memory_order_relaxed);
        g_armedCorner.store(0, std::memory_order_relaxed);
        g_swallowingCornerClick.store(false, std::memory_order_relaxed);
        app->uiHost.Shutdown();
        app->warmFilter.Shutdown();
        app->scheduler.Shutdown();
        app->overlay.RestoreOriginal();
        app->display.RestoreOriginal();
        RemoveTrayIcon(app);
        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProcW(hwnd, msg, wp, lp);
}

int RunProbe() {
    std::wstring sSched, sOv, sDisp, sWarm, sTel, sHw, sUfs, sTp, sCam, sWv2, sUi;
    bool bSched = turbox::SmartScheduler::Probe(sSched);
    bool bOv    = turbox::PowerOverlayController::Probe(sOv);
    bool bDisp  = turbox::DisplayRefreshController::Probe(sDisp);
    bool bWarm  = turbox::WarmFilterController::Probe(sWarm);
    bool bTel   = turbox::TelemetryReader::Probe(sTel);
    bool bHw    = turbox::HonorWmiHardware::Probe(sHw);
    bool bUfs   = turbox::UfsMonitor::Probe(sUfs);
    bool bTp    = turbox::TouchpadEdgeEngine::ProbeHardware(sTp);
    bool bCam   = turbox::MagneticCameraMonitor::Probe(sCam);
    bool bWv2   = turbox::WebViewUiHost::ProbeWebView2Runtime(sWv2);
    bool bUi    = turbox::WebViewUiHost::ProbeUiAssets(sUi);
    bool bCol05 = !turbox::HonorCol05Controller::FindCol05Path().empty();

    turbox::BrightnessController br;
    bool bBr = br.Initialize();
    int curBr = bBr ? br.GetCurrent() : -1;

    turbox::VolumeController vol;
    bool bVol = vol.Initialize();
    bool muted = false;
    int curVol = bVol ? vol.GetCurrent(&muted) : -1;

    wchar_t tmpDir[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmpDir);
    std::wstring outPath = std::wstring(tmpDir) + L"EchoTurboX_probe.txt";
    FILE* f = nullptr;
    if (_wfopen_s(&f, outPath.c_str(), L"w, ccs=UTF-8") == 0 && f) {
        fwprintf(f, L"Scheduler  : %ls\n", sSched.c_str());
        fwprintf(f, L"Overlay    : %ls\n", sOv.c_str());
        fwprintf(f, L"Display    : ok=%d %ls\n", bDisp ? 1 : 0, sDisp.c_str());
        fwprintf(f, L"WarmFilter : ok=%d %ls\n", bWarm ? 1 : 0, sWarm.c_str());
        fwprintf(f, L"Telemetry  : %ls\n", sTel.c_str());
        fwprintf(f, L"HonorWMI   : ok=%d %ls\n", bHw ? 1 : 0, sHw.c_str());
        fwprintf(f, L"UFS        : ok=%d %ls\n", bUfs ? 1 : 0, sUfs.c_str());
        fwprintf(f, L"Touchpad   : %ls (Col05=%d)\n", sTp.c_str(), bCol05 ? 1 : 0);
        fwprintf(f, L"Camera     : ok=%d %ls\n", bCam ? 1 : 0, sCam.c_str());
        fwprintf(f, L"Brightness : init=%d current=%d%%\n", bBr ? 1 : 0, curBr);
        fwprintf(f, L"Volume     : init=%d current=%d%% muted=%d\n", bVol ? 1 : 0, curVol, muted ? 1 : 0);
        fwprintf(f, L"WebView2   : ok=%d version=%ls\n", bWv2 ? 1 : 0, sWv2.c_str());
        fwprintf(f, L"UI Assets  : ok=%d %ls\n", bUi ? 1 : 0, sUi.c_str());
        fclose(f);
    }
    return (bSched && bOv && bTel && bTp && bBr && bVol && bWv2 && bUi) ? 0 : 2;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR cmdLine, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    CoInitializeSecurity(nullptr, -1, nullptr, nullptr, RPC_C_AUTHN_LEVEL_DEFAULT,
                         RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE, nullptr);

    std::wstring args = cmdLine ? cmdLine : L"";
    if (args.find(L"--probe") != std::wstring::npos) {
        int rc = RunProbe();
        CoUninitialize();
        return rc;
    }
    {
        constexpr wchar_t kGrantFlag[] = L"--grant-wmi-acl";
        auto gp = args.find(kGrantFlag);
        if (gp != std::wstring::npos) {
            size_t pos = gp + wcslen(kGrantFlag);
            while (pos < args.size() && (args[pos] == L' ' || args[pos] == L'\t' || args[pos] == L'"')) ++pos;
            size_t end = pos;
            while (end < args.size() && args[end] != L' ' && args[end] != L'\t' && args[end] != L'"') ++end;
            std::wstring sid = args.substr(pos, end - pos);
            bool ok = turbox::HonorWmiHardware::GrantWmiAclForSid(sid);
            CoUninitialize();
            return ok ? 0 : 3;
        }
        if (args.find(L"--revoke-wmi-acl") != std::wstring::npos) {
            bool ok = turbox::HonorWmiHardware::RevokeWmiAcl();
            CoUninitialize();
            return ok ? 0 : 4;
        }
    }

    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    g_msgWakeUp         = RegisterWindowMessageW(L"TurboX_WakeUp_Main");

    HANDLE hMutex = CreateMutexW(nullptr, TRUE, kSingleInstMutex);
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (hMutex) CloseHandle(hMutex);
        PostMessageW(HWND_BROADCAST, g_msgWakeUp, 0, 0);
        CoUninitialize();
        return 0;
    }

    AppState app;
    g_app        = &app;
    app.hInst    = hInst;
    app.settings = turbox::LoadSettings();

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = HostWndProc;
    wc.hInstance     = hInst;
    wc.hIcon         = LoadIconW(hInst, MAKEINTRESOURCEW(101));
    wc.hIconSm       = wc.hIcon;
    wc.lpszClassName = kHostClass;
    RegisterClassExW(&wc);

    app.hwnd = CreateWindowExW(0, kHostClass, L"TurboX_Host", WS_OVERLAPPED,
                               0, 0, 0, 0, nullptr, nullptr, hInst, &app);
    if (!app.hwnd) {
        CloseHandle(hMutex);
        CoUninitialize();
        return 1;
    }

    // Initialize all native C++ engines
    app.trayRenderer.Initialize();
    app.scheduler.Initialize();
    app.overlay.Initialize();
    app.display.Initialize();
    if (app.settings.warmEnabled) {
        app.warmFilter.Apply(true, app.settings.warmStrength, app.settings.warmTint);
    }
    app.telemetry.Initialize(app.scheduler.Clusters());
    app.brightness.Initialize();
    app.volume.Initialize();
    app.edgeHud.Create(hInst);
    app.powerToast.Create(hInst);
    app.cameraOverlay.Create(hInst);
    app.cameraOverlay.SetLanguage(turbox::IsEnglishLanguage(app.settings.langPref));
    app.screenBlanker.Create(hInst);
    SyncQuickBlankHotkey(&app);
    app.cameraMonitor.Start(
        app.hwnd,
        [host = app.hwnd](turbox::CameraEvent ev) {
            PostMessageW(host, kMsgCameraEvent, static_cast<WPARAM>(ev), 0);
        },
        [host = app.hwnd](turbox::HonorFnKey fk) {
            PostMessageW(host, kMsgHonorFnKey, static_cast<WPARAM>(fk), 0);
        }
    );

    app.colorWheel.Create(
        hInst,
        [&](uint32_t previewRgb) { UpdateTrayIcon(&app, true, true, previewRgb); },
        [&](uint32_t finalRgb) {
            app.settings.trayCustomColorRgb = finalRgb & 0x00FFFFFFu;
            app.settings.trayColorAuto      = false;
            turbox::SaveSettings(app.settings);
            UpdateTrayIcon(&app, true);
            PushUiState(&app);
        },
        [&](uint32_t) { UpdateTrayIcon(&app, true); }
    );
    app.colorWheel.SetLanguage(turbox::IsEnglishLanguage(app.settings.langPref));

    app.uiHost.Initialize(hInst, app.hwnd, [&](const std::wstring& json) {
        HandleWebUiMessage(&app, json);
    });
    app.uiHost.SetFlyoutWarmExpanded(app.settings.warmEnabled);
    app.uiHost.UpdateAppearance(app.settings.themePref, app.settings.skinId, app.settings.uiStyle);

    // HONOR Col05 pure 1:1 hardware haptic pulse + global press sensitivity & vibration strength
    if (!turbox::HonorCol05Controller::FindCol05Path().empty()) {
        app.hwSyncMode = true;
        app.col05.ApplyAllSettings(app.settings.pressSensitivity, app.settings.hapticLevel);
        app.col05.StartReader([host = app.hwnd](turbox::HardwareEdge edge, bool up) {
            PostMessageW(host, kMsgHardwareTick, static_cast<WPARAM>(edge), up ? 1 : 0);
        });
    }

    turbox::TouchpadCallbacks tpCbs;
    tpCbs.onCursorFreeze = [](bool suppress, POINT) {
        g_suppressMouseMove.store(suppress, std::memory_order_relaxed);
    };
    tpCbs.onCornerArmChanged = [](turbox::CornerAction armed) {
        g_armedCorner.store(static_cast<int>(armed), std::memory_order_relaxed);
    };
    tpCbs.onCornerPress = [host = app.hwnd](turbox::CornerAction action) {
        PostMessageW(host, kMsgCornerAction, static_cast<WPARAM>(action), 0);
    };
    if (!app.hwSyncMode) {
        tpCbs.onSoftwareStep = [&](turbox::EdgeSide side, bool up) {
            if (app.screenBlanker.IsActive()) return;
            int delta = up ? turbox::kStepPercent : -turbox::kStepPercent;
            if (side == turbox::EdgeSide::Left) {
                int val = app.brightness.StepBy(delta);
                if (val >= 0) {
                    app.edgeHud.ShowValue(turbox::EdgeHudKind::Brightness, val, app.settings.themePref, app.settings.skinId, app.settings.uiStyle);
                    if (app.uiHost.IsMainWindowVisible()) {
                        wchar_t msgBuf[64]{};
                        swprintf_s(msgBuf, L"{\"type\":\"hw\",\"kind\":\"brightness\",\"value\":%d}", val);
                        app.uiHost.PostMainWindowJson(msgBuf);
                    }
                }
            } else if (side == turbox::EdgeSide::Right) {
                int val = app.volume.StepBy(delta);
                if (val >= 0) {
                    app.edgeHud.ShowValue(turbox::EdgeHudKind::Volume, val, app.settings.themePref, app.settings.skinId, app.settings.uiStyle);
                    if (app.uiHost.IsMainWindowVisible()) {
                        wchar_t msgBuf[64]{};
                        swprintf_s(msgBuf, L"{\"type\":\"hw\",\"kind\":\"volume\",\"value\":%d}", val);
                        app.uiHost.PostMainWindowJson(msgBuf);
                    }
                }
            }
        };
    }
    SyncTouchpadEngine(&app);
    app.touchpad.Register(app.hwnd, std::move(tpCbs));

    g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseProc, hInst, 0);
    app.fgHook  = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
                                  nullptr, ForegroundHookProc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    UpdateTrayIcon(&app, true);
    SetTimer(app.hwnd, kTimerFastInit,  1100, nullptr);
    SetTimer(app.hwnd, kTimerTelemetry, 2000, nullptr);
    SetTimer(app.hwnd, kTimerWatchdog,   200, nullptr);

    if (args.find(L"--minimized") == std::wstring::npos) {
        app.uiHost.ShowMainWindow(app.settings.themePref, app.settings.skinId, app.settings.uiStyle);
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_mouseHook) {
        UnhookWindowsHookEx(g_mouseHook);
        g_mouseHook = nullptr;
    }
    g_app = nullptr;
    CloseHandle(hMutex);
    CoUninitialize();
    return 0;
}
