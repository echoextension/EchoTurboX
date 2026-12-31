// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#pragma once
#include <windows.h>
#include <string>
#include <vector>

#include "../core/settings.h"

namespace turbox {

class DisplayRefreshController {
public:
    DisplayRefreshController();
    ~DisplayRefreshController();

    bool Initialize();
    void OnDisplayTopologyChanged();
    void RestoreOriginal();

    void Update(const AppSettings& settings, bool onBattery, bool forceImmediate = false);
    void OnAuto60Toggled(const AppSettings& settings, bool onBattery);
    bool SetManualHz(int hz);

    int  CurrentHz() const;
    int  LowHz()  const { return lowHz_; }
    int  HighHz() const { return highHz_; }
    bool SupportsDualHz() const { return hasInternalPanel_ && lowHz_ > 0 && highHz_ > lowHz_ && IsInternalPanelIndependent(); }
    bool IsInternalPanelIndependent(std::wstring* outGdiDevice = nullptr, UINT32* outActivePaths = nullptr) const;
    bool QueryHdrState(bool& outSupported, bool& outEnabled) const;
    bool SetHdrEnabled(bool enable);

    static bool Probe(std::wstring& outReport);

private:
    static bool IsInternalTechnology(DISPLAYCONFIG_VIDEO_OUTPUT_TECHNOLOGY tech);
    bool FindPreferredHdrTarget(LUID& outAdapterId, UINT32& outTargetId) const;
    bool FindInternalPanelDevice(std::wstring& outGdiDevice, std::wstring& outMonitorPath, bool& outIndependent, UINT32* outActivePaths = nullptr) const;
    bool ApplyHz(int targetHz, bool isAuto);
    static bool IsFullscreenOrPresentationActive();

    std::wstring internalDevice_;
    std::wstring internalMonitorPath_;
    bool         hasInternalPanel_ = false;
    int          width_            = 0;
    int          height_           = 0;
    int          lowHz_            = 0;
    int          highHz_           = 0;
    int          originalHz_       = 0;
    bool         autoChanged_      = false;
    bool         manualOverride_   = false;
    bool         lastPowerSource_  = false;
    bool         hasLastPowerSrc_  = false;
    ULONGLONG    lastSwitchMs_     = 0;
};

} // namespace turbox
