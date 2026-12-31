// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#include "warm_filter.h"
#include <wincodec.h>
#include <magnification.h>
#include <algorithm>
#include <cmath>
#include <sstream>
#include <vector>

namespace turbox {

namespace {

constexpr double kMired6500 = 1000000.0 / 6500.0;
constexpr double kMired4000 = 1000000.0 / 4000.0;
constexpr ULONGLONG kNightLightCacheTtlMs = 3000ULL;

constexpr wchar_t kNightLightStateSubKey[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\CloudStore\\Store\\DefaultAccount\\Current\\"
    L"default$windows.data.bluelightreduction.bluelightreductionstate\\"
    L"windows.data.bluelightreduction.bluelightreductionstate";

MAGCOLOREFFECT MakeDiagonalEffect(float r, float g, float b) {
    MAGCOLOREFFECT fx{};
    fx.transform[0][0] = r;
    fx.transform[1][1] = g;
    fx.transform[2][2] = b;
    fx.transform[3][3] = 1.0f;
    fx.transform[4][4] = 1.0f;
    return fx;
}

} // namespace

WarmFilterController::WarmFilterController() = default;

WarmFilterController::~WarmFilterController() {
    Shutdown();
}

int WarmFilterController::StrengthToKelvin(int strengthPct) {
    const int pct = std::clamp(strengthPct, 0, 100);
    const double mired = kMired6500 + (static_cast<double>(pct) / 100.0) * (kMired4000 - kMired6500);
    return static_cast<int>(std::lround((1000000.0 / mired) / 10.0)) * 10;
}

void WarmFilterController::ComputeRgbGains(int strengthPct, float& outR, float& outG, float& outB) {
    const int pct = std::clamp(strengthPct, 0, 100);
    const double mired = kMired6500 + (static_cast<double>(pct) / 100.0) * (kMired4000 - kMired6500);
    const double u = std::clamp((mired - kMired6500) / (kMired4000 - kMired6500), 0.0, 1.0);

    // Smooth, strictly monotone quadratic along Mired u in [0, 1]:
    //   u = 0.00 (0%, 6500K)  -> (1.000, 1.000, 1.000)
    //   u = 0.30 (30%, 5470K) -> (1.000, 0.935, 0.865)
    //   u = 1.00 (100%, 4000K)-> (1.000, 0.800, 0.560)
    // Zero green cast (R >= G > B for all u > 0), pure black (0,0,0) preserved identically.
    const double g = std::clamp(1.0 - 0.2238 * u + 0.0238 * u * u, 0.800, 1.0);
    const double b = std::clamp(1.0 - 0.4543 * u + 0.0143 * u * u, 0.560, 1.0);

    outR = 1.0f;
    outG = static_cast<float>(g);
    outB = static_cast<float>(b);
}

bool WarmFilterController::EnsureMagInitialized() {
    if (magInitialized_) return true;
    if (MagInitialize() != FALSE) {
        magInitialized_ = true;
        return true;
    }
    return false;
}

bool WarmFilterController::ApplyMatrixForStrength(int clampedPct) {
    if (!EnsureMagInitialized()) return false;
    float r = 1.0f, g = 1.0f, b = 1.0f;
    ComputeRgbGains(clampedPct, r, g, b);
    MAGCOLOREFFECT fx = MakeDiagonalEffect(r, g, b);
    return MagSetFullscreenColorEffect(&fx) != FALSE;
}

bool WarmFilterController::Apply(bool enabled, int strengthPct) {
    const int clamped = std::clamp(strengthPct, 1, 100);
    strengthPct_ = clamped;

    if (!enabled) {
        enabled_ = false;
        if (magInitialized_) {
            MAGCOLOREFFECT identity = MakeDiagonalEffect(1.0f, 1.0f, 1.0f);
            MagSetFullscreenColorEffect(&identity);
            MagUninitialize();
            magInitialized_ = false;
        }
        return true;
    }

    if (ApplyMatrixForStrength(clamped)) {
        enabled_ = true;
        return true;
    }

    // One-shot recovery if Magnification session was invalidated externally
    if (magInitialized_) {
        MagUninitialize();
        magInitialized_ = false;
    }
    if (ApplyMatrixForStrength(clamped)) {
        enabled_ = true;
        return true;
    }
    enabled_ = false;
    return false;
}

bool WarmFilterController::RefreshIfActive() {
    if (!enabled_) return true;
    if (ApplyMatrixForStrength(strengthPct_)) {
        return true;
    }
    if (magInitialized_) {
        MagUninitialize();
        magInitialized_ = false;
    }
    return ApplyMatrixForStrength(strengthPct_);
}

void WarmFilterController::Shutdown() {
    Apply(false, strengthPct_);
}

bool WarmFilterController::QueryWindowsNightLightActiveNow() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kNightLightStateSubKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS || !key) {
        return false;
    }

    DWORD type = 0;
    DWORD byteLen = 0;
    LONG rc = RegQueryValueExW(key, L"Data", nullptr, &type, nullptr, &byteLen);
    if (rc != ERROR_SUCCESS || type != REG_BINARY || byteLen < 24u || byteLen > 1024u) {
        RegCloseKey(key);
        return false;
    }

    std::vector<BYTE> buf(byteLen);
    rc = RegQueryValueExW(key, L"Data", nullptr, &type, buf.data(), &byteLen);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS || type != REG_BINARY || byteLen < 24u) {
        return false;
    }

    // Win10/11 CloudStore bluelightreductionstate inner payload marker: 0x43 0x42 0x01 0x00
    // Followed immediately by 0x10 0x00 when Night Light is currently active.
    for (size_t i = 10; i + 5 < byteLen; ++i) {
        if (buf[i] == 0x43 && buf[i + 1] == 0x42 && buf[i + 2] == 0x01 && buf[i + 3] == 0x00) {
            return (buf[i + 4] == 0x10 && buf[i + 5] == 0x00);
        }
    }
    return false;
}

bool WarmFilterController::IsWindowsNightLightActive() {
    const ULONGLONG now = GetTickCount64();
    if (nightLightCacheMs_ == 0 || (now - nightLightCacheMs_) >= kNightLightCacheTtlMs) {
        nightLightCached_  = QueryWindowsNightLightActiveNow();
        nightLightCacheMs_ = now;
    }
    return nightLightCached_;
}

bool WarmFilterController::Probe(std::wstring& outReport) {
    bool magInitOk = (MagInitialize() != FALSE);
    bool magGetOk  = false;
    if (magInitOk) {
        MAGCOLOREFFECT cur{};
        magGetOk = (MagGetFullscreenColorEffect(&cur) != FALSE);
        MagUninitialize();
    }
    const bool winNl = QueryWindowsNightLightActiveNow();
    float r30 = 1.0f, g30 = 1.0f, b30 = 1.0f;
    ComputeRgbGains(30, r30, g30, b30);

    std::wostringstream ss;
    ss << (magInitOk && magGetOk ? L"WarmFilter OK: " : L"WarmFilter FAIL: ")
       << L"MagInit=" << (magInitOk ? 1 : 0)
       << L" MagGet=" << (magGetOk ? 1 : 0)
       << L" WinNightLight=" << (winNl ? 1 : 0)
       << L" Mired30%=" << StrengthToKelvin(30) << L"K"
       << L" RGB30=(" << r30 << L"," << g30 << L"," << b30 << L")";
    outReport = ss.str();
    return magInitOk && magGetOk;
}

} // namespace turbox
