// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "../core/settings.h"

namespace turbox {

struct ClusterTopology {
    int                clusterIndex    = 0;
    WORD               group           = 0;
    BYTE               llcIndex        = 0;
    BYTE               efficiencyClass = 0;
    std::vector<ULONG> cpuSetIds;
    std::vector<BYTE>  logicalCpus;
};

struct SchedulerStats {
    int          clusterCount             = 0;
    int          effClusterIndex          = 0;
    int          managedProcessCount      = 0;
    int          throttledProcessCount    = 0;
    int          consolidatedProcessCount = 0;
    int          pendingRestoreCount      = 0;
    int          managedAppCount          = 0;
    int          audioExemptCount         = 0;
    std::wstring foregroundAppName;
    bool         heavyForeground          = false;
};

class SmartScheduler {
public:
    SmartScheduler();
    ~SmartScheduler();

    bool Initialize();
    void Shutdown();

    void OnForegroundChanged(HWND fgHwnd);
    void Tick(const AppSettings& settings, bool onBattery);
    void RestoreAll();

    const std::vector<ClusterTopology>& Clusters() const { return clusters_; }
    SchedulerStats GetStats() const;

    static bool Probe(std::wstring& outReport);

private:
    struct OriginalState {
        FILETIME                       createTime{};
        std::wstring                   exeNameLower;
        bool                           throttleApplied = false;
        PROCESS_POWER_THROTTLING_STATE origThrottle{};
        bool                           cpuSetApplied   = false;
        std::vector<ULONG>             origCpuSets;
        bool                           restorePending  = false;
        ULONGLONG                      throttledAtMs   = 0;
    };

    static HANDLE OpenProcessForControl(DWORD pid);
    void DiscoverClusters();
    std::unordered_set<DWORD> QueryActiveAudioPids() const;
    static DWORD ResolveRealForegroundPid(HWND hwnd);
    static std::wstring GetProcessExeNameLower(DWORD pid, HANDLE hProc = nullptr);
    static bool IsCriticalExempt(const std::wstring& exeLower);
    static bool IsHeavyWorkloadExe(const std::wstring& exeLower);
    static bool IsAlwaysBackgroundHog(const std::wstring& exeLower);

    bool ApplyThrottle(DWORD pid, const std::wstring& exeLower, bool wantThrottle, bool wantConsolidate);
    bool RestorePid(DWORD pid, OriginalState& orig);
    bool RestoreCpuSetOnly(DWORD pid, OriginalState& orig);
    void RestoreByExeName(const std::wstring& exeLower);
    void RetryPendingRestores();

    std::vector<ClusterTopology> clusters_;
    std::vector<ULONG>           effClusterCpuSets_;
    int                          effClusterIndex_ = 0;

    DWORD                        fgPid_ = 0;
    std::wstring                 fgExeLower_;
    bool                         heavyFg_ = false;
    int                          lastAudioExemptCount_ = 0;

    std::unordered_map<std::wstring, ULONGLONG> lastForegroundTimeMs_;
    std::unordered_map<DWORD, OriginalState>    throttled_;
    DWORD                                       selfPid_ = 0;
};

} // namespace turbox
