// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#include "scheduler.h"
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <tlhelp32.h>
#include <wrl/client.h>
#include <algorithm>
#include <cwctype>
#include <map>
#include <sstream>

#ifndef PROCESS_POWER_THROTTLING_EXECUTION_SPEED
#define PROCESS_POWER_THROTTLING_EXECUTION_SPEED 0x1
#endif
#ifndef PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION
#define PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION 0x4
#endif

namespace turbox {

using Microsoft::WRL::ComPtr;

namespace {

std::wstring ToLower(std::wstring s) {
    for (auto& ch : s) ch = static_cast<wchar_t>(std::towlower(ch));
    return s;
}

std::wstring StripExe(const std::wstring& name) {
    std::wstring lo = ToLower(name);
    if (lo.size() > 4 && lo.compare(lo.size() - 4, 4, L".exe") == 0) {
        lo.resize(lo.size() - 4);
    }
    return lo;
}

bool SameFileTime(const FILETIME& a, const FILETIME& b) {
    return a.dwLowDateTime == b.dwLowDateTime && a.dwHighDateTime == b.dwHighDateTime;
}

const std::unordered_set<std::wstring>& CriticalExemptSet() {
    static const std::unordered_set<std::wstring> kSet = {
        L"system", L"registry", L"idle", L"smss", L"csrss", L"wininit", L"winlogon",
        L"services", L"lsass", L"lsaiso", L"svchost", L"dwm", L"fontdrvhost", L"sihost",
        L"explorer", L"ctfmon", L"textinputhost", L"shellexperiencehost",
        L"startmenuexperiencehost", L"shellhost", L"lockapp", L"runtimebroker",
        L"taskhostw", L"conhost", L"openconsole", L"dllhost", L"smartscreen",
        L"audiodg", L"rtkauduservice64", L"qcdpps", L"osd_daemon",
        L"applicationframehost", L"systemsettings", L"taskmgr", L"perfmon",
        L"wetype_server",
        // Corporate VPN / EDR / Defender / Security agents
        L"globalsecureaccessclient", L"pangpa", L"pangps", L"msmpeng",
        L"mpdefendercoreservice", L"securityhealthservice", L"defendersessionhelper",
        L"dlpuseragent", L"sensecncproxy", L"mssense", L"alertusdesktopalert",
        L"mspcmanagerservice",
        // Echo / Turbo X utilities
        L"echotemp", L"echotouch", L"echoturbo", L"echoturbox", L"turbox",
        // Compilers, shells, and interactive AI/dev agents
        L"cl", L"link", L"msbuild", L"rc", L"cmake", L"ninja", L"cargo", L"rustc", L"go", L"git",
        L"pwsh", L"powershell", L"cmd", L"windowsterminal",
        L"copilot", L"copilot-runtime", L"agency", L"extension-host", L"computer-use-mcp"
    };
    return kSet;
}

const std::unordered_set<std::wstring>& HeavyWorkloadSet() {
    static const std::unordered_set<std::wstring> kSet = {
        L"code", L"devenv", L"cl", L"link", L"msbuild", L"cmake", L"ninja",
        L"cargo", L"rustc", L"go", L"python", L"node", L"pwsh", L"windowsterminal",
        L"ffmpeg", L"handbrake", L"blender", L"obs64", L"photoshop", L"lightroom",
        L"premiere", L"resolve", L"afterfx", L"capcut", L"jianyingpro",
        L"teams", L"ms-teams", L"zoom", L"wemeetapp", L"feishu", L"lark", L"dingtalk",
        L"potplayermini64", L"vlc", L"mpv"
    };
    return kSet;
}

const std::unordered_set<std::wstring>& AlwaysBgHogSet() {
    static const std::unordered_set<std::wstring> kSet = {
        L"wetype_update", L"wetype_renderer",
        L"nutstoreclient", L"nutstore.windowshook", L"nutstore_watchdog", L"nutstore.comlocalserver",
        L"widgetboard", L"widgetservice", L"microsoftstartfeedprovider",
        L"searchhost", L"searchprotocolhost", L"searchindexer",
        L"crashpad_handler", L"gameviewer", L"crossdeviceresume",
        L"onedrive", L"googleupdate", L"microsoftedgeupdate"
    };
    return kSet;
}

struct ChildFindCtx {
    DWORD parentPid = 0;
    DWORD childPid  = 0;
};

BOOL CALLBACK FindUwpChildProc(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<ChildFindCtx*>(lp);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != 0 && pid != ctx->parentPid) {
        ctx->childPid = pid;
        return FALSE;
    }
    return TRUE;
}

} // namespace

SmartScheduler::SmartScheduler() {
    selfPid_ = GetCurrentProcessId();
}

SmartScheduler::~SmartScheduler() {
    Shutdown();
}

bool SmartScheduler::Initialize() {
    DiscoverClusters();
    HWND fg = GetForegroundWindow();
    if (fg) OnForegroundChanged(fg);
    return !clusters_.empty();
}

void SmartScheduler::Shutdown() {
    RestoreAll();
}

HANDLE SmartScheduler::OpenProcessForControl(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_SET_INFORMATION, FALSE, pid);
    if (!h) {
        h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_SET_LIMITED_INFORMATION, FALSE, pid);
    }
    return h;
}

void SmartScheduler::DiscoverClusters() {
    clusters_.clear();
    effClusterCpuSets_.clear();
    effClusterIndex_ = 0;

    ULONG len = 0;
    GetSystemCpuSetInformation(nullptr, 0, &len, nullptr, 0);
    if (len == 0) return;

    std::vector<BYTE> buf(len);
    if (!GetSystemCpuSetInformation(reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buf.data()), len, &len, nullptr, 0)) {
        return;
    }

    std::map<std::pair<WORD, BYTE>, ClusterTopology> byGroupLlc;
    ULONG offset = 0;
    while (offset < len) {
        auto* info = reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buf.data() + offset);
        if (info->Size == 0) break;
        if (info->Type == CpuSetInformation) {
            const auto& cs = info->CpuSet;
            auto key = std::make_pair(cs.Group, cs.LastLevelCacheIndex);
            auto& entry = byGroupLlc[key];
            entry.group           = cs.Group;
            entry.llcIndex        = cs.LastLevelCacheIndex;
            entry.efficiencyClass = cs.EfficiencyClass;
            entry.cpuSetIds.push_back(cs.Id);
            entry.logicalCpus.push_back(cs.LogicalProcessorIndex);
        }
        offset += info->Size;
    }

    int idx = 0;
    BYTE lowestEff = 255;
    for (auto& [key, topo] : byGroupLlc) {
        topo.clusterIndex = idx;
        if (topo.efficiencyClass < lowestEff) {
            lowestEff = topo.efficiencyClass;
            effClusterIndex_ = idx;
        }
        clusters_.push_back(std::move(topo));
        ++idx;
    }

    if (!clusters_.empty() && effClusterIndex_ < static_cast<int>(clusters_.size())) {
        effClusterCpuSets_ = clusters_[effClusterIndex_].cpuSetIds;
    }
}

DWORD SmartScheduler::ResolveRealForegroundPid(HWND hwnd) {
    if (!hwnd) return 0;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0) return 0;

    std::wstring exe = GetProcessExeNameLower(pid);
    if (exe == L"applicationframehost") {
        ChildFindCtx ctx{ pid, 0 };
        EnumChildWindows(hwnd, FindUwpChildProc, reinterpret_cast<LPARAM>(&ctx));
        if (ctx.childPid != 0) return ctx.childPid;
    }
    return pid;
}

std::wstring SmartScheduler::GetProcessExeNameLower(DWORD pid, HANDLE hProc) {
    HANDLE h = hProc;
    bool closeMe = false;
    if (!h) {
        h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!h) return L"";
        closeMe = true;
    }
    wchar_t path[MAX_PATH * 2]{};
    DWORD sz = static_cast<DWORD>(std::size(path));
    std::wstring res;
    if (QueryFullProcessImageNameW(h, 0, path, &sz)) {
        std::wstring full(path, sz);
        auto pos = full.find_last_of(L"\\/");
        std::wstring base = (pos == std::wstring::npos) ? full : full.substr(pos + 1);
        res = StripExe(base);
    }
    if (closeMe) CloseHandle(h);
    return res;
}

bool SmartScheduler::IsCriticalExempt(const std::wstring& exeLower) {
    return exeLower.empty() || CriticalExemptSet().count(exeLower) > 0;
}

bool SmartScheduler::IsHeavyWorkloadExe(const std::wstring& exeLower) {
    return HeavyWorkloadSet().count(exeLower) > 0;
}

bool SmartScheduler::IsAlwaysBackgroundHog(const std::wstring& exeLower) {
    return AlwaysBgHogSet().count(exeLower) > 0;
}

std::unordered_set<DWORD> SmartScheduler::QueryActiveAudioPids() const {
    std::unordered_set<DWORD> active;
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                IID_PPV_ARGS(enumerator.GetAddressOf())))) {
        return active;
    }

    ComPtr<IMMDeviceCollection> collection;
    if (FAILED(enumerator->EnumAudioEndpoints(eAll, DEVICE_STATE_ACTIVE, collection.GetAddressOf())) || !collection) {
        return active;
    }

    UINT devCount = 0;
    if (FAILED(collection->GetCount(&devCount))) return active;

    for (UINT d = 0; d < devCount; ++d) {
        ComPtr<IMMDevice> device;
        if (FAILED(collection->Item(d, device.GetAddressOf())) || !device) continue;

        ComPtr<IAudioSessionManager2> mgr;
        if (FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                                    reinterpret_cast<void**>(mgr.GetAddressOf()))) || !mgr) {
            continue;
        }
        ComPtr<IAudioSessionEnumerator> sessEnum;
        if (FAILED(mgr->GetSessionEnumerator(sessEnum.GetAddressOf())) || !sessEnum) {
            continue;
        }
        int count = 0;
        if (FAILED(sessEnum->GetCount(&count))) continue;
        for (int i = 0; i < count; ++i) {
            ComPtr<IAudioSessionControl> ctrl;
            if (FAILED(sessEnum->GetSession(i, ctrl.GetAddressOf())) || !ctrl) continue;
            AudioSessionState st = AudioSessionStateInactive;
            if (SUCCEEDED(ctrl->GetState(&st)) && st == AudioSessionStateActive) {
                ComPtr<IAudioSessionControl2> ctrl2;
                if (SUCCEEDED(ctrl.As(&ctrl2)) && ctrl2) {
                    DWORD pid = 0;
                    if (SUCCEEDED(ctrl2->GetProcessId(&pid)) && pid != 0) {
                        active.insert(pid);
                    }
                }
            }
        }
    }
    return active;
}

void SmartScheduler::OnForegroundChanged(HWND fgHwnd) {
    DWORD pid = ResolveRealForegroundPid(fgHwnd);
    if (pid == 0) return;

    std::wstring exe = GetProcessExeNameLower(pid);
    fgPid_ = pid;
    if (!exe.empty()) {
        fgExeLower_ = exe;
        heavyFg_    = IsHeavyWorkloadExe(exe);
        lastForegroundTimeMs_[exe] = GetTickCount64();
        RestoreByExeName(exe);
    }
}

void SmartScheduler::RestoreByExeName(const std::wstring& exeLower) {
    if (exeLower.empty()) return;
    for (auto it = throttled_.begin(); it != throttled_.end(); ) {
        if (it->second.exeNameLower == exeLower) {
            if (RestorePid(it->first, it->second)) {
                it = throttled_.erase(it);
            } else {
                it->second.restorePending = true;
                ++it;
            }
        } else {
            ++it;
        }
    }
}

void SmartScheduler::RetryPendingRestores() {
    for (auto it = throttled_.begin(); it != throttled_.end(); ) {
        if (it->second.restorePending) {
            if (RestorePid(it->first, it->second)) {
                it = throttled_.erase(it);
                continue;
            }
        }
        ++it;
    }
}

bool SmartScheduler::ApplyThrottle(DWORD pid, const std::wstring& exeLower, bool wantThrottle, bool wantConsolidate) {
    if (pid == 0 || pid == selfPid_) return false;
    if (!wantThrottle && !wantConsolidate) return false;

    auto existingIt = throttled_.find(pid);
    if (existingIt != throttled_.end() && existingIt->second.restorePending) {
        return false;
    }

    HANDLE h = OpenProcessForControl(pid);
    if (!h) return false;

    FILETIME ct{}, et{}, kt{}, ut{};
    if (!GetProcessTimes(h, &ct, &et, &kt, &ut)) {
        CloseHandle(h);
        return false;
    }

    bool isUpdate = (existingIt != throttled_.end() && SameFileTime(ct, existingIt->second.createTime));
    OriginalState orig = isUpdate ? existingIt->second : OriginalState{};
    if (!isUpdate) {
        orig.createTime    = ct;
        orig.exeNameLower  = exeLower;
        orig.throttledAtMs = GetTickCount64();
    }

    bool changedNow = false;

    if (wantThrottle && !orig.throttleApplied) {
        PROCESS_POWER_THROTTLING_STATE curState{};
        curState.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
        if (GetProcessInformation(h, ProcessPowerThrottling, &curState, sizeof(curState))) {
            PROCESS_POWER_THROTTLING_STATE desired{};
            desired.Version     = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
            desired.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
            desired.StateMask   = PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
            if (SetProcessInformation(h, ProcessPowerThrottling, &desired, sizeof(desired)) != FALSE) {
                orig.origThrottle    = curState;
                orig.throttleApplied = true;
                changedNow           = true;
            }
        }
    }

    if (wantConsolidate && !orig.cpuSetApplied && clusters_.size() > 1 && !effClusterCpuSets_.empty()) {
        ULONG reqCount = 0;
        SetLastError(ERROR_SUCCESS);
        BOOL q1 = GetProcessDefaultCpuSets(h, nullptr, 0, &reqCount);
        DWORD err1 = GetLastError();
        bool origCpuReadOk = false;
        std::vector<ULONG> snapCpuSets;

        if (q1 && reqCount == 0) {
            origCpuReadOk = true;
        } else if (reqCount > 0 && reqCount <= 128 && (q1 || err1 == ERROR_INSUFFICIENT_BUFFER)) {
            snapCpuSets.resize(reqCount);
            ULONG outCount = 0;
            if (GetProcessDefaultCpuSets(h, snapCpuSets.data(), reqCount, &outCount)) {
                snapCpuSets.resize(outCount);
                origCpuReadOk = true;
            }
        }

        if (origCpuReadOk) {
            if (SetProcessDefaultCpuSets(h, effClusterCpuSets_.data(),
                                         static_cast<ULONG>(effClusterCpuSets_.size())) != FALSE) {
                orig.origCpuSets   = std::move(snapCpuSets);
                orig.cpuSetApplied = true;
                changedNow         = true;
            }
        }
    }

    CloseHandle(h);
    if (changedNow) {
        throttled_[pid] = std::move(orig);
        return true;
    }
    return false;
}

bool SmartScheduler::RestoreCpuSetOnly(DWORD pid, OriginalState& orig) {
    if (!orig.cpuSetApplied) return true;
    HANDLE h = OpenProcessForControl(pid);
    if (!h) {
        if (GetLastError() == ERROR_INVALID_PARAMETER) { orig.cpuSetApplied = false; return true; }
        return false;
    }
    FILETIME ct{}, et{}, kt{}, ut{};
    DWORD exitCode = 0;
    if (!GetProcessTimes(h, &ct, &et, &kt, &ut) || !SameFileTime(ct, orig.createTime) ||
        (GetExitCodeProcess(h, &exitCode) && exitCode != STILL_ACTIVE)) {
        CloseHandle(h);
        orig.cpuSetApplied = false;
        return true;
    }
    BOOL ok = orig.origCpuSets.empty()
        ? SetProcessDefaultCpuSets(h, nullptr, 0)
        : SetProcessDefaultCpuSets(h, orig.origCpuSets.data(), static_cast<ULONG>(orig.origCpuSets.size()));
    CloseHandle(h);
    if (ok != FALSE) {
        orig.cpuSetApplied = false;
        return true;
    }
    return false;
}

bool SmartScheduler::RestorePid(DWORD pid, OriginalState& orig) {
    HANDLE h = OpenProcessForControl(pid);
    if (!h) {
        if (GetLastError() == ERROR_INVALID_PARAMETER) {
            orig.throttleApplied = false;
            orig.cpuSetApplied   = false;
            return true;
        }
        return false;
    }

    FILETIME ct{}, et{}, kt{}, ut{};
    DWORD exitCode = 0;
    if (!GetProcessTimes(h, &ct, &et, &kt, &ut) || !SameFileTime(ct, orig.createTime) ||
        (GetExitCodeProcess(h, &exitCode) && exitCode != STILL_ACTIVE)) {
        CloseHandle(h);
        orig.throttleApplied = false;
        orig.cpuSetApplied   = false;
        return true;
    }

    if (orig.throttleApplied) {
        PROCESS_POWER_THROTTLING_STATE st{};
        st.Version     = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
        st.ControlMask = orig.origThrottle.ControlMask;
        st.StateMask   = orig.origThrottle.StateMask;
        if (SetProcessInformation(h, ProcessPowerThrottling, &st, sizeof(st)) != FALSE) {
            orig.throttleApplied = false;
        }
    }

    if (orig.cpuSetApplied) {
        BOOL ok = orig.origCpuSets.empty()
            ? SetProcessDefaultCpuSets(h, nullptr, 0)
            : SetProcessDefaultCpuSets(h, orig.origCpuSets.data(), static_cast<ULONG>(orig.origCpuSets.size()));
        if (ok != FALSE) {
            orig.cpuSetApplied = false;
        }
    }

    CloseHandle(h);
    return (!orig.throttleApplied && !orig.cpuSetApplied);
}

void SmartScheduler::RestoreAll() {
    for (auto it = throttled_.begin(); it != throttled_.end(); ) {
        if (RestorePid(it->first, it->second)) {
            it = throttled_.erase(it);
        } else {
            it->second.restorePending = true;
            ++it;
        }
    }
}

void SmartScheduler::Tick(const AppSettings& settings, bool onBattery) {
    RetryPendingRestores();

    HWND fg = GetForegroundWindow();
    if (fg) {
        DWORD pid = ResolveRealForegroundPid(fg);
        if (pid != 0 && pid != fgPid_) {
            OnForegroundChanged(fg);
        } else if (!fgExeLower_.empty()) {
            lastForegroundTimeMs_[fgExeLower_] = GetTickCount64();
        }
    }

    const TurboMode activeMode = ActiveModeFor(settings, onBattery);

    // Contract Q1: Pause or Perf releases all background throttling cleanly without changing saved settings
    if (!settings.schedulerEnabled || !settings.bgThrottle || activeMode == TurboMode::Perf) {
        if (!throttled_.empty()) RestoreAll();
        lastAudioExemptCount_ = 0;
        return;
    }

    const ULONGLONG now = GetTickCount64();
    // Exact 6-state bijection grace periods:
    //   DC Quiet (old DC Eco)     = 6s
    //   DC Balance (old DC Auto)  = 12s
    //   AC Quiet / AC Balance     = 20s
    const ULONGLONG graceMs = onBattery
        ? ((activeMode == TurboMode::Quiet) ? 6000ULL : 12000ULL)
        : 20000ULL;
    const bool wantConsolidate = settings.clusterConsolidate && (clusters_.size() > 1);

    if (!wantConsolidate) {
        for (auto it = throttled_.begin(); it != throttled_.end(); ) {
            if (it->second.cpuSetApplied) {
                RestoreCpuSetOnly(it->first, it->second);
            }
            if (!it->second.throttleApplied && !it->second.cpuSetApplied) {
                it = throttled_.erase(it);
            } else {
                ++it;
            }
        }
    }

    auto audioPids = QueryActiveAudioPids();
    std::unordered_set<std::wstring> audioExes;
    for (DWORD apid : audioPids) {
        std::wstring aexe = GetProcessExeNameLower(apid);
        if (!aexe.empty()) audioExes.insert(aexe);
    }
    lastAudioExemptCount_ = static_cast<int>(audioExes.size());

    for (const auto& aexe : audioExes) {
        RestoreByExeName(aexe);
    }

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;

    std::unordered_set<DWORD> alivePids;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            DWORD pid = pe.th32ProcessID;
            alivePids.insert(pid);
            if (pid == 0 || pid == selfPid_ || pid == fgPid_) continue;

            std::wstring exeLower = StripExe(pe.szExeFile);
            if (IsCriticalExempt(exeLower)) continue;
            if (exeLower == fgExeLower_) continue;
            if (audioPids.count(pid) > 0 || audioExes.count(exeLower) > 0) continue;

            auto itFg = lastForegroundTimeMs_.find(exeLower);
            bool pastGrace = true;
            if (itFg != lastForegroundTimeMs_.end()) {
                pastGrace = (now - itFg->second) >= graceMs;
            } else if (!IsAlwaysBackgroundHog(exeLower)) {
                if (!onBattery) {
                    lastForegroundTimeMs_[exeLower] = now - (graceMs / 2);
                    pastGrace = false;
                }
            }

            if (pastGrace) {
                auto it = throttled_.find(pid);
                bool needWork = (it == throttled_.end()) ||
                                (!it->second.restorePending && (!it->second.throttleApplied || (wantConsolidate && !it->second.cpuSetApplied)));
                if (needWork) {
                    ApplyThrottle(pid, exeLower, true, wantConsolidate);
                }
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);

    for (auto it = throttled_.begin(); it != throttled_.end(); ) {
        if (alivePids.count(it->first) == 0) {
            it = throttled_.erase(it);
        } else {
            ++it;
        }
    }
}

SchedulerStats SmartScheduler::GetStats() const {
    SchedulerStats st;
    st.clusterCount      = static_cast<int>(clusters_.size());
    st.effClusterIndex   = effClusterIndex_;
    st.audioExemptCount  = lastAudioExemptCount_;
    st.foregroundAppName = fgExeLower_;
    st.heavyForeground   = heavyFg_;

    std::unordered_set<std::wstring> apps;
    for (const auto& [pid, rec] : throttled_) {
        if (rec.restorePending) {
            st.pendingRestoreCount++;
            continue;
        }
        st.managedProcessCount++;
        if (rec.throttleApplied) st.throttledProcessCount++;
        if (rec.cpuSetApplied)   st.consolidatedProcessCount++;
        apps.insert(rec.exeNameLower);
    }
    st.managedAppCount = static_cast<int>(apps.size());
    return st;
}

bool SmartScheduler::Probe(std::wstring& outReport) {
    SmartScheduler probe;
    bool ok = probe.Initialize();
    std::wostringstream ss;
    ss << L"Clusters=" << probe.clusters_.size() << L" (EffCluster=" << probe.effClusterIndex_ << L")";
    for (const auto& c : probe.clusters_) {
        ss << L" [CL" << c.clusterIndex << L": LLC=" << c.llcIndex
           << L" Eff=" << c.efficiencyClass << L" Cores=" << c.logicalCpus.size() << L"]";
    }
    auto audio = probe.QueryActiveAudioPids();
    ss << L", ActiveAudioPids=" << audio.size();
    outReport = ss.str();
    return ok;
}

} // namespace turbox
