// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#pragma once
#include <windows.h>
#include <pdh.h>
#include <deque>
#include <string>
#include <vector>

#include "../power/scheduler.h"
#include "honor_wmi.h"
#include "ufs_monitor.h"

namespace turbox {

struct TempStat {
    double current             = 0.0;
    double low                 = 999.0;
    double high                = -999.0;
    bool   valid               = false;
    bool   hasMinMax           = false;
    bool   stale               = false;
    int    consecutiveFailures = 0;

    void Update(double val) {
        current = val;
        if (!hasMinMax) {
            low = high = val;
            hasMinMax = true;
        } else {
            if (val < low)  low = val;
            if (val > high) high = val;
        }
        valid               = true;
        stale               = false;
        consecutiveFailures = 0;
    }

    void MarkReadFailure(int maxConsecutiveBeforeInvalid = 3) {
        if (++consecutiveFailures >= maxConsecutiveBeforeInvalid) {
            valid = false;
            stale = true;
        }
    }

    void ResetMinMax() {
        if (valid) {
            low = high = current;
            hasMinMax = true;
        } else {
            low = 999.0;
            high = -999.0;
            hasMinMax = false;
        }
    }
};

struct ClusterTelemetry {
    std::wstring        name;
    std::wstring        coreRange;
    bool                isEfficiency = false;
    TempStat            temp;
    double              powerW       = 0.0;
    bool                powerValid   = false;
    double              freqMhz      = 0.0;
    bool                freqValid    = false;
    double              loadPct      = 0.0; // aggregated average across all cores in cluster
    double              peakCorePct  = 0.0;
    bool                loadValid    = false;
    std::vector<double> coreLoads;
    std::vector<bool>   coreLoadsValid;
};

struct SystemTelemetry {
    std::wstring cpuName;

    bool   onBattery        = false;
    bool   charging         = false;
    int    batteryPct       = -1;
    double batteryRateW     = 0.0;
    bool   batteryRateValid = false;
    bool   batteryFromIoctl = false;

    double timerCurMs       = 0.0;
    double timerMinMs       = 0.0;
    double timerMaxMs       = 0.0;
    bool   timerValid       = false;

    TempStat pkgTemp;
    bool     pkgTempFromFallback = false;

    double sysPowerW        = 0.0;
    bool   sysPowerValid    = false;
    double gpuPowerW        = 0.0;
    bool   gpuPowerValid    = false;
    double cpuTotalPowerW   = 0.0;
    bool   cpuPowerValid    = false; // true ONLY when ALL clusters succeeded
    bool   cpuPowerPartial  = false;
    double cpuTotalLoadPct  = 0.0;
    double maxCoreLoadPct   = 0.0;
    bool   cpuLoadValid     = false;

    std::vector<ClusterTelemetry> clusters;

    // Native battery health & HONOR OemWMIMethod dual-fan / EC battery guard telemetry
    bool         hwWmiAuthorized    = false;
    bool         fansValid          = false;
    int          fan0Rpm            = 0;
    int          fan1Rpm            = 0;
    double       batteryHealthPct   = 0.0;
    double       batteryFullWh      = 0.0;
    double       batteryDesignWh    = 0.0;
    int          batteryCycleCount  = -1;
    std::wstring batteryVendor;
    double       batteryTempC       = 0.0;
    bool         batteryTempValid   = false;
    double       batteryVoltV       = 0.0;
    double       adapterVoltV       = 0.0;
    std::wstring batteryGuardMode   = L"off";
    int          batteryChargeStart = 0;
    int          batteryChargeEnd   = 100;
    bool         batteryChargeOnce  = false;

    // Zero-UAC native UFS 4.0 health, WriteBooster, link, ref temp & live I/O
    bool         ufsPresent         = false;
    std::wstring ufsModel;
    std::wstring ufsFirmware;
    std::wstring ufsMfgDate;
    std::wstring ufsSpecVer;
    int          ufsCapGb           = 0;
    int          ufsPreEol          = 0;
    std::wstring ufsWearText        = L"--";
    double       ufsRefTempC        = 0.0;
    bool         ufsRefTempValid    = false;
    bool         ufsThrottled       = false;
    int          ufsWbAvailPct      = -1;
    int          ufsWbSizeGb        = 0;
    std::wstring ufsWbWearText      = L"--";
    int          ufsLinkGear        = 0;
    int          ufsLinkLanes       = 0;
    double       ufsReadMBs         = 0.0;
    double       ufsWriteMBs        = 0.0;
    double       ufsLatencyMs       = 0.0;

    // 60-second memory ring buffers (30 points @ 2s sampling)
    static constexpr size_t kHistoryCapacity = 30;
    std::deque<double> tempHistory;
    std::deque<double> powerHistory;
    std::deque<double> fanHistory;
};

class TelemetryReader {
public:
    TelemetryReader();
    ~TelemetryReader();

    bool Initialize(const std::vector<ClusterTopology>& topology);
    void Sample();
    void ResetMinMax();
    bool RefreshHonorWmiAuth();
    bool SetBatteryGuardMode(const std::wstring& modeKey);
    bool SetBatteryChargeOnce(bool enable);
    const SystemTelemetry& Snapshot() const { return snap_; }

    static bool Probe(std::wstring& outReport);

private:
    struct ThermalCounter {
        PDH_HCOUNTER counter       = nullptr;
        bool         highPrecision = false;
    };

    static std::wstring ReadCpuName();
    bool AddThermalZone(const wchar_t* instanceName, ThermalCounter& out);
    double ReadThermalC(const ThermalCounter& tc) const;
    bool ReadPowerW(PDH_HCOUNTER c, double& outW) const;
    bool ReadDouble(PDH_HCOUNTER c, double& outVal) const;
    void ReadTimerResolution();
    void ReadPowerStatusAndBattery(double pdhBatW, bool pdhBatOk);
    void PushHistory(double tempC, bool tempOk, double sysW, bool sysOk);
    void SyncHonorWmiToSnapshot(bool pushFanHistory);
    void SyncUfsToSnapshot();

    PDH_HQUERY                                query_          = nullptr;
    PDH_HCOUNTER                              sysPower_       = nullptr;
    PDH_HCOUNTER                              gpuPower_       = nullptr;
    PDH_HCOUNTER                              batPower_       = nullptr;
    PDH_HCOUNTER                              totalCpu_       = nullptr;
    PDH_HCOUNTER                              ufsReadBytes_   = nullptr;
    PDH_HCOUNTER                              ufsWriteBytes_  = nullptr;
    PDH_HCOUNTER                              ufsAvgSecXfer_  = nullptr;
    ThermalCounter                            batThermal_;
    ThermalCounter                            ufsThermal_;
    std::vector<ThermalCounter>               pkgThermal_;
    std::vector<std::vector<ThermalCounter>>  clusterThermals_;
    std::vector<PDH_HCOUNTER>                 clusterPower_;
    std::vector<PDH_HCOUNTER>                 clusterFreq_;
    std::vector<std::vector<PDH_HCOUNTER>>    clusterCoreUtils_;
    std::vector<std::vector<int>>             clusterCoreFailStreak_;

    HonorWmiHardware                          honorWmi_;
    UfsMonitor                                ufs_;
    SystemTelemetry                           snap_;
    bool                                      initialized_     = false;
    ULONGLONG                                 lastPdhSampleMs_ = 0;
};

} // namespace turbox
