// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#pragma once
#include <windows.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace turbox {

enum class EdgeSide {
    None,
    Left,   // Brightness
    Right   // Volume
};

enum class CornerAction {
    None,
    LeftMinimize,
    RightClose
};

struct TouchContact {
    uint32_t id        = 0;
    float    normX     = 0.0f;
    float    normY     = 0.0f;
    bool     tip       = false;
    bool     confident = true;
};

struct TouchpadCallbacks {
    std::function<void(bool suppress, POINT anchorCursor)> onCursorFreeze;
    std::function<void(EdgeSide side, bool up)>            onSoftwareStep;
    std::function<void(CornerAction armed)>                onCornerArmChanged;
    std::function<void(CornerAction action)>               onCornerPress;
};

class TouchpadEdgeEngine {
public:
    TouchpadEdgeEngine();
    ~TouchpadEdgeEngine();

    bool Register(HWND targetHwnd, TouchpadCallbacks callbacks);
    void SetEnabled(bool enabled);
    void SetCornerOptions(bool leftMinimize, bool rightClose);
    void NotifyHardwareTick(EdgeSide side);
    void HandleRawInput(HRAWINPUT hRawInput);
    void OnWatchdogTick();
    void Reset();

    static bool ProbeHardware(std::wstring& outReport);

private:
    struct FingerSlotCaps {
        USHORT linkCollection = 0;
        LONG   xMin = 0, xMax = 1;
        LONG   yMin = 0, yMax = 1;
        bool   hasConfidence  = false;
    };

    struct DeviceInfo {
        std::vector<BYTE>           preparsed;
        std::vector<FingerSlotCaps> fingerSlots;
        bool                        hasButton = false;
        bool                        valid     = false;
    };

    enum class State {
        Idle,
        CandidateLeft,
        CandidateRight,
        ActiveLeft,
        ActiveRight,
        Ignored
    };

    const DeviceInfo* GetOrLoadDevice(HANDLE hDevice);
    void ProcessFrame(const std::vector<TouchContact>& contacts, bool buttonDown);
    void EndActiveGesture();
    CornerAction DetectCornerZone(float normX, float normY) const;
    void SetCornerArmed(CornerAction armed);
    void ResetCornerState();

    TouchpadCallbacks callbacks_;
    bool              enabled_            = true;
    bool              cornerLeftMinimize_ = false;
    bool              cornerRightClose_   = false;
    std::unordered_map<HANDLE, DeviceInfo> devices_;

    State        state_               = State::Idle;
    uint32_t     trackId_             = 0;
    float        startX_              = 0.0f;
    float        startY_              = 0.0f;
    float        lastY_               = 0.0f;
    bool         lastYValid_          = false;
    float        accumDeltaY_         = 0.0f;
    POINT        anchorCursor_{};
    ULONGLONG    lastTouchTick_       = 0;
    ULONGLONG    lastHwTickTime_      = 0;
    EdgeSide     lastHwSide_          = EdgeSide::None;

    CornerAction cornerArmed_         = CornerAction::None;
    bool         cornerHasTrack_      = false;
    uint32_t     cornerTrackedId_     = 0;
    float        cornerStartX_        = 0.0f;
    float        cornerStartY_        = 0.0f;
    bool         cornerDisarmed_      = false;
    bool         cornerFiredForPress_ = false;
    bool         prevButtonDown_      = false;
};

} // namespace turbox
