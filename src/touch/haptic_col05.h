// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>

namespace turbox {

enum class HardwareEdge {
    Left,   // 0x03 -> Brightness
    Right   // 0x04 -> Volume
};

// Communicates with HONOR MagicBook Art 14 touchpad vendor collection (VID=0x35CC PID=0x0104 Col05).
// Uses ONLY documented volatile Report ID 0x0E packets:
//   0E 01 <0|1>   : press sensitivity (Phase-2 reserved)
//   0E 02 <0|1|2> : full-pad haptic vibration intensity (Low/Med/High — also wakes firmware edge haptics)
//   0E 07/08 01   : left/right edge swipe report enable
//   Input 0E 03/04 01/02 : 1:1 firmware haptic step ticks
class HonorCol05Controller {
public:
    using TickCallback = std::function<void(HardwareEdge edge, bool up)>;

    HonorCol05Controller();
    ~HonorCol05Controller();

    static std::wstring FindCol05Path();
    bool ApplyPressSensitivity(int level);
    bool ApplyHapticLevel(int level);
    bool ApplyAllSettings(int pressSensitivity, int hapticLevel);
    bool StartReader(TickCallback cb);
    void StopReader();
    bool IsConnected() const { return connected_.load(std::memory_order_relaxed); }

private:
    void ReaderLoop();

    TickCallback      callback_;
    std::thread       thread_;
    std::atomic<bool> stopping_{false};
    std::atomic<bool> connected_{false};
    HANDLE            stopEvent_ = nullptr;
};

} // namespace turbox
