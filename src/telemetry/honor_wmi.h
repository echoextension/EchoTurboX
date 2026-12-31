// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#pragma once
#include <windows.h>
#include <wbemidl.h>
#include <array>
#include <cstdint>
#include <string>

namespace turbox {

struct HonorHardwareSnapshot {
    // Read-only native Windows battery health (always available without UAC)
    double       batteryHealthPct  = 0.0;
    double       batteryFullWh     = 0.0;
    double       batteryDesignWh   = 0.0;
    int          batteryCycleCount = -1;
    std::wstring batteryVendor;

    // Non-elevated HONOR OemWMIMethod telemetry & EC battery guard (requires one-time WMI ACL)
    bool         wmiClassPresent   = false;
    bool         wmiAuthorized     = false;

    bool         fansValid         = false;
    int          fan0Rpm           = 0;
    int          fan1Rpm           = 0;
    int          fan0TargetRpm     = 0;
    int          fan1TargetRpm     = 0;

    double       batteryVoltV      = 0.0;
    double       adapterVoltV      = 0.0;

    std::wstring batteryGuardMode  = L"off"; // "home" | "office" | "travel" | "off"
    int          batteryChargeStart = 0;
    int          batteryChargeEnd   = 100;
    bool         batteryChargeOnce  = false;
};

class HonorWmiHardware {
public:
    HonorWmiHardware();
    ~HonorWmiHardware();

    HonorWmiHardware(const HonorWmiHardware&) = delete;
    HonorWmiHardware& operator=(const HonorWmiHardware&) = delete;

    // Initializes native battery health and probes HONOR OemWMIMethod access (never prompts UAC).
    void Initialize();

    // Polls dual fans, battery/PD voltages, and periodically syncs EC thresholds & battery health.
    void Sample(bool forceEcSync = false);

    // Re-probes WMI authorization immediately (call after --grant-wmi-acl or --revoke-wmi-acl finishes).
    bool RefreshAuthorization();

    // Writes EC charge threshold preset ("home" 40-70, "office" 70-90, "travel" 95-100, "off" 0-100).
    bool SetBatteryGuardMode(const std::wstring& modeKey);

    // Toggles HONOR one-time full charge to 100% (valid under home/office presets).
    bool SetBatteryChargeOnce(bool enable);

    const HonorHardwareSnapshot& Snapshot() const { return snap_; }

    // One-time elevated CLI helpers (zero background services, zero scheduled tasks, 100% reversible).
    static std::wstring GetCurrentUserSidString();
    static bool GrantWmiAclForSid(const std::wstring& sid);
    static bool RevokeWmiAcl();

    // Diagnostics for --probe.
    static bool Probe(std::wstring& outReport);

private:
    bool EnsureWmiConnected();
    void ReleaseWmi();
    bool DiscoverInstancePath(bool& outAccessDenied);
    bool ExecOemFun(uint64_t cmd, std::array<uint8_t, 256>& outBuf, bool& outAccessDenied);
    void ReadNativeBatteryHealth();
    bool ReadNativeBatteryHealthIoctl();
    bool ReadNativeBatteryHealthWmi();
    void SyncEcBatteryThresholds();
    void ClearAuthorizedTelemetry();

    static std::wstring MapThresholdsToMode(int startPct, int endPct);

    IWbemServices*        svc_              = nullptr;
    IWbemClassObject*     inParamsDef_      = nullptr;
    std::wstring          instanceRelPath_;
    HonorHardwareSnapshot snap_;
    ULONGLONG             lastHealthReadMs_ = 0;
    ULONGLONG             lastEcSyncMs_     = 0;
    ULONGLONG             lastAuthProbeMs_  = 0;
};

} // namespace turbox
