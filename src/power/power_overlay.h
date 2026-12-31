// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#pragma once
#include <windows.h>
#include <string>

#include "../core/settings.h"

namespace turbox {

enum class OverlayKind {
    Unknown,
    BetterBattery,
    Balanced,
    BestPerformance
};

class PowerOverlayController {
public:
    PowerOverlayController();
    ~PowerOverlayController();

    bool Initialize();
    void Update(const AppSettings& settings, bool onBattery, bool heavyForeground, double cpuTotalPct, double maxCorePct);
    void RestoreOriginal();

    OverlayKind CurrentOverlay() const { return current_; }
    bool IsSupported() const { return supported_; }
    bool HasUnrestoredOtherSide() const;
    static const wchar_t* OverlayDisplayName(OverlayKind k);

    static bool Probe(std::wstring& outReport);

private:
    using FnGetOverlay = DWORD(WINAPI*)(GUID*);
    using FnSetOverlay = DWORD(WINAPI*)(const GUID*);

    OverlayKind ReadCurrentOverlay() const;
    bool ApplyOverlay(OverlayKind target, bool onBattery);

    HMODULE      hPowrProf_      = nullptr;
    FnGetOverlay fnGetActual_    = nullptr;
    FnGetOverlay fnGetEffective_ = nullptr;
    FnSetOverlay fnSet_          = nullptr;
    bool         supported_      = false;

    OverlayKind  originalAc_     = OverlayKind::Unknown;
    OverlayKind  originalDc_     = OverlayKind::Unknown;
    bool         hasOriginalAc_  = false;
    bool         hasOriginalDc_  = false;
    bool         changedAc_      = false;
    bool         changedDc_      = false;
    OverlayKind  current_        = OverlayKind::Unknown;

    ULONGLONG    heavyHoldUntil_ = 0;
    ULONGLONG    lastAppliedMs_  = 0;
    OverlayKind  pendingTarget_  = OverlayKind::Unknown;
    ULONGLONG    pendingSinceMs_ = 0;
};

} // namespace turbox
