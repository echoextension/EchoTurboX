// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#pragma once
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <cstdint>
#include <string>

namespace turbox {

enum class TurboMode : int {
    Quiet   = 0, // 静音 (AC: BetterBattery<->Balanced; DC: locked BetterBattery)
    Balance = 1, // 均衡 (AC: Balanced; DC: BetterBattery<->Balanced)
    Perf    = 2  // 高性能 (AC/DC: locked BestPerformance, full background release)
};

enum class ThemePref : int {
    System = 0,
    Light  = 1,
    Dark   = 2
};

enum class SkinId : int {
    Winter  = 0, // 冬日银辉 (default)
    Sunrise = 1, // 日出印象
    Olive   = 2, // 夏日橄榄
    Danxia  = 3  // 云染丹霞
};

enum class UiStyle : int {
    Mica  = 0, // 原生哑光 (default)
    Art14 = 1  // 精工光雕
};

enum class LangPref : int {
    Auto = 0, // Follow Windows UI language (Chinese -> zh-CN, otherwise -> en)
    ZhCN = 1,
    EnUS = 2
};

enum class FnKeyAction : int {
    Off         = 0, // 不接管
    OpenMain    = 1, // 呼出 EchoTurboX
    QuickBlank  = 2, // 一键息屏
    ToggleHdr   = 3, // 切换 HDR
    TaskMgr     = 4, // 任务管理器
    PrintScreen = 5, // PrintScreen (VK_SNAPSHOT)
    Snipping    = 6, // 系统截图 (Win+Shift+S)
    ToggleWarm  = 7  // 切换暖色护眼
};

enum class TrayIconMode : int {
    Temp    = 0, // 实时温度（默认）
    AppIcon = 1  // EchoTurboX 应用图标
};

struct AppSettings {
    bool      schedulerEnabled   = true;
    TurboMode acMode             = TurboMode::Balance;
    TurboMode dcMode             = TurboMode::Balance;
    bool      auto60OnBattery    = true;

    // Internal hidden registry keys (never exposed as regular UI switches; preserve U5 decoupling)
    bool      bgThrottle         = true;
    bool      clusterConsolidate = true;

    // Touchpad & Magnetic Camera
    bool      touchpadGesturesEnabled = true;  // Master switch for edge + corner gestures (preserves sub-toggles)
    bool      edgeGesture             = true;
    int       hapticLevel             = 1;     // 0=soft, 1=standard, 2=strong (default 1 = standard)
    int       pressSensitivity        = 0;     // 0=standard, 1=sensitive
    bool      cornerLeftMinimize      = false; // Press top-left corner to minimize foreground window
    bool      cornerRightClose        = false; // Press top-right corner to close foreground window
    bool      cameraHints             = true;  // Magnetic camera eject/front/rear/stored edge lighting

    // Display & Eye Care (DWM fullscreen warm color matrix + OLED Quick Screen Blanker)
    bool      warmEnabled          = false;
    int       warmStrength         = 30;                    // 1..100 (Mired 6500K -> 4000K, default 30% = 5470K)
    int       warmTint             = 0;                     // -20..+20 (Duv orthogonal tint: <0 rose, >0 green, 0 standard)
    uint32_t  quickBlankHotkeyMods = MOD_CONTROL | MOD_ALT; // Default Ctrl+Alt+L (0 = disabled)
    uint32_t  quickBlankHotkeyVk   = 'L';                   // Default 'L' (0 = disabled)

    // Honor OEM WMI Physical Function Keys (Fn+F10=0x28A, Fn+F11=0x28B, Fn+F12=0x28E)
    bool        fnKeysEnabled      = true;
    FnKeyAction fnF10Action        = FnKeyAction::OpenMain;
    FnKeyAction fnF11Action        = FnKeyAction::Off;
    FnKeyAction fnF12Action        = FnKeyAction::PrintScreen;

    // Appearance & System
    ThemePref themePref          = ThemePref::System;
    int       olivePrevThemePref = -1; // -1=none, 0=system, 1=light, 2=dark (restored on leaving Summer Olive)
    SkinId    skinId             = SkinId::Winter;
    UiStyle   uiStyle            = UiStyle::Mica;
    LangPref  langPref           = LangPref::Auto;
    int          cpuBadgeId         = 0; // 0=snapdragon, 1=ultra5, 2=ultra7
    TrayIconMode trayIconMode       = TrayIconMode::Temp;
    bool         trayColorAuto      = true;
    uint32_t     trayCustomColorRgb = 0x000067C0u;
    bool      colorByTemp        = true;
    bool      powerToastEnabled  = true;
    bool      autoStart          = false;
};

inline constexpr int kStepPercent        = 5;
inline constexpr int kDefaultHapticLevel = 1;

inline constexpr wchar_t kRegPath[]          = L"Software\\EchoTurboX";
inline constexpr wchar_t kStartupShortcut[]  = L"EchoTurboX.lnk";
inline constexpr wchar_t kStartupFolderApr[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\StartupFolder";

inline TurboMode ActiveModeFor(const AppSettings& s, bool onBattery) {
    return onBattery ? s.dcMode : s.acMode;
}

inline bool IsEnglishLanguage(LangPref pref) {
    if (pref == LangPref::EnUS) return true;
    if (pref == LangPref::ZhCN) return false;
    return PRIMARYLANGID(GetUserDefaultUILanguage()) != LANG_CHINESE;
}

inline const wchar_t* ResolvedLangCodeWide(LangPref pref) {
    return IsEnglishLanguage(pref) ? L"en" : L"zh-CN";
}

inline LangPref ParseLangKey(const std::wstring& s) {
    if (s == L"en" || s == L"en-US") return LangPref::EnUS;
    if (s == L"zh-CN" || s == L"zh") return LangPref::ZhCN;
    return LangPref::Auto;
}

inline const wchar_t* ModeNameZh(TurboMode m) {
    switch (m) {
    case TurboMode::Quiet:   return L"静音节能";
    case TurboMode::Balance: return L"自动均衡";
    case TurboMode::Perf:    return L"极致性能";
    default:                 return L"自动均衡";
    }
}

inline const wchar_t* ModeNameEn(TurboMode m) {
    switch (m) {
    case TurboMode::Quiet:   return L"Quiet";
    case TurboMode::Balance: return L"Balanced";
    case TurboMode::Perf:    return L"Turbo";
    default:                 return L"Balanced";
    }
}

inline const wchar_t* ModeName(TurboMode m, bool english) {
    return english ? ModeNameEn(m) : ModeNameZh(m);
}

inline const char* ModeKeyAscii(TurboMode m) {
    switch (m) {
    case TurboMode::Quiet:   return "eco";
    case TurboMode::Balance: return "balance";
    case TurboMode::Perf:    return "perf";
    default:                 return "balance";
    }
}

inline const wchar_t* SkinKeyWide(SkinId s) {
    switch (s) {
    case SkinId::Sunrise: return L"sunrise";
    case SkinId::Olive:   return L"olive";
    case SkinId::Danxia:  return L"danxia";
    case SkinId::Winter:
    default:              return L"winter";
    }
}

inline SkinId ParseSkinKey(const std::wstring& s) {
    if (s == L"sunrise") return SkinId::Sunrise;
    if (s == L"olive")   return SkinId::Olive;
    if (s == L"danxia")  return SkinId::Danxia;
    return SkinId::Winter;
}

inline const wchar_t* UiStyleKeyWide(UiStyle st) {
    return (st == UiStyle::Art14) ? L"art14" : L"mica";
}

inline UiStyle ParseUiStyleKey(const std::wstring& s) {
    return (s == L"art14") ? UiStyle::Art14 : UiStyle::Mica;
}

inline const wchar_t* ThemePrefKeyWide(ThemePref tp) {
    if (tp == ThemePref::Dark)  return L"dark";
    if (tp == ThemePref::Light) return L"light";
    return L"system";
}

inline const wchar_t* TrayIconModeKeyWide(TrayIconMode m) {
    return (m == TrayIconMode::AppIcon) ? L"icon" : L"temp";
}

inline TrayIconMode ParseTrayIconMode(const std::wstring& s) {
    return (s == L"icon") ? TrayIconMode::AppIcon : TrayIconMode::Temp;
}

inline ThemePref ParseThemePrefKey(const std::wstring& s, ThemePref defVal = ThemePref::System) {
    if (s == L"light")  return ThemePref::Light;
    if (s == L"dark")   return ThemePref::Dark;
    if (s == L"system") return ThemePref::System;
    return defVal;
}

inline const wchar_t* FnKeyActionKeyWide(FnKeyAction act) {
    switch (act) {
    case FnKeyAction::OpenMain:    return L"open_main";
    case FnKeyAction::QuickBlank:  return L"quick_blank";
    case FnKeyAction::ToggleHdr:   return L"toggle_hdr";
    case FnKeyAction::ToggleWarm:  return L"toggle_warm";
    case FnKeyAction::TaskMgr:     return L"taskmgr";
    case FnKeyAction::PrintScreen: return L"print_screen";
    case FnKeyAction::Snipping:    return L"snipping";
    case FnKeyAction::Off:
    default:                       return L"off";
    }
}

inline FnKeyAction ParseFnKeyAction(const std::wstring& s, FnKeyAction defVal = FnKeyAction::Off) {
    if (s == L"off")          return FnKeyAction::Off;
    if (s == L"open_main")    return FnKeyAction::OpenMain;
    if (s == L"quick_blank")  return FnKeyAction::QuickBlank;
    if (s == L"toggle_hdr")   return FnKeyAction::ToggleHdr;
    if (s == L"toggle_warm")  return FnKeyAction::ToggleWarm;
    if (s == L"taskmgr")      return FnKeyAction::TaskMgr;
    if (s == L"print_screen") return FnKeyAction::PrintScreen;
    if (s == L"snipping")     return FnKeyAction::Snipping;
    return defVal;
}

inline std::wstring FormatHotkeyLabel(uint32_t mods, uint32_t vk, bool compact = false, bool english = false) {
    if (vk == 0) return compact ? L"" : (english ? L"Not set" : L"未设置");
    const wchar_t* sep = compact ? L"+" : L" + ";
    std::wstring out;
    auto append = [&](const wchar_t* tok) {
        if (!out.empty()) out += sep;
        out += tok;
    };
    if (mods & MOD_CONTROL) append(L"Ctrl");
    if (mods & MOD_ALT)     append(L"Alt");
    if (mods & MOD_SHIFT)   append(L"Shift");
    if (mods & MOD_WIN)     append(L"Win");

    wchar_t keyBuf[32]{};
    const wchar_t* keyName = nullptr;
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) {
        keyBuf[0] = static_cast<wchar_t>(vk);
        keyBuf[1] = L'\0';
        keyName = keyBuf;
    } else if (vk >= VK_F1 && vk <= VK_F24) {
        swprintf_s(keyBuf, L"F%u", vk - VK_F1 + 1);
        keyName = keyBuf;
    } else {
        switch (vk) {
        case VK_SPACE:     keyName = L"Space"; break;
        case VK_TAB:       keyName = L"Tab"; break;
        case VK_RETURN:    keyName = L"Enter"; break;
        case VK_BACK:      keyName = L"Backspace"; break;
        case VK_DELETE:    keyName = L"Delete"; break;
        case VK_INSERT:    keyName = L"Insert"; break;
        case VK_HOME:      keyName = L"Home"; break;
        case VK_END:       keyName = L"End"; break;
        case VK_PRIOR:     keyName = L"PgUp"; break;
        case VK_NEXT:      keyName = L"PgDn"; break;
        case VK_UP:        keyName = L"Up"; break;
        case VK_DOWN:      keyName = L"Down"; break;
        case VK_LEFT:      keyName = L"Left"; break;
        case VK_RIGHT:     keyName = L"Right"; break;
        case VK_PAUSE:     keyName = L"Pause"; break;
        case VK_OEM_3:     keyName = L"`"; break;
        case VK_OEM_MINUS: keyName = L"-"; break;
        case VK_OEM_PLUS:  keyName = L"="; break;
        case VK_OEM_4:     keyName = L"["; break;
        case VK_OEM_6:     keyName = L"]"; break;
        case VK_OEM_5:     keyName = L"\\"; break;
        case VK_OEM_1:     keyName = L";"; break;
        case VK_OEM_7:     keyName = L"'"; break;
        case VK_OEM_COMMA: keyName = L","; break;
        case VK_OEM_PERIOD:keyName = L"."; break;
        case VK_OEM_2:     keyName = L"/"; break;
        default: {
            UINT sc = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
            if (sc != 0 && GetKeyNameTextW(static_cast<LONG>(sc << 16), keyBuf, 32) > 0) {
                keyName = keyBuf;
            } else {
                swprintf_s(keyBuf, L"0x%02X", vk & 0xFFu);
                keyName = keyBuf;
            }
            break;
        }
        }
    }
    append(keyName);
    return out;
}

inline std::wstring GetExePath() {
    wchar_t buf[MAX_PATH * 2]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    return (n > 0) ? std::wstring(buf, n) : L"";
}

inline bool IsSystemAppsLight() {
    HKEY key = nullptr;
    DWORD val = 1, sz = sizeof(val), type = 0;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS) {
        RegQueryValueExW(key, L"AppsUseLightTheme", nullptr, &type, reinterpret_cast<BYTE*>(&val), &sz);
        RegCloseKey(key);
    }
    return val != 0;
}

inline bool IsSystemTaskbarLight() {
    HKEY key = nullptr;
    DWORD val = 0, sz = sizeof(val), type = 0;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS) {
        RegQueryValueExW(key, L"SystemUsesLightTheme", nullptr, &type, reinterpret_cast<BYTE*>(&val), &sz);
        RegCloseKey(key);
    }
    return val != 0;
}

inline bool IsDarkThemeEffective(ThemePref pref) {
    if (pref == ThemePref::Dark)  return true;
    if (pref == ThemePref::Light) return false;
    return !IsSystemAppsLight();
}

inline std::wstring GetStartupFolderPath() {
    PWSTR path = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Startup, 0, nullptr, &path)) && path) {
        dir = path;
        CoTaskMemFree(path);
    }
    return dir;
}

// Pure read-only check: detects user-managed EchoTurboX.lnk inside shell:startup (never mutates Run registry keys)
inline bool IsStartupShortcutPresent() {
    std::wstring dir = GetStartupFolderPath();
    if (dir.empty()) return false;
    std::wstring lnk = dir + L"\\" + kStartupShortcut;
    DWORD attr = GetFileAttributesW(lnk.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return false;
    }

    // Honor Windows Task Manager StartupApproved\StartupFolder disable flag (read-only)
    HKEY saKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kStartupFolderApr, 0, KEY_QUERY_VALUE, &saKey) == ERROR_SUCCESS) {
        BYTE data[32]{};
        DWORD dsz = sizeof(data), dtype = 0;
        if (RegQueryValueExW(saKey, kStartupShortcut, nullptr, &dtype, data, &dsz) == ERROR_SUCCESS && dsz >= 1) {
            if ((data[0] & 0x01) != 0) {
                RegCloseKey(saKey);
                return false;
            }
        }
        RegCloseKey(saKey);
    }
    return true;
}

inline void OpenStartupFolder() {
    std::wstring dir = GetStartupFolderPath();
    if (!dir.empty()) {
        ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

inline AppSettings LoadSettings() {
    AppSettings s;
    s.autoStart = IsStartupShortcutPresent();
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegPath, 0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS) {
        auto readDw = [&](const wchar_t* name, DWORD defVal) -> DWORD {
            DWORD val = defVal, sz = sizeof(val), type = 0;
            if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(&val), &sz) == ERROR_SUCCESS && type == REG_DWORD) {
                return val;
            }
            return defVal;
        };
        s.schedulerEnabled   = readDw(L"SchedulerEnabled", 1) != 0;
        DWORD ac             = readDw(L"AcMode", 1);
        s.acMode             = (ac <= 2) ? static_cast<TurboMode>(ac) : TurboMode::Balance;
        DWORD dc             = readDw(L"DcMode", 1);
        s.dcMode             = (dc <= 2) ? static_cast<TurboMode>(dc) : TurboMode::Balance;
        s.auto60OnBattery    = readDw(L"Auto60OnBattery", 1) != 0;
        s.bgThrottle         = readDw(L"BgThrottle", 1) != 0;
        s.clusterConsolidate = readDw(L"ClusterConsolidate", 1) != 0;
        s.touchpadGesturesEnabled = readDw(L"TouchpadGesturesEnabled", 1) != 0;
        s.edgeGesture        = readDw(L"EdgeGesture", 1) != 0;
        DWORD hl             = readDw(L"HapticLevel", 1);
        s.hapticLevel        = (hl <= 2) ? static_cast<int>(hl) : 1;
        DWORD ps             = readDw(L"PressSensitivity", 0);
        s.pressSensitivity   = (ps <= 1) ? static_cast<int>(ps) : 0;
        s.cornerLeftMinimize = readDw(L"CornerLeftMinimize", 0) != 0;
        s.cornerRightClose   = readDw(L"CornerRightClose", 0) != 0;
        s.cameraHints        = readDw(L"CameraHints", 1) != 0;
        s.warmEnabled        = readDw(L"WarmEnabled", 0) != 0;
        DWORD ws             = readDw(L"WarmStrength", 30);
        s.warmStrength       = (ws >= 1u && ws <= 100u) ? static_cast<int>(ws) : (ws == 0u ? 1 : 100);
        int32_t wt           = static_cast<int32_t>(readDw(L"WarmTint", 0));
        s.warmTint           = (wt < -20) ? -20 : ((wt > 20) ? 20 : static_cast<int>(wt));
        DWORD qm             = readDw(L"QuickBlankHotkeyMods", MOD_CONTROL | MOD_ALT);
        s.quickBlankHotkeyMods = qm & (MOD_ALT | MOD_CONTROL | MOD_SHIFT | MOD_WIN);
        DWORD qv             = readDw(L"QuickBlankHotkeyVk", 'L');
        s.quickBlankHotkeyVk = (qv <= 0xFEu) ? qv : 'L';
        if (s.quickBlankHotkeyVk != 0 && s.quickBlankHotkeyMods == 0) {
            s.quickBlankHotkeyMods = MOD_CONTROL | MOD_ALT;
        }
        s.fnKeysEnabled      = readDw(L"FnKeysEnabled", 1) != 0;
        DWORD f10            = readDw(L"FnF10Action", static_cast<DWORD>(FnKeyAction::OpenMain));
        s.fnF10Action        = (f10 <= 7) ? static_cast<FnKeyAction>(f10) : FnKeyAction::OpenMain;
        DWORD f11            = readDw(L"FnF11Action", static_cast<DWORD>(FnKeyAction::Off));
        s.fnF11Action        = (f11 <= 7) ? static_cast<FnKeyAction>(f11) : FnKeyAction::Off;
        DWORD f12            = readDw(L"FnF12Action", static_cast<DWORD>(FnKeyAction::PrintScreen));
        s.fnF12Action        = (f12 <= 7) ? static_cast<FnKeyAction>(f12) : FnKeyAction::PrintScreen;
        DWORD tp             = readDw(L"ThemePref", 0);
        s.themePref          = (tp <= 2) ? static_cast<ThemePref>(tp) : ThemePref::System;
        DWORD op             = readDw(L"OlivePrevThemePref", 0xFFFFFFFFu);
        s.olivePrevThemePref = (op <= 2) ? static_cast<int>(op) : -1;
        DWORD sk             = readDw(L"SkinId", 0);
        s.skinId             = (sk <= 3) ? static_cast<SkinId>(sk) : SkinId::Winter;
        DWORD us             = readDw(L"UiStyle", 0);
        s.uiStyle            = (us <= 1) ? static_cast<UiStyle>(us) : UiStyle::Mica;
        DWORD lp             = readDw(L"LanguagePref", 0);
        s.langPref           = (lp <= 2) ? static_cast<LangPref>(lp) : LangPref::Auto;
        DWORD cb             = readDw(L"CpuBadgeId", 0);
        s.cpuBadgeId         = (cb <= 2) ? static_cast<int>(cb) : 0;
        DWORD tm             = readDw(L"TrayIconMode", 0);
        s.trayIconMode       = (tm == 1) ? TrayIconMode::AppIcon : TrayIconMode::Temp;
        s.trayColorAuto      = readDw(L"TrayColorAuto", 1) != 0;
        s.trayCustomColorRgb = readDw(L"TrayCustomColorRgb", 0x000067C0u) & 0x00FFFFFFu;
        s.colorByTemp        = readDw(L"ColorByTemp", 1) != 0;
        s.powerToastEnabled  = readDw(L"PowerToastEnabled", 1) != 0;
        RegCloseKey(key);
    }
    return s;
}

inline void SaveSettings(const AppSettings& s) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegPath, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
        auto writeDw = [&](const wchar_t* name, DWORD v) {
            RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&v), sizeof(v));
        };
        writeDw(L"SchedulerEnabled",   s.schedulerEnabled ? 1u : 0u);
        writeDw(L"AcMode",             static_cast<DWORD>(s.acMode));
        writeDw(L"DcMode",             static_cast<DWORD>(s.dcMode));
        writeDw(L"Auto60OnBattery",    s.auto60OnBattery ? 1u : 0u);
        writeDw(L"BgThrottle",         s.bgThrottle ? 1u : 0u);
        writeDw(L"ClusterConsolidate", s.clusterConsolidate ? 1u : 0u);
        writeDw(L"TouchpadGesturesEnabled", s.touchpadGesturesEnabled ? 1u : 0u);
        writeDw(L"EdgeGesture",          s.edgeGesture ? 1u : 0u);
        writeDw(L"HapticLevel",          static_cast<DWORD>(s.hapticLevel));
        writeDw(L"PressSensitivity",     static_cast<DWORD>(s.pressSensitivity));
        writeDw(L"CornerLeftMinimize",   s.cornerLeftMinimize ? 1u : 0u);
        writeDw(L"CornerRightClose",     s.cornerRightClose ? 1u : 0u);
        writeDw(L"CameraHints",          s.cameraHints ? 1u : 0u);
        writeDw(L"WarmEnabled",          s.warmEnabled ? 1u : 0u);
        const int clampedWarm = (s.warmStrength < 1) ? 1 : ((s.warmStrength > 100) ? 100 : s.warmStrength);
        writeDw(L"WarmStrength",         static_cast<DWORD>(clampedWarm));
        const int clampedTint = (s.warmTint < -20) ? -20 : ((s.warmTint > 20) ? 20 : s.warmTint);
        writeDw(L"WarmTint",             static_cast<DWORD>(static_cast<int32_t>(clampedTint)));
        writeDw(L"QuickBlankHotkeyMods", static_cast<DWORD>(s.quickBlankHotkeyMods & (MOD_ALT | MOD_CONTROL | MOD_SHIFT | MOD_WIN)));
        writeDw(L"QuickBlankHotkeyVk",   static_cast<DWORD>(s.quickBlankHotkeyVk & 0xFFu));
        writeDw(L"FnKeysEnabled",        s.fnKeysEnabled ? 1u : 0u);
        writeDw(L"FnF10Action",          static_cast<DWORD>(s.fnF10Action));
        writeDw(L"FnF11Action",          static_cast<DWORD>(s.fnF11Action));
        writeDw(L"FnF12Action",          static_cast<DWORD>(s.fnF12Action));
        writeDw(L"ThemePref",            static_cast<DWORD>(s.themePref));
        writeDw(L"OlivePrevThemePref",   (s.olivePrevThemePref >= 0 && s.olivePrevThemePref <= 2)
                                             ? static_cast<DWORD>(s.olivePrevThemePref) : 0xFFFFFFFFu);
        writeDw(L"SkinId",               static_cast<DWORD>(s.skinId));
        writeDw(L"UiStyle",              static_cast<DWORD>(s.uiStyle));
        writeDw(L"LanguagePref",         static_cast<DWORD>(s.langPref));
        writeDw(L"CpuBadgeId",         static_cast<DWORD>(s.cpuBadgeId));
        writeDw(L"TrayIconMode",       static_cast<DWORD>(s.trayIconMode));
        writeDw(L"TrayColorAuto",      s.trayColorAuto ? 1u : 0u);
        writeDw(L"TrayCustomColorRgb", s.trayCustomColorRgb & 0x00FFFFFFu);
        writeDw(L"ColorByTemp",        s.colorByTemp ? 1u : 0u);
        writeDw(L"PowerToastEnabled",  s.powerToastEnabled ? 1u : 0u);
        RegCloseKey(key);
    }
}

} // namespace turbox
