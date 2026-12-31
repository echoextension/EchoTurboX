// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#pragma once
#include <windows.h>
#include <string>

namespace turbox {

class WarmFilterController {
public:
    WarmFilterController();
    ~WarmFilterController();

    WarmFilterController(const WarmFilterController&) = delete;
    WarmFilterController& operator=(const WarmFilterController&) = delete;

    // Applies (enabled=true) or cleanly restores identity (enabled=false) fullscreen color matrix.
    // strengthPct is clamped to [1, 100] (Mired 6500K -> 4000K); tint is clamped to [-20, 20] (rose <-> green Duv axis).
    bool Apply(bool enabled, int strengthPct, int tint = 0);

    // Re-applies the active color matrix after WM_DISPLAYCHANGE or system resume. No-op when disabled.
    bool RefreshIfActive();

    // Guaranteed reversible teardown: restores identity matrix and calls MagUninitialize().
    void Shutdown();

    bool IsEnabled() const { return enabled_; }
    int  StrengthPct() const { return strengthPct_; }
    int  Tint() const { return tint_; }

    // Pure read-only check of Windows Night Light active state (HKCU CloudStore, KEY_QUERY_VALUE only, cached).
    bool IsWindowsNightLightActive();

    // Mired curve helper matching turbox-ui-baseline.html 1:1 (0%=6500K, 30%=5470K, 100%=4000K).
    static int  StrengthToKelvin(int strengthPct);
    static void ComputeRgbGains(int strengthPct, int tint, float& outR, float& outG, float& outB);

    // Side-effect-free probe (initializes Magnification API, queries current effect without modifying it, uninitializes).
    static bool Probe(std::wstring& outReport);

private:
    static bool QueryWindowsNightLightActiveNow();
    bool ApplyMatrixFor(int clampedPct, int clampedTint);
    bool EnsureMagInitialized();

    bool      magInitialized_     = false;
    bool      enabled_            = false;
    int       strengthPct_        = 30;
    int       tint_               = 0;
    bool      nightLightCached_   = false;
    ULONGLONG nightLightCacheMs_  = 0;
};

} // namespace turbox
