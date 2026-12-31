// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#include "telemetry.h"
#include <winioctl.h>
#include <batclass.h>
#include <devguid.h>
#include <pdhmsg.h>
#include <setupapi.h>
#include <algorithm>
#include <cmath>
#include <cwctype>
#include <sstream>

namespace turbox {

namespace {

using FnNtQueryTimerResolution = LONG(NTAPI*)(PULONG, PULONG, PULONG);

std::wstring ToLower(std::wstring s) {
    for (auto& ch : s) ch = static_cast<wchar_t>(std::towlower(ch));
    return s;
}

std::vector<std::wstring> EnumPdhInstances(const wchar_t* objectName) {
    std::vector<std::wstring> result;
    DWORD counterLen = 0, instLen = 0;
    PDH_STATUS st = PdhEnumObjectItemsW(nullptr, nullptr, objectName, nullptr, &counterLen, nullptr, &instLen, PERF_DETAIL_WIZARD, 0);
    if (st != PDH_MORE_DATA || instLen == 0) return result;

    std::vector<wchar_t> counters(counterLen + 2, 0);
    std::vector<wchar_t> instances(instLen + 2, 0);
    st = PdhEnumObjectItemsW(nullptr, nullptr, objectName, counters.data(), &counterLen, instances.data(), &instLen, PERF_DETAIL_WIZARD, 0);
    if (st != ERROR_SUCCESS) return result;

    const wchar_t* p = instances.data();
    while (*p) {
        result.emplace_back(p);
        p += wcslen(p) + 1;
    }
    return result;
}

bool QueryBatteryRateWattsIoctl(double& outWatts, bool& outCharging) {
    outWatts    = 0.0;
    outCharging = false;

    HDEVINFO hdev = SetupDiGetClassDevsW(&GUID_DEVCLASS_BATTERY, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (hdev == INVALID_HANDLE_VALUE) return false;

    SP_DEVICE_INTERFACE_DATA did{};
    did.cbSize = sizeof(did);
    bool gotValid = false;

    for (DWORD idx = 0; SetupDiEnumDeviceInterfaces(hdev, nullptr, &GUID_DEVCLASS_BATTERY, idx, &did); ++idx) {
        DWORD reqSize = 0;
        SetupDiGetDeviceInterfaceDetailW(hdev, &did, nullptr, 0, &reqSize, nullptr);
        if (reqSize == 0) continue;

        std::vector<BYTE> buf(reqSize, 0);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buf.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(hdev, &did, detail, reqSize, nullptr, nullptr)) continue;

        HANDLE hBat = CreateFileW(detail->DevicePath, GENERIC_READ | GENERIC_WRITE,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hBat == INVALID_HANDLE_VALUE) continue;

        ULONG wait = 0, tag = 0;
        DWORD br = 0;
        if (DeviceIoControl(hBat, IOCTL_BATTERY_QUERY_TAG, &wait, sizeof(wait), &tag, sizeof(tag), &br, nullptr) && tag != 0) {
            BATTERY_WAIT_STATUS bws{};
            bws.BatteryTag = tag;
            BATTERY_STATUS bs{};
            if (DeviceIoControl(hBat, IOCTL_BATTERY_QUERY_STATUS, &bws, sizeof(bws), &bs, sizeof(bs), &br, nullptr)) {
                if (bs.PowerState & BATTERY_CHARGING) outCharging = true;
                if (bs.Rate != static_cast<LONG>(BATTERY_UNKNOWN_RATE)) {
                    double w = std::abs(static_cast<double>(bs.Rate)) / 1000.0;
                    if (std::isfinite(w) && w >= 0.0 && w <= 300.0) {
                        outWatts = w;
                        gotValid = true;
                    }
                }
            }
        }
        CloseHandle(hBat);
        if (gotValid) break;
    }

    SetupDiDestroyDeviceInfoList(hdev);
    return gotValid;
}

} // namespace

TelemetryReader::TelemetryReader() = default;

TelemetryReader::~TelemetryReader() {
    if (query_) {
        PdhCloseQuery(query_);
        query_ = nullptr;
    }
}

std::wstring TelemetryReader::ReadCpuName() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", 0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS) {
        wchar_t buf[256]{};
        DWORD sz = sizeof(buf), type = 0;
        if (RegQueryValueExW(key, L"ProcessorNameString", nullptr, &type, reinterpret_cast<BYTE*>(buf), &sz) == ERROR_SUCCESS && type == REG_SZ) {
            RegCloseKey(key);
            std::wstring s(buf);
            if (s.find(L"Snapdragon") != std::wstring::npos) {
                auto pos = s.find(L" - Qualcomm");
                if (pos != std::wstring::npos) s = s.substr(0, pos);
                size_t rpos;
                while ((rpos = s.find(L"(R)")) != std::wstring::npos) s.erase(rpos, 3);
            }
            while (!s.empty() && s.back() == L' ') s.pop_back();
            return s;
        }
        RegCloseKey(key);
    }
    return L"Snapdragon X Elite";
}

bool TelemetryReader::AddThermalZone(const wchar_t* instanceName, ThermalCounter& out) {
    std::wstring hpPath = std::wstring(L"\\Thermal Zone Information(") + instanceName + L")\\High Precision Temperature";
    if (PdhAddEnglishCounterW(query_, hpPath.c_str(), 0, &out.counter) == ERROR_SUCCESS) {
        out.highPrecision = true;
        return true;
    }
    std::wstring stdPath = std::wstring(L"\\Thermal Zone Information(") + instanceName + L")\\Temperature";
    if (PdhAddEnglishCounterW(query_, stdPath.c_str(), 0, &out.counter) == ERROR_SUCCESS) {
        out.highPrecision = false;
        return true;
    }
    return false;
}

double TelemetryReader::ReadThermalC(const ThermalCounter& tc) const {
    if (!tc.counter) return -999.0;
    PDH_FMT_COUNTERVALUE val{};
    if (PdhGetFormattedCounterValue(tc.counter, PDH_FMT_DOUBLE, nullptr, &val) != ERROR_SUCCESS) return -999.0;
    if (val.CStatus != PDH_CSTATUS_VALID_DATA && val.CStatus != PDH_CSTATUS_NEW_DATA) return -999.0;
    double c = tc.highPrecision ? (val.doubleValue / 10.0 - 273.15) : (val.doubleValue - 273.15);
    if (!std::isfinite(c) || c < 0.0 || c > 130.0) return -999.0;
    return c;
}

bool TelemetryReader::ReadPowerW(PDH_HCOUNTER c, double& outW) const {
    if (!c) return false;
    PDH_FMT_COUNTERVALUE val{};
    if (PdhGetFormattedCounterValue(c, PDH_FMT_DOUBLE, nullptr, &val) != ERROR_SUCCESS) return false;
    if (val.CStatus != PDH_CSTATUS_VALID_DATA && val.CStatus != PDH_CSTATUS_NEW_DATA) return false;
    double w = val.doubleValue / 1000.0;
    if (!std::isfinite(w) || w < 0.0 || w > 300.0) return false;
    outW = w;
    return true;
}

bool TelemetryReader::ReadDouble(PDH_HCOUNTER c, double& outVal) const {
    if (!c) return false;
    PDH_FMT_COUNTERVALUE val{};
    if (PdhGetFormattedCounterValue(c, PDH_FMT_DOUBLE, nullptr, &val) != ERROR_SUCCESS) return false;
    if (val.CStatus != PDH_CSTATUS_VALID_DATA && val.CStatus != PDH_CSTATUS_NEW_DATA) return false;
    if (!std::isfinite(val.doubleValue)) return false;
    outVal = val.doubleValue;
    return true;
}

void TelemetryReader::ReadTimerResolution() {
    static FnNtQueryTimerResolution fn = []() -> FnNtQueryTimerResolution {
        HMODULE h = GetModuleHandleW(L"ntdll.dll");
        return h ? reinterpret_cast<FnNtQueryTimerResolution>(GetProcAddress(h, "NtQueryTimerResolution")) : nullptr;
    }();
    snap_.timerValid = false;
    if (fn) {
        ULONG mn = 0, mx = 0, cur = 0;
        if (fn(&mn, &mx, &cur) == 0 && cur > 0) {
            snap_.timerMinMs = mn / 10000.0;
            snap_.timerMaxMs = mx / 10000.0;
            snap_.timerCurMs = cur / 10000.0;
            snap_.timerValid = true;
        }
    }
}

void TelemetryReader::ReadPowerStatusAndBattery(double pdhBatW, bool pdhBatOk) {
    SYSTEM_POWER_STATUS sps{};
    if (GetSystemPowerStatus(&sps)) {
        snap_.onBattery  = (sps.ACLineStatus == 0);
        snap_.batteryPct = (sps.BatteryLifePercent <= 100) ? static_cast<int>(sps.BatteryLifePercent) : -1;
        snap_.charging   = (!snap_.onBattery) && ((sps.BatteryFlag & 8) != 0) && (snap_.batteryPct < 100);
    }

    double ioctlW = 0.0;
    bool ioctlChg = false;
    if (QueryBatteryRateWattsIoctl(ioctlW, ioctlChg)) {
        snap_.batteryRateW     = ioctlW;
        snap_.batteryRateValid = true;
        snap_.batteryFromIoctl = true;
        if (!snap_.onBattery && ioctlChg && snap_.batteryPct < 100) snap_.charging = true;
    } else if (pdhBatOk) {
        snap_.batteryRateW     = pdhBatW;
        snap_.batteryRateValid = true;
        snap_.batteryFromIoctl = false;
    } else {
        snap_.batteryRateValid = false;
        snap_.batteryFromIoctl = false;
    }
}

void TelemetryReader::PushHistory(double tempC, bool tempOk, double sysW, bool sysOk) {
    if (tempOk) {
        if (snap_.tempHistory.empty()) {
            snap_.tempHistory.assign(SystemTelemetry::kHistoryCapacity, tempC);
        } else {
            snap_.tempHistory.push_back(tempC);
            while (snap_.tempHistory.size() > SystemTelemetry::kHistoryCapacity) {
                snap_.tempHistory.pop_front();
            }
        }
    }
    if (sysOk) {
        if (snap_.powerHistory.empty()) {
            snap_.powerHistory.assign(SystemTelemetry::kHistoryCapacity, sysW);
        } else {
            snap_.powerHistory.push_back(sysW);
            while (snap_.powerHistory.size() > SystemTelemetry::kHistoryCapacity) {
                snap_.powerHistory.pop_front();
            }
        }
    }
}

bool TelemetryReader::Initialize(const std::vector<ClusterTopology>& topology) {
    if (initialized_) return true;

    snap_.cpuName = ReadCpuName();

    if (PdhOpenQueryW(nullptr, 0, &query_) != ERROR_SUCCESS) {
        return false;
    }

    std::vector<ClusterTopology> topo = topology;
    if (topo.empty()) {
        DWORD totalCores = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
        if (totalCores == 0 || totalCores > 64) totalCores = 12;
        int nCl = (totalCores >= 12) ? 3 : ((totalCores >= 8) ? 2 : 1);
        int per = static_cast<int>(totalCores) / nCl;
        for (int c = 0; c < nCl; ++c) {
            ClusterTopology ct;
            ct.clusterIndex    = c;
            ct.group           = 0;
            ct.efficiencyClass = (c == 0) ? 0 : 1;
            int first = c * per;
            int last  = (c == nCl - 1) ? static_cast<int>(totalCores) : (first + per);
            for (int k = first; k < last; ++k) ct.logicalCpus.push_back(static_cast<BYTE>(k));
            topo.push_back(std::move(ct));
        }
    }

    BYTE minEff = 255;
    for (const auto& t : topo) {
        if (t.efficiencyClass < minEff) minEff = t.efficiencyClass;
    }

    const size_t nClusters = topo.size();
    snap_.clusters.clear();
    clusterThermals_.assign(nClusters, {});
    clusterPower_.assign(nClusters, nullptr);
    clusterFreq_.assign(nClusters, nullptr);
    clusterCoreUtils_.assign(nClusters, {});
    clusterCoreFailStreak_.assign(nClusters, {});

    for (size_t c = 0; c < nClusters; ++c) {
        const auto& t = topo[c];
        bool isEff = (t.efficiencyClass == minEff) && (nClusters > 1);
        int first = t.logicalCpus.empty() ? 0 : static_cast<int>(t.logicalCpus.front());
        int last  = t.logicalCpus.empty() ? 0 : static_cast<int>(t.logicalCpus.back());

        ClusterTelemetry ct;
        ct.isEfficiency = isEff;
        ct.name         = L"核心簇 " + std::to_wstring(t.clusterIndex);
        ct.coreRange    = L"C" + std::to_wstring(first) + L"–C" + std::to_wstring(last);
        ct.coreLoads.assign(t.logicalCpus.size(), 0.0);
        ct.coreLoadsValid.assign(t.logicalCpus.size(), false);
        snap_.clusters.push_back(std::move(ct));

        std::wstring pwrPath = L"\\Energy Meter(CPU_CLUSTER_" + std::to_wstring(t.clusterIndex) + L")\\Power";
        PdhAddEnglishCounterW(query_, pwrPath.c_str(), 0, &clusterPower_[c]);

        std::wstring freqPath = L"\\Processor Information(" + std::to_wstring(t.group) + L"," + std::to_wstring(first) + L")\\Processor Frequency";
        PdhAddEnglishCounterW(query_, freqPath.c_str(), 0, &clusterFreq_[c]);

        clusterCoreFailStreak_[c].assign(t.logicalCpus.size(), 0);
        for (BYTE cpu : t.logicalCpus) {
            PDH_HCOUNTER hc = nullptr;
            std::wstring utilPath = L"\\Processor Information(" + std::to_wstring(t.group) + L"," + std::to_wstring(cpu) + L")\\% Processor Utility";
            if (PdhAddEnglishCounterW(query_, utilPath.c_str(), 0, &hc) != ERROR_SUCCESS) {
                std::wstring fb = L"\\Processor(" + std::to_wstring(cpu) + L")\\% Processor Time";
                PdhAddEnglishCounterW(query_, fb.c_str(), 0, &hc);
            }
            clusterCoreUtils_[c].push_back(hc);
        }
    }

    // Discover Thermal Zones (Snapdragon X Elite: TZ98/TZ99 package, TZ0/1 CL0, TZ2/3 CL1, TZ4/5 CL2)
    auto tzInstances = EnumPdhInstances(L"Thermal Zone Information");
    auto findTz = [&](const std::wstring& suffix) -> std::wstring {
        std::wstring target = L"." + suffix;
        for (const auto& inst : tzInstances) {
            std::wstring lo = ToLower(inst);
            if (lo == suffix || (lo.size() >= target.size() && lo.compare(lo.size() - target.size(), target.size(), target) == 0)) {
                return inst;
            }
        }
        return L"";
    };

    for (const wchar_t* pkgName : { L"tz98", L"tz99" }) {
        std::wstring inst = findTz(pkgName);
        if (!inst.empty()) {
            ThermalCounter tc;
            if (AddThermalZone(inst.c_str(), tc)) pkgThermal_.push_back(tc);
        }
    }
    const wchar_t* clusterTzNames[3][2] = {
        { L"tz0", L"tz1" },
        { L"tz2", L"tz3" },
        { L"tz4", L"tz5" }
    };
    for (size_t c = 0; c < nClusters && c < 3; ++c) {
        for (int k = 0; k < 2; ++k) {
            std::wstring inst = findTz(clusterTzNames[c][k]);
            if (!inst.empty()) {
                ThermalCounter tc;
                if (AddThermalZone(inst.c_str(), tc)) clusterThermals_[c].push_back(tc);
            }
        }
    }

    if (pkgThermal_.empty()) {
        for (const wchar_t* direct : { L"\\_SB.TZ98", L"\\_SB.TZ99" }) {
            ThermalCounter tc;
            if (AddThermalZone(direct, tc)) pkgThermal_.push_back(tc);
        }
    }
    const wchar_t* directClusterTz[3][2] = {
        { L"\\_SB.TZ0", L"\\_SB.TZ1" },
        { L"\\_SB.TZ2", L"\\_SB.TZ3" },
        { L"\\_SB.TZ4", L"\\_SB.TZ5" }
    };
    for (size_t c = 0; c < nClusters && c < 3; ++c) {
        if (clusterThermals_[c].empty()) {
            for (int k = 0; k < 2; ++k) {
                ThermalCounter tc;
                if (AddThermalZone(directClusterTz[c][k], tc)) clusterThermals_[c].push_back(tc);
            }
        }
    }

    PdhAddEnglishCounterW(query_, L"\\Energy Meter(SYS)\\Power", 0, &sysPower_);
    PdhAddEnglishCounterW(query_, L"\\Energy Meter(GPU)\\Power", 0, &gpuPower_);
    PdhAddEnglishCounterW(query_, L"\\Power Meter(_Total)\\Power", 0, &batPower_);
    PdhAddEnglishCounterW(query_, L"\\Processor Information(_Total)\\% Processor Time", 0, &totalCpu_);

    // Battery cell temperature (TZ37, BIOS 65C Li-ion critical trip) & near-storage board reference (TZ35)
    {
        std::wstring batInst = findTz(L"tz37");
        if (!batInst.empty()) AddThermalZone(batInst.c_str(), batThermal_);
        else                  AddThermalZone(L"\\_SB.TZ37", batThermal_);

        std::wstring ufsInst = findTz(L"tz35");
        if (!ufsInst.empty()) AddThermalZone(ufsInst.c_str(), ufsThermal_);
        else                  AddThermalZone(L"\\_SB.TZ35", ufsThermal_);
    }

    // Zero-UAC native UFS 4.0 drive discovery + matching PhysicalDisk live I/O counters
    if (ufs_.Initialize()) {
        const int diskIdx = ufs_.Snapshot().diskIndex;
        if (diskIdx >= 0) {
            std::wstring prefix = std::to_wstring(diskIdx) + L" ";
            std::wstring exact  = std::to_wstring(diskIdx);
            std::wstring matchedInst;
            for (const auto& inst : EnumPdhInstances(L"PhysicalDisk")) {
                if (inst == exact || (inst.size() >= prefix.size() && inst.compare(0, prefix.size(), prefix) == 0)) {
                    matchedInst = inst;
                    break;
                }
            }
            if (!matchedInst.empty()) {
                std::wstring base = L"\\PhysicalDisk(" + matchedInst + L")\\";
                PdhAddEnglishCounterW(query_, (base + L"Disk Read Bytes/sec").c_str(), 0, &ufsReadBytes_);
                PdhAddEnglishCounterW(query_, (base + L"Disk Write Bytes/sec").c_str(), 0, &ufsWriteBytes_);
                PdhAddEnglishCounterW(query_, (base + L"Avg. Disk sec/Transfer").c_str(), 0, &ufsAvgSecXfer_);
            }
        }
    }

    // Warm-up sample
    PdhCollectQueryData(query_);
    lastPdhSampleMs_ = GetTickCount64();
    ReadTimerResolution();
    ReadPowerStatusAndBattery(0.0, false);

    honorWmi_.Initialize();
    SyncHonorWmiToSnapshot(true);
    SyncUfsToSnapshot();

    initialized_ = true;
    return true;
}

void TelemetryReader::SyncUfsToSnapshot() {
    const auto& u = ufs_.Snapshot();
    snap_.ufsPresent    = u.present;
    snap_.ufsModel      = u.model;
    snap_.ufsFirmware   = u.firmware;
    snap_.ufsMfgDate    = u.mfgDate;
    snap_.ufsSpecVer    = u.specVer;
    snap_.ufsCapGb      = u.capGb;
    snap_.ufsPreEol     = u.preEol;
    snap_.ufsWearText   = u.wearText;
    snap_.ufsThrottled  = u.throttled;
    snap_.ufsWbAvailPct = u.wbAvailPct;
    snap_.ufsWbSizeGb   = u.wbSizeGb;
    snap_.ufsWbWearText = u.wbWearText;
    snap_.ufsLinkGear   = u.linkGear;
    snap_.ufsLinkLanes  = u.linkLanes;
}

void TelemetryReader::SyncHonorWmiToSnapshot(bool pushFanHistory) {
    const auto& hw = honorWmi_.Snapshot();
    snap_.hwWmiAuthorized    = hw.wmiAuthorized;
    snap_.fansValid          = hw.fansValid;
    snap_.fan0Rpm            = hw.fan0Rpm;
    snap_.fan1Rpm            = hw.fan1Rpm;
    snap_.batteryHealthPct   = hw.batteryHealthPct;
    snap_.batteryFullWh      = hw.batteryFullWh;
    snap_.batteryDesignWh    = hw.batteryDesignWh;
    snap_.batteryCycleCount  = hw.batteryCycleCount;
    snap_.batteryVendor      = hw.batteryVendor;
    snap_.batteryVoltV       = hw.wmiAuthorized ? hw.batteryVoltV : 0.0;
    snap_.adapterVoltV       = (hw.wmiAuthorized && !snap_.onBattery) ? hw.adapterVoltV : 0.0;
    snap_.batteryGuardMode   = hw.batteryGuardMode;
    snap_.batteryChargeStart = hw.batteryChargeStart;
    snap_.batteryChargeEnd   = hw.batteryChargeEnd;
    snap_.batteryChargeOnce  = hw.batteryChargeOnce;

    if (!hw.wmiAuthorized) {
        snap_.fanHistory.clear();
    } else if (hw.fansValid && (pushFanHistory || snap_.fanHistory.empty())) {
        const double avgRpm = 0.5 * static_cast<double>(hw.fan0Rpm + hw.fan1Rpm);
        if (snap_.fanHistory.empty()) {
            snap_.fanHistory.assign(SystemTelemetry::kHistoryCapacity, avgRpm);
        } else {
            snap_.fanHistory.push_back(avgRpm);
            while (snap_.fanHistory.size() > SystemTelemetry::kHistoryCapacity) {
                snap_.fanHistory.pop_front();
            }
        }
    }
}

bool TelemetryReader::RefreshHonorWmiAuth() {
    bool ok = honorWmi_.RefreshAuthorization();
    SyncHonorWmiToSnapshot(true);
    return ok;
}

bool TelemetryReader::SetBatteryGuardMode(const std::wstring& modeKey) {
    bool ok = honorWmi_.SetBatteryGuardMode(modeKey);
    SyncHonorWmiToSnapshot(false);
    return ok;
}

bool TelemetryReader::SetBatteryChargeOnce(bool enable) {
    bool ok = honorWmi_.SetBatteryChargeOnce(enable);
    SyncHonorWmiToSnapshot(false);
    return ok;
}

void TelemetryReader::Sample() {
    if (!initialized_ || !query_) return;
    ReadTimerResolution();

    // Qualcomm Energy Meter hardware updates at ~1s cadence; avoid sub-second 0W glitches
    ULONGLONG now = GetTickCount64();
    if (lastPdhSampleMs_ != 0 && (now - lastPdhSampleMs_) < 1050ULL) {
        ReadPowerStatusAndBattery(0.0, false);
        SyncHonorWmiToSnapshot(false);
        return;
    }
    lastPdhSampleMs_ = now;

    if (PdhCollectQueryData(query_) != ERROR_SUCCESS) {
        snap_.pkgTemp.MarkReadFailure();
        snap_.sysPowerValid   = false;
        snap_.gpuPowerValid   = false;
        snap_.cpuPowerValid   = false;
        snap_.cpuPowerPartial = false;
        snap_.cpuLoadValid    = false;
        for (size_t c = 0; c < snap_.clusters.size(); ++c) {
            auto& cl = snap_.clusters[c];
            cl.temp.MarkReadFailure();
            cl.powerValid = false;
            cl.freqValid  = false;
            cl.loadValid  = false;
            for (size_t k = 0; k < clusterCoreFailStreak_[c].size(); ++k) {
                if (++clusterCoreFailStreak_[c][k] >= 2) {
                    cl.coreLoadsValid[k] = false;
                    cl.coreLoads[k]      = 0.0;
                }
            }
        }
        ReadPowerStatusAndBattery(0.0, false);
        return;
    }

    // 1. Cluster temperatures
    double maxClusterC = -999.0;
    for (size_t c = 0; c < snap_.clusters.size(); ++c) {
        double bestC = -999.0;
        for (const auto& tc : clusterThermals_[c]) {
            double v = ReadThermalC(tc);
            if (v > bestC) bestC = v;
        }
        if (bestC > 0.0) {
            snap_.clusters[c].temp.Update(bestC);
            if (bestC > maxClusterC) maxClusterC = bestC;
        } else {
            snap_.clusters[c].temp.MarkReadFailure();
        }
    }

    // 2. Package temperature (TZ98/TZ99 preferred, explicit fallback flag to maxClusterC)
    double pkgC = -999.0;
    for (const auto& tc : pkgThermal_) {
        double v = ReadThermalC(tc);
        if (v > pkgC) pkgC = v;
    }
    if (pkgC > 0.0) {
        snap_.pkgTempFromFallback = false;
        snap_.pkgTemp.Update(pkgC);
    } else if (maxClusterC > 0.0) {
        snap_.pkgTempFromFallback = true;
        snap_.pkgTemp.Update(maxClusterC);
    } else {
        snap_.pkgTemp.MarkReadFailure();
    }

    // 3. System / GPU / Battery / CPU cluster power + frequency + per-core load
    double sysW = 0.0;
    snap_.sysPowerValid = ReadPowerW(sysPower_, sysW);
    if (snap_.sysPowerValid) snap_.sysPowerW = sysW;

    double gpuW = 0.0;
    snap_.gpuPowerValid = ReadPowerW(gpuPower_, gpuW);
    if (snap_.gpuPowerValid) snap_.gpuPowerW = gpuW;

    double pdhBatW = 0.0;
    bool pdhBatOk = ReadPowerW(batPower_, pdhBatW);
    ReadPowerStatusAndBattery(pdhBatW, pdhBatOk);

    double totCpu = 0.0;
    if (ReadDouble(totalCpu_, totCpu)) {
        snap_.cpuTotalLoadPct = std::clamp(totCpu, 0.0, 100.0);
        snap_.cpuLoadValid    = true;
    } else {
        snap_.cpuLoadValid = false;
    }

    double cpuSum      = 0.0;
    bool allClustersOk = !snap_.clusters.empty();
    bool anyClusterOk  = false;
    double globalPeak  = 0.0;

    for (size_t c = 0; c < snap_.clusters.size(); ++c) {
        auto& cl = snap_.clusters[c];
        double pw = 0.0;
        if (ReadPowerW(clusterPower_[c], pw)) {
            cl.powerW     = pw;
            cl.powerValid = true;
            cpuSum += pw;
            anyClusterOk = true;
        } else {
            cl.powerValid = false;
            allClustersOk = false;
        }

        double fq = 0.0;
        if (ReadDouble(clusterFreq_[c], fq) && fq > 0.0) {
            cl.freqMhz   = fq;
            cl.freqValid = true;
        } else {
            cl.freqValid = false;
        }

        double sumLoad  = 0.0;
        double peakLoad = 0.0;
        int validCores  = 0;
        for (size_t k = 0; k < clusterCoreUtils_[c].size(); ++k) {
            double lv = 0.0;
            if (ReadDouble(clusterCoreUtils_[c][k], lv)) {
                lv = std::clamp(lv, 0.0, 100.0);
                cl.coreLoads[k]            = lv;
                cl.coreLoadsValid[k]       = true;
                clusterCoreFailStreak_[c][k] = 0;
                sumLoad += lv;
                if (lv > peakLoad) peakLoad = lv;
                ++validCores;
            } else if (++clusterCoreFailStreak_[c][k] >= 2) {
                cl.coreLoadsValid[k] = false;
                cl.coreLoads[k]      = 0.0;
            }
        }
        if (validCores > 0) {
            cl.loadPct     = sumLoad / static_cast<double>(validCores);
            cl.peakCorePct = peakLoad;
            cl.loadValid   = true;
            if (peakLoad > globalPeak) globalPeak = peakLoad;
        } else {
            cl.loadValid = false;
        }
    }

    snap_.cpuPowerValid   = allClustersOk;
    snap_.cpuPowerPartial = (!allClustersOk && anyClusterOk);
    snap_.cpuTotalPowerW  = allClustersOk ? cpuSum : 0.0;
    snap_.maxCoreLoadPct  = globalPeak;

    // Hero system power for 60s history: prefer battery discharge rate on DC if > 0.1W, else Energy Meter SYS
    bool useBatt = snap_.onBattery && snap_.batteryRateValid && snap_.batteryRateW > 0.1;
    double heroPwr = useBatt ? snap_.batteryRateW : snap_.sysPowerW;
    bool heroPwrOk = useBatt || snap_.sysPowerValid;
    PushHistory(snap_.pkgTemp.current, snap_.pkgTemp.valid, heroPwr, heroPwrOk);

    honorWmi_.Sample(false);
    SyncHonorWmiToSnapshot(true);

    // Battery cell temp (TZ37) & near-storage board reference temp (TZ35)
    {
        double bc = ReadThermalC(batThermal_);
        if (bc > 0.0 && bc < 110.0) {
            snap_.batteryTempC     = bc;
            snap_.batteryTempValid = true;
        }
        double uc = ReadThermalC(ufsThermal_);
        if (uc > 0.0 && uc < 120.0) {
            snap_.ufsRefTempC     = uc;
            snap_.ufsRefTempValid = true;
        }
    }

    // Native UFS dynamic attributes + live PhysicalDisk I/O
    if (ufs_.Snapshot().present) {
        ufs_.Sample(false);
        SyncUfsToSnapshot();

        double rBps = 0.0, wBps = 0.0, avgSec = 0.0;
        snap_.ufsReadMBs   = (ReadDouble(ufsReadBytes_, rBps) && rBps >= 0.0) ? (rBps / (1024.0 * 1024.0)) : 0.0;
        snap_.ufsWriteMBs  = (ReadDouble(ufsWriteBytes_, wBps) && wBps >= 0.0) ? (wBps / (1024.0 * 1024.0)) : 0.0;
        snap_.ufsLatencyMs = (ReadDouble(ufsAvgSecXfer_, avgSec) && avgSec >= 0.0 && avgSec < 10.0) ? (avgSec * 1000.0) : 0.0;
    }
}

void TelemetryReader::ResetMinMax() {
    snap_.pkgTemp.ResetMinMax();
    for (auto& cl : snap_.clusters) {
        cl.temp.ResetMinMax();
    }
}

bool TelemetryReader::Probe(std::wstring& outReport) {
    SmartScheduler sched;
    sched.Initialize();
    TelemetryReader tr;
    if (!tr.Initialize(sched.Clusters())) {
        outReport = L"Telemetry PDH init failed";
        return false;
    }
    Sleep(1150);
    tr.Sample();
    const auto& s = tr.Snapshot();
    std::wostringstream ss;
    ss << L"Power=" << (s.onBattery ? L"DC" : L"AC") << L" (" << s.batteryPct << L"%), "
       << L"PkgTemp=" << (s.pkgTemp.valid ? s.pkgTemp.current : -1.0) << L"C (fb=" << (s.pkgTempFromFallback ? 1 : 0) << L"), "
       << L"BatTemp=" << (s.batteryTempValid ? s.batteryTempC : -1.0) << L"C, "
       << L"UfsRefTemp=" << (s.ufsRefTempValid ? s.ufsRefTempC : -1.0) << L"C, "
       << L"Timer=" << (s.timerValid ? std::to_wstring(s.timerCurMs) + L"ms" : L"N/A") << L", "
       << L"SYS=" << (s.sysPowerValid ? s.sysPowerW : -1.0) << L"W, "
       << L"CPU=" << (s.cpuPowerValid ? s.cpuTotalPowerW : -1.0) << L"W, "
       << L"MaxCore=" << s.maxCoreLoadPct << L"%";
    outReport = ss.str();
    return s.pkgTemp.valid;
}

} // namespace turbox
