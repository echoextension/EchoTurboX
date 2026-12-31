// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#include "display_refresh.h"
#include <shellapi.h>
#include <algorithm>
#include <set>
#include <sstream>

namespace turbox {

namespace {

// Self-contained Win11 24H2+ DisplayConfig HDR v2 packets (wingdi.h types 15 & 16)
constexpr UINT32 kDcGetAdvancedColorInfo2 = 15;
constexpr UINT32 kDcSetHdrState           = 16;

struct DcGetAdvancedColorInfo2Packet {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    UINT32                           value; // bit4=hdrSupported, bit5=hdrUserEnabled
    DISPLAYCONFIG_COLOR_ENCODING     colorEncoding;
    UINT32                           bitsPerColorChannel;
    UINT32                           activeColorMode; // 0=SDR, 1=WCG, 2=HDR
};

struct DcSetHdrStatePacket {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    UINT32                           value; // bit0=enableHdr
};

} // namespace

DisplayRefreshController::DisplayRefreshController() = default;

DisplayRefreshController::~DisplayRefreshController() {
    RestoreOriginal();
}

bool DisplayRefreshController::IsInternalTechnology(DISPLAYCONFIG_VIDEO_OUTPUT_TECHNOLOGY tech) {
    return tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL ||
           tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED ||
           tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED ||
           tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS;
}

bool DisplayRefreshController::FindInternalPanelDevice(std::wstring& outGdiDevice, std::wstring& outMonitorPath, bool& outIndependent, UINT32* outActivePaths) const {
    outGdiDevice.clear();
    outMonitorPath.clear();
    outIndependent = false;
    if (outActivePaths) *outActivePaths = 0;

    UINT32 numPaths = 0, numModes = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &numPaths, &numModes) != ERROR_SUCCESS || numPaths == 0) {
        return false;
    }
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(numPaths);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(numModes);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &numPaths, paths.data(), &numModes, modes.data(), nullptr) != ERROR_SUCCESS) {
        return false;
    }
    if (outActivePaths) *outActivePaths = numPaths;

    int internalIdx = -1;
    for (UINT32 i = 0; i < numPaths; ++i) {
        if (IsInternalTechnology(paths[i].targetInfo.outputTechnology)) {
            internalIdx = static_cast<int>(i);
            break;
        }
    }
    if (internalIdx < 0) return false;

    const LUID   srcAdapter = paths[internalIdx].sourceInfo.adapterId;
    const UINT32 srcId      = paths[internalIdx].sourceInfo.id;

    // Distinguish Extended vs Clone: internal panel is independent iff no other active path shares its source.
    bool isCloned = false;
    for (UINT32 i = 0; i < numPaths; ++i) {
        if (static_cast<int>(i) == internalIdx) continue;
        const auto& other = paths[i].sourceInfo;
        if (other.adapterId.LowPart == srcAdapter.LowPart &&
            other.adapterId.HighPart == srcAdapter.HighPart &&
            other.id == srcId) {
            isCloned = true;
            break;
        }
    }

    DISPLAYCONFIG_SOURCE_DEVICE_NAME srcName{};
    srcName.header.type      = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
    srcName.header.size      = sizeof(srcName);
    srcName.header.adapterId = srcAdapter;
    srcName.header.id        = srcId;
    if (DisplayConfigGetDeviceInfo(&srcName.header) == ERROR_SUCCESS) {
        outGdiDevice = srcName.viewGdiDeviceName;
    }

    DISPLAYCONFIG_TARGET_DEVICE_NAME tgtName{};
    tgtName.header.type      = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
    tgtName.header.size      = sizeof(tgtName);
    tgtName.header.adapterId = paths[internalIdx].targetInfo.adapterId;
    tgtName.header.id        = paths[internalIdx].targetInfo.id;
    if (DisplayConfigGetDeviceInfo(&tgtName.header) == ERROR_SUCCESS) {
        outMonitorPath = tgtName.monitorDevicePath;
    }

    outIndependent = !isCloned && !outGdiDevice.empty();
    return !outGdiDevice.empty();
}

bool DisplayRefreshController::IsInternalPanelIndependent(std::wstring* outGdiDevice, UINT32* outActivePaths) const {
    std::wstring gdi, monPath;
    bool independent = false;
    if (!FindInternalPanelDevice(gdi, monPath, independent, outActivePaths) || !independent) {
        return false;
    }
    if (!internalMonitorPath_.empty() && !monPath.empty() && monPath != internalMonitorPath_) {
        return false;
    }
    if (outGdiDevice) *outGdiDevice = gdi;
    return true;
}

bool DisplayRefreshController::Initialize() {
    bool independent = false;
    hasInternalPanel_ = FindInternalPanelDevice(internalDevice_, internalMonitorPath_, independent);
    if (!hasInternalPanel_) return false;

    DEVMODEW cur{};
    cur.dmSize = sizeof(cur);
    if (!EnumDisplaySettingsW(internalDevice_.c_str(), ENUM_CURRENT_SETTINGS, &cur)) {
        hasInternalPanel_ = false;
        return false;
    }

    width_      = static_cast<int>(cur.dmPelsWidth);
    height_     = static_cast<int>(cur.dmPelsHeight);
    originalHz_ = static_cast<int>(cur.dmDisplayFrequency);

    std::set<int> rates;
    for (DWORD m = 0; ; ++m) {
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        if (!EnumDisplaySettingsW(internalDevice_.c_str(), m, &dm)) break;
        if (static_cast<int>(dm.dmPelsWidth) == width_ &&
            static_cast<int>(dm.dmPelsHeight) == height_ &&
            dm.dmBitsPerPel == cur.dmBitsPerPel &&
            dm.dmDisplayFrequency >= 48) {
            rates.insert(static_cast<int>(dm.dmDisplayFrequency));
        }
    }

    if (!rates.empty()) {
        lowHz_  = *rates.begin();
        highHz_ = *rates.rbegin();
    }
    return true;
}

void DisplayRefreshController::OnDisplayTopologyChanged() {
    if (!hasInternalPanel_ || lowHz_ <= 0 || highHz_ <= lowHz_) {
        Initialize();
        return;
    }
    std::wstring gdi, monPath;
    bool independent = false;
    if (FindInternalPanelDevice(gdi, monPath, independent)) {
        internalDevice_ = gdi;
        if (!monPath.empty()) internalMonitorPath_ = monPath;
    }
}

int DisplayRefreshController::CurrentHz() const {
    std::wstring dev, monPath;
    bool independent = false;
    if (FindInternalPanelDevice(dev, monPath, independent)) {
        DEVMODEW cur{};
        cur.dmSize = sizeof(cur);
        if (EnumDisplaySettingsW(dev.c_str(), ENUM_CURRENT_SETTINGS, &cur)) {
            return static_cast<int>(cur.dmDisplayFrequency);
        }
    }
    return (originalHz_ > 0) ? originalHz_ : 120;
}

bool DisplayRefreshController::IsFullscreenOrPresentationActive() {
    QUERY_USER_NOTIFICATION_STATE state = QUNS_ACCEPTS_NOTIFICATIONS;
    if (SUCCEEDED(SHQueryUserNotificationState(&state))) {
        if (state == QUNS_BUSY || state == QUNS_RUNNING_D3D_FULL_SCREEN || state == QUNS_PRESENTATION_MODE) {
            return true;
        }
    }
    return false;
}

bool DisplayRefreshController::ApplyHz(int targetHz, bool isAuto) {
    if (!SupportsDualHz() || targetHz <= 0) return false;
    std::wstring dev;
    if (!IsInternalPanelIndependent(&dev)) return false;

    DEVMODEW cur{};
    cur.dmSize = sizeof(cur);
    if (!EnumDisplaySettingsW(dev.c_str(), ENUM_CURRENT_SETTINGS, &cur)) return false;
    if (static_cast<int>(cur.dmDisplayFrequency) == targetHz) return true;

    cur.dmDisplayFrequency = static_cast<DWORD>(targetHz);
    cur.dmFields           = DM_DISPLAYFREQUENCY;

    LONG res = ChangeDisplaySettingsExW(dev.c_str(), &cur, nullptr, CDS_UPDATEREGISTRY, nullptr);
    if (res == DISP_CHANGE_SUCCESSFUL || res == DISP_CHANGE_RESTART) {
        if (isAuto) autoChanged_ = (targetHz != originalHz_);
        lastSwitchMs_ = GetTickCount64();
        return (res == DISP_CHANGE_SUCCESSFUL);
    }
    return false;
}

bool DisplayRefreshController::SetManualHz(int hz) {
    // Contract Q4: one-shot override for the current power session; does NOT modify auto60OnBattery
    if (!SupportsDualHz()) return false;
    int target = (hz <= lowHz_) ? lowHz_ : highHz_;
    manualOverride_ = true;
    autoChanged_    = false;
    return ApplyHz(target, false);
}

void DisplayRefreshController::OnAuto60Toggled(const AppSettings& settings, bool onBattery) {
    if (settings.auto60OnBattery && settings.schedulerEnabled) {
        manualOverride_ = false;
        Update(settings, onBattery, true);
    } else {
        if (autoChanged_ && !manualOverride_) {
            RestoreOriginal();
        }
    }
}

void DisplayRefreshController::Update(const AppSettings& settings, bool onBattery, bool forceImmediate) {
    if (!hasInternalPanel_ || lowHz_ <= 0 || highHz_ <= lowHz_) return;

    // Reset one-shot manual override whenever AC/DC power state flips
    if (!hasLastPowerSrc_ || lastPowerSource_ != onBattery) {
        lastPowerSource_ = onBattery;
        hasLastPowerSrc_ = true;
        manualOverride_  = false;
    }

    if (!settings.schedulerEnabled || !settings.auto60OnBattery) {
        if (autoChanged_ && !manualOverride_) {
            RestoreOriginal();
        }
        return;
    }

    if (manualOverride_ && !forceImmediate) return;
    if (!IsInternalPanelIndependent()) return;
    if (IsFullscreenOrPresentationActive()) return;

    ULONGLONG now = GetTickCount64();
    if (!forceImmediate && lastSwitchMs_ != 0 && (now - lastSwitchMs_) < 2000ULL) {
        return;
    }

    const TurboMode activeMode = ActiveModeFor(settings, onBattery);
    int targetHz = (activeMode == TurboMode::Perf) ? highHz_
                 : (onBattery ? lowHz_ : highHz_);
    if (CurrentHz() != targetHz) {
        ApplyHz(targetHz, true);
    }
}

void DisplayRefreshController::RestoreOriginal() {
    if (autoChanged_ && originalHz_ > 0 && IsInternalPanelIndependent()) {
        if (ApplyHz(originalHz_, false)) {
            autoChanged_ = false;
        }
    }
}

bool DisplayRefreshController::FindPreferredHdrTarget(LUID& outAdapterId, UINT32& outTargetId) const {
    UINT32 numPaths = 0, numModes = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &numPaths, &numModes) != ERROR_SUCCESS || numPaths == 0) {
        return false;
    }
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(numPaths);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(numModes);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &numPaths, paths.data(), &numModes, modes.data(), nullptr) != ERROR_SUCCESS || numPaths == 0) {
        return false;
    }

    int chosen = -1;
    for (UINT32 i = 0; i < numPaths; ++i) {
        if (IsInternalTechnology(paths[i].targetInfo.outputTechnology)) {
            chosen = static_cast<int>(i);
            break;
        }
    }
    if (chosen < 0) {
        for (UINT32 i = 0; i < numPaths; ++i) {
            UINT32 smIdx = paths[i].sourceInfo.modeInfoIdx;
            if (smIdx < numModes && modes[smIdx].infoType == DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE) {
                const auto& pos = modes[smIdx].sourceMode.position;
                if (pos.x == 0 && pos.y == 0) {
                    chosen = static_cast<int>(i);
                    break;
                }
            }
        }
    }
    if (chosen < 0) chosen = 0;

    outAdapterId = paths[chosen].targetInfo.adapterId;
    outTargetId  = paths[chosen].targetInfo.id;
    return true;
}

bool DisplayRefreshController::QueryHdrState(bool& outSupported, bool& outEnabled) const {
    outSupported = false;
    outEnabled   = false;
    LUID adapterId{};
    UINT32 targetId = 0;
    if (!FindPreferredHdrTarget(adapterId, targetId)) return false;

    DcGetAdvancedColorInfo2Packet ac2{};
    ac2.header.type      = static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(kDcGetAdvancedColorInfo2);
    ac2.header.size      = sizeof(ac2);
    ac2.header.adapterId = adapterId;
    ac2.header.id        = targetId;
    if (DisplayConfigGetDeviceInfo(&ac2.header) == ERROR_SUCCESS) {
        outSupported = ((ac2.value & 0x10u) != 0) && ((ac2.value & 0x08u) == 0);
        outEnabled   = (ac2.activeColorMode == 2u) || ((ac2.value & 0x20u) != 0);
        return true;
    }

    DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO ac{};
    ac.header.type      = DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO;
    ac.header.size      = sizeof(ac);
    ac.header.adapterId = adapterId;
    ac.header.id        = targetId;
    if (DisplayConfigGetDeviceInfo(&ac.header) == ERROR_SUCCESS) {
        outSupported = (ac.advancedColorSupported != 0) && (ac.advancedColorForceDisabled == 0);
        outEnabled   = (ac.advancedColorEnabled != 0);
        return true;
    }
    return false;
}

bool DisplayRefreshController::SetHdrEnabled(bool enable) {
    LUID adapterId{};
    UINT32 targetId = 0;
    if (!FindPreferredHdrTarget(adapterId, targetId)) return false;

    DcSetHdrStatePacket req2{};
    req2.header.type      = static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(kDcSetHdrState);
    req2.header.size      = sizeof(req2);
    req2.header.adapterId = adapterId;
    req2.header.id        = targetId;
    req2.value            = enable ? 1u : 0u;
    if (DisplayConfigSetDeviceInfo(&req2.header) == ERROR_SUCCESS) {
        return true;
    }

    DISPLAYCONFIG_SET_ADVANCED_COLOR_STATE req{};
    req.header.type               = DISPLAYCONFIG_DEVICE_INFO_SET_ADVANCED_COLOR_STATE;
    req.header.size               = sizeof(req);
    req.header.adapterId          = adapterId;
    req.header.id                 = targetId;
    req.enableAdvancedColor       = enable ? 1u : 0u;
    return DisplayConfigSetDeviceInfo(&req.header) == ERROR_SUCCESS;
}

bool DisplayRefreshController::Probe(std::wstring& outReport) {
    DisplayRefreshController ctrl;
    bool ok = ctrl.Initialize();
    bool hdrSup = false, hdrOn = false;
    ctrl.QueryHdrState(hdrSup, hdrOn);
    UINT32 activePaths = 0;
    bool indep = ctrl.IsInternalPanelIndependent(nullptr, &activePaths);
    std::wostringstream ss;
    ss << (ok ? L"Display OK (INTERNAL): " : L"Display FAIL: ")
       << ctrl.width_ << L"x" << ctrl.height_
       << L" current=" << ctrl.CurrentHz() << L"Hz"
       << L" range=[" << ctrl.lowHz_ << L".." << ctrl.highHz_ << L"Hz]"
       << L" activePaths=" << activePaths
       << L" independentInternal=" << (indep ? 1 : 0)
       << L" dualHz=" << (ctrl.SupportsDualHz() ? 1 : 0)
       << L" HDR=" << (hdrSup ? (hdrOn ? L"ON" : L"OFF") : L"N/A");
    outReport = ss.str();
    return ok;
}

} // namespace turbox
