// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#include "power_overlay.h"

namespace turbox {

namespace {

constexpr GUID kGuidBetterBattery   = { 0x961cc777, 0x2547, 0x4f9d, { 0x81, 0x74, 0x7d, 0x86, 0x18, 0x1b, 0x8a, 0x7a } };
constexpr GUID kGuidBalanced        = { 0x00000000, 0x0000, 0x0000, { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 } };
constexpr GUID kGuidBestPerformance = { 0xded574b5, 0x45a0, 0x4f42, { 0x87, 0x37, 0x46, 0x34, 0x5c, 0x09, 0xc2, 0x38 } };

bool GuidEq(const GUID& a, const GUID& b) {
    return memcmp(&a, &b, sizeof(GUID)) == 0;
}

OverlayKind GuidToKind(const GUID& g) {
    if (GuidEq(g, kGuidBetterBattery))   return OverlayKind::BetterBattery;
    if (GuidEq(g, kGuidBalanced))        return OverlayKind::Balanced;
    if (GuidEq(g, kGuidBestPerformance)) return OverlayKind::BestPerformance;
    return OverlayKind::Unknown;
}

const GUID* KindToGuid(OverlayKind k) {
    switch (k) {
    case OverlayKind::BetterBattery:   return &kGuidBetterBattery;
    case OverlayKind::Balanced:        return &kGuidBalanced;
    case OverlayKind::BestPerformance: return &kGuidBestPerformance;
    default:                           return nullptr;
    }
}

} // namespace

PowerOverlayController::PowerOverlayController() = default;

PowerOverlayController::~PowerOverlayController() {
    RestoreOriginal();
    if (hPowrProf_) {
        FreeLibrary(hPowrProf_);
        hPowrProf_ = nullptr;
    }
}

bool PowerOverlayController::Initialize() {
    hPowrProf_ = LoadLibraryW(L"powrprof.dll");
    if (!hPowrProf_) return false;

    fnGetActual_    = reinterpret_cast<FnGetOverlay>(GetProcAddress(hPowrProf_, "PowerGetActualOverlayScheme"));
    fnGetEffective_ = reinterpret_cast<FnGetOverlay>(GetProcAddress(hPowrProf_, "PowerGetEffectiveOverlayScheme"));
    fnSet_          = reinterpret_cast<FnSetOverlay>(GetProcAddress(hPowrProf_, "PowerSetActiveOverlayScheme"));
    if ((!fnGetActual_ && !fnGetEffective_) || !fnSet_) return false;

    supported_ = true;
    current_ = ReadCurrentOverlay();

    SYSTEM_POWER_STATUS sps{};
    if (GetSystemPowerStatus(&sps)) {
        if (sps.ACLineStatus == 0) {
            originalDc_    = current_;
            hasOriginalDc_ = (current_ != OverlayKind::Unknown);
        } else {
            originalAc_    = current_;
            hasOriginalAc_ = (current_ != OverlayKind::Unknown);
        }
    }
    return true;
}

OverlayKind PowerOverlayController::ReadCurrentOverlay() const {
    if (!supported_) return OverlayKind::Unknown;
    GUID g{};
    if (fnGetActual_ && fnGetActual_(&g) == ERROR_SUCCESS) {
        return GuidToKind(g);
    }
    if (fnGetEffective_ && fnGetEffective_(&g) == ERROR_SUCCESS) {
        return GuidToKind(g);
    }
    return OverlayKind::Unknown;
}

bool PowerOverlayController::ApplyOverlay(OverlayKind target, bool onBattery) {
    if (!supported_ || !fnSet_) return false;
    const GUID* g = KindToGuid(target);
    if (!g) return false;

    OverlayKind actual = ReadCurrentOverlay();
    if (actual == target) {
        current_ = actual;
        return true;
    }
    DWORD rc = fnSet_(g);
    if (rc == ERROR_SUCCESS) {
        current_ = target;
        if (onBattery) changedDc_ = true; else changedAc_ = true;
        lastAppliedMs_ = GetTickCount64();
        return true;
    }
    return false;
}

bool PowerOverlayController::HasUnrestoredOtherSide() const {
    SYSTEM_POWER_STATUS sps{};
    if (!GetSystemPowerStatus(&sps)) return changedAc_ || changedDc_;
    bool onBattery = (sps.ACLineStatus == 0);
    return onBattery ? changedAc_ : changedDc_;
}

void PowerOverlayController::RestoreOriginal() {
    if (!supported_) return;
    SYSTEM_POWER_STATUS sps{};
    if (GetSystemPowerStatus(&sps)) {
        bool onBattery = (sps.ACLineStatus == 0);
        if (onBattery && changedDc_ && hasOriginalDc_) {
            if (ApplyOverlay(originalDc_, true)) changedDc_ = false;
        } else if (!onBattery && changedAc_ && hasOriginalAc_) {
            if (ApplyOverlay(originalAc_, false)) changedAc_ = false;
        }
    }
}

void PowerOverlayController::Update(const AppSettings& settings, bool onBattery, bool heavyForeground, double cpuTotalPct, double maxCorePct) {
    if (!supported_) return;

    OverlayKind actual = ReadCurrentOverlay();
    if (actual != OverlayKind::Unknown) {
        current_ = actual;
        if (onBattery && !hasOriginalDc_)  { originalDc_ = actual; hasOriginalDc_ = true; }
        if (!onBattery && !hasOriginalAc_) { originalAc_ = actual; hasOriginalAc_ = true; }
    }

    // Contract Q1: Pause restores original overlay without mutating user settings
    if (!settings.schedulerEnabled) {
        RestoreOriginal();
        pendingTarget_ = OverlayKind::Unknown;
        return;
    }

    const ULONGLONG now = GetTickCount64();
    const bool activeHeavyLoad = (maxCorePct >= 85.0) || (cpuTotalPct >= 38.0) ||
                                 (heavyForeground && (maxCorePct >= 30.0 || cpuTotalPct >= 15.0));
    if (activeHeavyLoad) {
        heavyHoldUntil_ = now + 10000ULL;
    }
    const bool inHeavyWindow = (now < heavyHoldUntil_);

    // Strict 6-state bijection to verified EchoTurbo 75c837e code paths:
    //   AC + Quiet   -> BetterBattery <-> Balanced (on heavy load)  [old AC + Auto + quietOnAc=1]
    //   AC + Balance -> Balanced                                     [old AC + Auto + quietOnAc=0]
    //   AC + Perf    -> BestPerformance                              [old AC + Performance]
    //   DC + Quiet   -> BetterBattery (locked)                       [old DC + Eco]
    //   DC + Balance -> BetterBattery <-> Balanced (on heavy load)   [old DC + Auto]
    //   DC + Perf    -> BestPerformance                              [old DC + Performance]
    const TurboMode mode = ActiveModeFor(settings, onBattery);
    OverlayKind desired = OverlayKind::Balanced;
    bool isDynamicMode = false;

    if (!onBattery) {
        switch (mode) {
        case TurboMode::Quiet:
            desired       = inHeavyWindow ? OverlayKind::Balanced : OverlayKind::BetterBattery;
            isDynamicMode = true;
            break;
        case TurboMode::Balance:
            desired = OverlayKind::Balanced;
            break;
        case TurboMode::Perf:
            desired = OverlayKind::BestPerformance;
            break;
        }
    } else {
        switch (mode) {
        case TurboMode::Quiet:
            desired = OverlayKind::BetterBattery;
            break;
        case TurboMode::Balance:
            desired       = inHeavyWindow ? OverlayKind::Balanced : OverlayKind::BetterBattery;
            isDynamicMode = true;
            break;
        case TurboMode::Perf:
            desired = OverlayKind::BestPerformance;
            break;
        }
    }

    if (desired == current_) {
        pendingTarget_ = OverlayKind::Unknown;
        return;
    }

    bool immediate = (!isDynamicMode) || (desired == OverlayKind::Balanced && current_ == OverlayKind::BetterBattery);
    if (immediate) {
        if (now - lastAppliedMs_ >= 1000ULL) {
            ApplyOverlay(desired, onBattery);
            pendingTarget_ = OverlayKind::Unknown;
        }
        return;
    }

    if (pendingTarget_ != desired) {
        pendingTarget_  = desired;
        pendingSinceMs_ = now;
        return;
    }
    if (now - pendingSinceMs_ >= 4000ULL) {
        ApplyOverlay(desired, onBattery);
        pendingTarget_ = OverlayKind::Unknown;
    }
}

const wchar_t* PowerOverlayController::OverlayDisplayName(OverlayKind k) {
    switch (k) {
    case OverlayKind::BetterBattery:   return L"最佳能效";
    case OverlayKind::Balanced:        return L"平衡";
    case OverlayKind::BestPerformance: return L"最佳性能";
    default:                           return L"未知";
    }
}

bool PowerOverlayController::Probe(std::wstring& outReport) {
    PowerOverlayController ctrl;
    bool ok = ctrl.Initialize();
    outReport = ok ? (std::wstring(L"Overlay API OK, current=") + OverlayDisplayName(ctrl.CurrentOverlay()))
                   : L"Overlay API unavailable";
    return ok;
}

} // namespace turbox
