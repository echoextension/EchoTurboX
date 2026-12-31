// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#include "controllers.h"
#include <winioctl.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <comdef.h>

namespace turbox {

using Microsoft::WRL::ComPtr;

namespace {

constexpr DWORD kIoctlVideoQueryDisplayBrightness = 0x00230498;

struct DisplayBrightnessData {
    BYTE ucDisplayPolicy;
    BYTE ucACBrightness;
    BYTE ucDCBrightness;
};

} // namespace

// ──────────────────── BrightnessController (Direct LCD Read + Closed-Loop Async WMI Writer) ────────────────────

BrightnessController::BrightnessController() = default;

BrightnessController::~BrightnessController() {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        stopWorker_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

int BrightnessController::QueryLcdDirect() {
    HANDLE h = CreateFileW(L"\\\\.\\LCD", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return -1;

    DisplayBrightnessData db{};
    DWORD ret = 0;
    BOOL ok = DeviceIoControl(h, kIoctlVideoQueryDisplayBrightness, nullptr, 0, &db, sizeof(db), &ret, nullptr);
    CloseHandle(h);
    if (!ok || ret < sizeof(db)) return -1;

    SYSTEM_POWER_STATUS sps{};
    bool onBattery = (GetSystemPowerStatus(&sps) && sps.ACLineStatus == 0);
    int val = onBattery ? static_cast<int>(db.ucDCBrightness) : static_cast<int>(db.ucACBrightness);
    return (val >= 0 && val <= 100) ? val : -1;
}

bool BrightnessController::Initialize() {
    int cur = QueryLcdDirect();
    bool ok = (cur >= 0);
    if (!ok) {
        ok = EnsureConnectedWorker();
        if (ok) cur = QueryCurrentWorker();
        services_.Reset();
        inParamsClass_.Reset();
        methodObjPath_.clear();
    }
    if (cur >= 0) {
        cachedLevel_.store(cur, std::memory_order_relaxed);
    }
    if (!worker_.joinable()) {
        stopWorker_ = false;
        worker_ = std::thread(&BrightnessController::WorkerLoop, this);
    }
    return ok && (cur >= 0);
}

bool BrightnessController::EnsureConnectedWorker() {
    if (services_ && inParamsClass_ && !methodObjPath_.empty()) return true;

    ComPtr<IWbemLocator> locator;
    if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(locator.GetAddressOf())))) {
        return false;
    }

    BSTR ns = SysAllocString(L"ROOT\\WMI");
    HRESULT hr = locator->ConnectServer(ns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, services_.ReleaseAndGetAddressOf());
    SysFreeString(ns);
    if (FAILED(hr) || !services_) return false;

    CoSetProxyBlanket(services_.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                      RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);

    BSTR clsName = SysAllocString(L"WmiMonitorBrightnessMethods");
    ComPtr<IWbemClassObject> clsObj;
    hr = services_->GetObject(clsName, 0, nullptr, clsObj.GetAddressOf(), nullptr);
    if (SUCCEEDED(hr) && clsObj) {
        BSTR mName = SysAllocString(L"WmiSetBrightness");
        clsObj->GetMethod(mName, 0, inParamsClass_.ReleaseAndGetAddressOf(), nullptr);
        SysFreeString(mName);
    }

    ComPtr<IEnumWbemClassObject> enumerator;
    hr = services_->CreateInstanceEnum(clsName, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, enumerator.GetAddressOf());
    SysFreeString(clsName);
    if (SUCCEEDED(hr) && enumerator) {
        // Drain to WBEM_S_FALSE so WMI never logs Event 5858
        for (;;) {
            ComPtr<IWbemClassObject> inst;
            ULONG ret = 0;
            HRESULT nhr = enumerator->Next(2000, 1, inst.GetAddressOf(), &ret);
            if (FAILED(nhr) || ret == 0) break;
            if (methodObjPath_.empty() && inst) {
                VARIANT vtPath;
                VariantInit(&vtPath);
                if (SUCCEEDED(inst->Get(L"__RELPATH", 0, &vtPath, nullptr, nullptr)) && vtPath.vt == VT_BSTR && vtPath.bstrVal) {
                    methodObjPath_ = vtPath.bstrVal;
                }
                VariantClear(&vtPath);
            }
        }
    }

    return services_ && inParamsClass_ && !methodObjPath_.empty();
}

int BrightnessController::QueryCurrentWorker() {
    int direct = QueryLcdDirect();
    if (direct >= 0) return direct;
    if (!EnsureConnectedWorker()) return -1;

    BSTR clsName = SysAllocString(L"WmiMonitorBrightness");
    ComPtr<IEnumWbemClassObject> enumerator;
    HRESULT hr = services_->CreateInstanceEnum(clsName, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, enumerator.GetAddressOf());
    SysFreeString(clsName);
    if (FAILED(hr) || !enumerator) return -1;

    int foundVal = -1;
    for (;;) {
        ComPtr<IWbemClassObject> inst;
        ULONG ret = 0;
        HRESULT nhr = enumerator->Next(1500, 1, inst.GetAddressOf(), &ret);
        if (FAILED(nhr) || ret == 0) break;
        if (foundVal < 0 && inst) {
            VARIANT vt;
            VariantInit(&vt);
            int val = -1;
            if (SUCCEEDED(inst->Get(L"CurrentBrightness", 0, &vt, nullptr, nullptr))) {
                if (vt.vt == VT_UI1) val = vt.bVal;
                else if (vt.vt == VT_I4) val = vt.lVal;
                else if (vt.vt == VT_UI4) val = static_cast<int>(vt.ulVal);
            }
            VariantClear(&vt);
            if (val >= 0 && val <= 100) foundVal = val;
        }
    }
    return foundVal;
}

bool BrightnessController::ApplyLevelWorker(int percent) {
    percent = std::clamp(percent, 0, 100);
    if (!EnsureConnectedWorker()) return false;

    ComPtr<IWbemClassObject> inInst;
    if (FAILED(inParamsClass_->SpawnInstance(0, inInst.GetAddressOf())) || !inInst) return false;

    VARIANT vtTimeout;
    VariantInit(&vtTimeout);
    vtTimeout.vt   = VT_I4;
    vtTimeout.lVal = 0;
    inInst->Put(L"Timeout", 0, &vtTimeout, 0);
    VariantClear(&vtTimeout);

    VARIANT vtBright;
    VariantInit(&vtBright);
    vtBright.vt   = VT_UI1;
    vtBright.bVal = static_cast<BYTE>(percent);
    inInst->Put(L"Brightness", 0, &vtBright, 0);
    VariantClear(&vtBright);

    BSTR objPath = SysAllocString(methodObjPath_.c_str());
    BSTR mName   = SysAllocString(L"WmiSetBrightness");
    ComPtr<IWbemClassObject> outInst;
    HRESULT hr = services_->ExecMethod(objPath, mName, 0, nullptr, inInst.Get(), outInst.GetAddressOf(), nullptr);
    SysFreeString(mName);
    SysFreeString(objPath);

    if (SUCCEEDED(hr)) {
        if (outInst) {
            VARIANT vtRet;
            VariantInit(&vtRet);
            if (SUCCEEDED(outInst->Get(L"ReturnValue", 0, &vtRet, nullptr, nullptr))) {
                if ((vtRet.vt == VT_I4 && vtRet.lVal != 0) || (vtRet.vt == VT_UI4 && vtRet.ulVal != 0)) {
                    VariantClear(&vtRet);
                    return false;
                }
            }
            VariantClear(&vtRet);
        }
        return true;
    }

    services_.Reset();
    inParamsClass_.Reset();
    methodObjPath_.clear();
    return false;
}

void BrightnessController::WorkerLoop() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    constexpr ULONGLONG kMinWriteGapMs   = 35;
    constexpr int       kSettleWaitMs    = 180;
    constexpr int       kLateCheckWaitMs = 240;
    constexpr int       kMaxVerifyRetry  = 3;

    ULONGLONG lastWriteDoneTick = 0;

    for (;;) {
        int target = -1;
        uint64_t gen = 0;
        {
            std::unique_lock<std::mutex> lk(mtx_);
            workerBusy_ = false;
            cv_.wait(lk, [&]() { return stopWorker_ || hasPendingSet_; });
            if (stopWorker_) break;

            ULONGLONG now = GetTickCount64();
            if (lastWriteDoneTick != 0 && (now - lastWriteDoneTick) < kMinWriteGapMs) {
                ULONGLONG waitMs = kMinWriteGapMs - (now - lastWriteDoneTick);
                cv_.wait_for(lk, std::chrono::milliseconds(waitMs), [&]() { return stopWorker_; });
                if (stopWorker_) break;
            }

            if (hasPendingSet_) {
                target         = pendingTarget_;
                gen            = writeGen_;
                hasPendingSet_ = false;
                workerBusy_    = true;
            }
        }

        if (target < 0) continue;

        bool ok = ApplyLevelWorker(target);
        lastWriteDoneTick = GetTickCount64();

        int retries = 0;
        bool confirmedOnce = false;
        for (;;) {
            {
                std::unique_lock<std::mutex> lk(mtx_);
                int waitMs = confirmedOnce ? kLateCheckWaitMs : (ok ? kSettleWaitMs : 90);
                cv_.wait_for(lk, std::chrono::milliseconds(waitMs), [&]() { return stopWorker_ || hasPendingSet_; });
                if (stopWorker_ || hasPendingSet_) break;
            }

            int actual = QueryLcdDirect();
            if (actual < 0) break;

            if (actual == target) {
                if (confirmedOnce) break;
                confirmedOnce = true;
                continue;
            }

            if (retries < kMaxVerifyRetry) {
                ++retries;
                confirmedOnce = false;
                ok = ApplyLevelWorker(target);
                lastWriteDoneTick = GetTickCount64();
                continue;
            }

            std::lock_guard<std::mutex> lk(mtx_);
            if (!hasPendingSet_ && gen == writeGen_) {
                cachedLevel_.store(actual, std::memory_order_relaxed);
            }
            break;
        }
    }

    services_.Reset();
    inParamsClass_.Reset();
    methodObjPath_.clear();
    CoUninitialize();
}

int BrightnessController::GetCurrent() {
    const ULONGLONG now = GetTickCount64();
    int cached = cachedLevel_.load(std::memory_order_relaxed);
    bool activeWrite = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        activeWrite = hasPendingSet_ || workerBusy_;
    }
    if (cached >= 0 && (activeWrite || (now - lastTouchTick_.load(std::memory_order_relaxed)) < 350)) {
        return cached;
    }
    int direct = QueryLcdDirect();
    if (direct >= 0) {
        cachedLevel_.store(direct, std::memory_order_relaxed);
        return direct;
    }
    return cached;
}

bool BrightnessController::SetLevel(int percent) {
    percent = std::clamp(percent, 0, 100);
    cachedLevel_.store(percent, std::memory_order_relaxed);
    lastTouchTick_.store(GetTickCount64(), std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(mtx_);
        pendingTarget_ = percent;
        hasPendingSet_ = true;
        ++writeGen_;
    }
    cv_.notify_one();
    return true;
}

int BrightnessController::StepBy(int delta) {
    const ULONGLONG now = GetTickCount64();
    int cur = cachedLevel_.load(std::memory_order_relaxed);

    bool workerIdle = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        workerIdle = !hasPendingSet_ && !workerBusy_;
    }

    const bool pushingPastLimit = (cur >= 100 && delta > 0) || (cur <= 0 && delta < 0);
    const bool freshGesture     = (cur < 0) || (workerIdle && (now - lastTouchTick_.load(std::memory_order_relaxed)) > 350);

    if (freshGesture || (pushingPastLimit && workerIdle)) {
        int live = QueryLcdDirect();
        if (live >= 0) {
            cur = live;
            cachedLevel_.store(cur, std::memory_order_relaxed);
        }
    }
    if (cur < 0) cur = 50;

    int next = std::clamp(cur + delta, 0, 100);
    SetLevel(next);
    return next;
}

// ──────────────────── VolumeController (Core Audio) ────────────────────

VolumeController::VolumeController() = default;
VolumeController::~VolumeController() = default;

bool VolumeController::Initialize() {
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(enumerator_.GetAddressOf())))) {
        return false;
    }
    return EnsureEndpoint();
}

bool VolumeController::EnsureEndpoint() {
    if (!enumerator_) {
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(enumerator_.GetAddressOf())))) {
            return false;
        }
    }
    ComPtr<IMMDevice> dev;
    if (FAILED(enumerator_->GetDefaultAudioEndpoint(eRender, eConsole, dev.GetAddressOf())) || !dev) {
        endpointVol_.Reset();
        return false;
    }
    if (FAILED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                             reinterpret_cast<void**>(endpointVol_.ReleaseAndGetAddressOf())))) {
        endpointVol_.Reset();
        return false;
    }
    if (endpointVol_) {
        lastEndpointTick_ = GetTickCount64();
    }
    return endpointVol_ != nullptr;
}

int VolumeController::GetCurrent(bool* outMuted) {
    if (!EnsureEndpoint()) return -1;
    float scalar = 0.0f;
    if (FAILED(endpointVol_->GetMasterVolumeLevelScalar(&scalar))) return -1;
    if (outMuted) {
        BOOL m = FALSE;
        endpointVol_->GetMute(&m);
        *outMuted = (m != FALSE);
    }
    int pct = std::clamp(static_cast<int>(std::round(scalar * 100.0f)), 0, 100);
    lastApplied_ = pct;
    return pct;
}

bool VolumeController::SetLevel(int percent) {
    percent = std::clamp(percent, 0, 100);
    ULONGLONG now = GetTickCount64();
    if (!endpointVol_ || (now - lastEndpointTick_ > 1000)) {
        if (!EnsureEndpoint()) return false;
    }

    if (percent > 0) {
        BOOL muted = FALSE;
        if (SUCCEEDED(endpointVol_->GetMute(&muted)) && muted) {
            endpointVol_->SetMute(FALSE, nullptr);
        }
    }
    HRESULT hr = endpointVol_->SetMasterVolumeLevelScalar(static_cast<float>(percent) / 100.0f, nullptr);
    if (FAILED(hr)) {
        if (EnsureEndpoint()) {
            hr = endpointVol_->SetMasterVolumeLevelScalar(static_cast<float>(percent) / 100.0f, nullptr);
        }
    }
    if (SUCCEEDED(hr)) {
        float actualScalar = 0.0f;
        if (SUCCEEDED(endpointVol_->GetMasterVolumeLevelScalar(&actualScalar))) {
            lastApplied_ = std::clamp(static_cast<int>(std::round(actualScalar * 100.0f)), 0, 100);
        } else {
            lastApplied_ = percent;
        }
        lastSetTick_ = now;
        return true;
    }
    return false;
}

int VolumeController::StepBy(int delta) {
    ULONGLONG now = GetTickCount64();
    int cur = lastApplied_;
    bool muted = false;
    bool pushingPastLimit = (cur >= 100 && delta > 0) || (cur <= 0 && delta < 0);
    if (cur < 0 || pushingPastLimit || (now - lastSetTick_ > 400)) {
        cur = GetCurrent(&muted);
    }
    if (cur < 0) return -1;
    int next = std::clamp(cur + delta, 0, 100);
    if (next == cur && !(muted && delta > 0)) {
        lastSetTick_ = now;
        return cur;
    }
    if (!SetLevel(next)) return -1;
    return lastApplied_;
}

} // namespace turbox
