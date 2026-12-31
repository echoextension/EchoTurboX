// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#pragma once
#include <windows.h>
#include <wbemidl.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <wrl/client.h>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace turbox {

class BrightnessController {
public:
    BrightnessController();
    ~BrightnessController();

    bool Initialize();
    int  GetCurrent();          // <0.25ms direct \\.\LCD IOCTL read
    bool SetLevel(int percent); // 0..100 async coalesced + closed-loop \\.\LCD verify/retry
    int  StepBy(int delta);

private:
    static int QueryLcdDirect();
    void WorkerLoop();
    bool EnsureConnectedWorker();
    int  QueryCurrentWorker();
    bool ApplyLevelWorker(int percent);

    Microsoft::WRL::ComPtr<IWbemServices>    services_;
    Microsoft::WRL::ComPtr<IWbemClassObject> inParamsClass_;
    std::wstring                             methodObjPath_;

    std::thread             worker_;
    std::mutex              mtx_;
    std::condition_variable cv_;
    bool                    stopWorker_    = false;
    bool                    hasPendingSet_ = false;
    bool                    workerBusy_    = false;
    int                     pendingTarget_ = -1;
    uint64_t                writeGen_      = 0;
    std::atomic<int>        cachedLevel_{-1};
    std::atomic<ULONGLONG>  lastTouchTick_{0};
};

class VolumeController {
public:
    VolumeController();
    ~VolumeController();

    bool Initialize();
    int  GetCurrent(bool* outMuted = nullptr);
    bool SetLevel(int percent);
    int  StepBy(int delta);

private:
    bool EnsureEndpoint();

    Microsoft::WRL::ComPtr<IMMDeviceEnumerator>  enumerator_;
    Microsoft::WRL::ComPtr<IAudioEndpointVolume> endpointVol_;
    int                                          lastApplied_      = -1;
    ULONGLONG                                    lastSetTick_      = 0;
    ULONGLONG                                    lastEndpointTick_ = 0;
};

} // namespace turbox
