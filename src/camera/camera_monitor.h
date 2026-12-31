// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#pragma once
#include <windows.h>
#include <atomic>
#include <functional>
#include <string>
#include <thread>

namespace turbox {

enum class CameraEvent : int {
    Ejected  = 0, // Popped out of left side storage slot (OemWMIEvent 0x2E0)
    Front    = 1, // Magnetically docked facing user (USB VID_3277 MI_00 + PLD Front / Hall 0x2E2)
    Rear     = 2, // Magnetically docked facing A-side (USB VID_3277 MI_00 + PLD Rear / Hall 0x2E3)
    Stored   = 3, // Returned to left side storage slot (OemWMIEvent 0x2E1)
    Detached = 4  // Removed from top magnetic dock (USB VID_3277 MI_00 disconnected)
};

enum class HonorFnKey : int {
    F10 = 0, // OemWMIEvent 0x028A (HONOR PC Manager / Magic-Link keycap)
    F11 = 1, // OemWMIEvent 0x028B (YOYO AI keycap)
    F12 = 2  // OemWMIEvent 0x028E (Screenshot scissors keycap)
};

class MagneticCameraMonitor {
public:
    using EventCallback = std::function<void(CameraEvent)>;
    using FnKeyCallback = std::function<void(HonorFnKey)>;

    MagneticCameraMonitor();
    ~MagneticCameraMonitor();

    bool Start(HWND hostHwnd, EventCallback cb, FnKeyCallback fnKeyCb = nullptr);
    void Stop();

    // Call from HostWndProc on WM_DEVICECHANGE (debounced by caller or checked immediately)
    void CheckUsbStateNow();

    bool IsWmiSubscribed() const { return wmiSubscribed_.load(std::memory_order_relaxed); }
    bool IsUsbAttached()   const { return wasUsbPresent_.load(std::memory_order_relaxed); }

    static bool Probe(std::wstring& outSummary);

private:
    void WmiWorkerLoop();
    void OnWmiForceCode(uint32_t forceCode);

    // Queries present VID_3277 MI_00 camera via native cfgmgr32.dll (< 1ms, zero admin).
    // outOrientation: 0 = unknown, 1 = front, 2 = rear.
    static bool QueryUsbCameraState(bool& outPresent, int& outOrientation, std::wstring* outId = nullptr);

    HWND              hostHwnd_   = nullptr;
    HDEVNOTIFY        devNotifUsb_ = nullptr;
    HDEVNOTIFY        devNotifCam_ = nullptr;
    EventCallback     callback_;
    FnKeyCallback     fnKeyCallback_;

    std::thread       wmiThread_;
    HANDLE            stopEvent_  = nullptr;
    std::atomic<bool> stopping_{ false };
    std::atomic<bool> wmiSubscribed_{ false };
    std::atomic<bool> wasUsbPresent_{ false };
    std::atomic<bool> lastHallRear_{ false };

    std::atomic<ULONGLONG> lastEjectTick_{ 0 };
    std::atomic<ULONGLONG> lastStoreTick_{ 0 };
    std::atomic<ULONGLONG> lastFnTick_[3]{ { 0 }, { 0 }, { 0 } };
};

} // namespace turbox
