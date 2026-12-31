// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#include "touchpad.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace turbox {

namespace {

constexpr USAGE kUsagePageGenericDesktop = 0x01;
constexpr USAGE kUsagePageButton         = 0x09;
constexpr USAGE kUsagePageDigitizer      = 0x0D;

constexpr USAGE kUsageX          = 0x30;
constexpr USAGE kUsageY          = 0x31;
constexpr USAGE kUsageTouchPad   = 0x05;
constexpr USAGE kUsageFinger     = 0x22;
constexpr USAGE kUsageTipSwitch  = 0x42;
constexpr USAGE kUsageConfidence = 0x47;
constexpr USAGE kUsageContactID  = 0x51;

} // namespace

TouchpadEdgeEngine::TouchpadEdgeEngine() = default;

TouchpadEdgeEngine::~TouchpadEdgeEngine() {
    EndActiveGesture();
}

bool TouchpadEdgeEngine::Register(HWND targetHwnd, TouchpadCallbacks callbacks) {
    callbacks_ = std::move(callbacks);

    RAWINPUTDEVICE rid{};
    rid.usUsagePage = kUsagePageDigitizer;
    rid.usUsage     = kUsageTouchPad;
    rid.dwFlags     = RIDEV_INPUTSINK;
    rid.hwndTarget  = targetHwnd;
    return RegisterRawInputDevices(&rid, 1, sizeof(rid)) != FALSE;
}

void TouchpadEdgeEngine::SetEnabled(bool enabled) {
    enabled_ = enabled;
    if (!enabled_ && state_ != State::Idle) {
        EndActiveGesture();
        state_ = State::Idle;
    }
}

void TouchpadEdgeEngine::SetCornerOptions(bool leftMinimize, bool rightClose) {
    cornerLeftMinimize_ = leftMinimize;
    cornerRightClose_   = rightClose;
    if (!cornerLeftMinimize_ && cornerArmed_ == CornerAction::LeftMinimize) {
        ResetCornerState();
    } else if (!cornerRightClose_ && cornerArmed_ == CornerAction::RightClose) {
        ResetCornerState();
    }
}

CornerAction TouchpadEdgeEngine::DetectCornerZone(float normX, float normY) const {
    if (cornerLeftMinimize_ && normX <= 0.12f && normY <= 0.16f) {
        return CornerAction::LeftMinimize;
    }
    if (cornerRightClose_ && normX >= 0.89f && normY <= 0.15f) {
        return CornerAction::RightClose;
    }
    return CornerAction::None;
}

void TouchpadEdgeEngine::SetCornerArmed(CornerAction armed) {
    if (cornerArmed_ != armed) {
        cornerArmed_ = armed;
        if (callbacks_.onCornerArmChanged) {
            callbacks_.onCornerArmChanged(armed);
        }
    }
}

void TouchpadEdgeEngine::ResetCornerState() {
    SetCornerArmed(CornerAction::None);
    cornerHasTrack_      = false;
    cornerTrackedId_     = 0;
    cornerDisarmed_      = false;
    cornerFiredForPress_ = false;
    prevButtonDown_      = false;
}

const TouchpadEdgeEngine::DeviceInfo* TouchpadEdgeEngine::GetOrLoadDevice(HANDLE hDevice) {
    auto it = devices_.find(hDevice);
    if (it != devices_.end()) {
        return it->second.valid ? &it->second : nullptr;
    }

    DeviceInfo info;
    UINT ppSize = 0;
    if (GetRawInputDeviceInfoW(hDevice, RIDI_PREPARSEDDATA, nullptr, &ppSize) != 0 || ppSize == 0) {
        devices_.emplace(hDevice, std::move(info));
        return nullptr;
    }

    info.preparsed.resize(ppSize);
    if (GetRawInputDeviceInfoW(hDevice, RIDI_PREPARSEDDATA, info.preparsed.data(), &ppSize) == static_cast<UINT>(-1)) {
        devices_.emplace(hDevice, std::move(info));
        return nullptr;
    }

    auto pp = reinterpret_cast<PHIDP_PREPARSED_DATA>(info.preparsed.data());
    HIDP_CAPS caps{};
    if (HidP_GetCaps(pp, &caps) != HIDP_STATUS_SUCCESS) {
        devices_.emplace(hDevice, std::move(info));
        return nullptr;
    }
    if (caps.UsagePage != kUsagePageDigitizer || caps.Usage != kUsageTouchPad) {
        devices_.emplace(hDevice, std::move(info));
        return nullptr;
    }

    ULONG nodeCount = caps.NumberLinkCollectionNodes;
    std::vector<HIDP_LINK_COLLECTION_NODE> nodes(nodeCount);
    if (nodeCount > 0 && HidP_GetLinkCollectionNodes(nodes.data(), &nodeCount, pp) == HIDP_STATUS_SUCCESS) {
        for (ULONG i = 0; i < nodeCount; ++i) {
            if (nodes[i].LinkUsagePage == kUsagePageDigitizer && nodes[i].LinkUsage == kUsageFinger) {
                FingerSlotCaps slot;
                slot.linkCollection = static_cast<USHORT>(i);
                info.fingerSlots.push_back(slot);
            }
        }
    }

    USHORT valCount = caps.NumberInputValueCaps;
    std::vector<HIDP_VALUE_CAPS> vcaps(valCount);
    if (valCount > 0 && HidP_GetValueCaps(HidP_Input, vcaps.data(), &valCount, pp) == HIDP_STATUS_SUCCESS) {
        for (USHORT i = 0; i < valCount; ++i) {
            const auto& vc = vcaps[i];
            if (vc.UsagePage != kUsagePageGenericDesktop) continue;
            for (auto& slot : info.fingerSlots) {
                if (vc.LinkCollection == slot.linkCollection) {
                    if (vc.Range.UsageMin == kUsageX) {
                        slot.xMin = vc.LogicalMin;
                        slot.xMax = vc.LogicalMax;
                    } else if (vc.Range.UsageMin == kUsageY) {
                        slot.yMin = vc.LogicalMin;
                        slot.yMax = vc.LogicalMax;
                    }
                }
            }
        }
    }

    USHORT btnCount = caps.NumberInputButtonCaps;
    std::vector<HIDP_BUTTON_CAPS> bcaps(btnCount);
    if (btnCount > 0 && HidP_GetButtonCaps(HidP_Input, bcaps.data(), &btnCount, pp) == HIDP_STATUS_SUCCESS) {
        for (USHORT i = 0; i < btnCount; ++i) {
            const auto& bc = bcaps[i];
            if (bc.UsagePage == kUsagePageButton && bc.Range.UsageMin == 1) {
                info.hasButton = true;
            } else if (bc.UsagePage == kUsagePageDigitizer && bc.Range.UsageMin == kUsageConfidence) {
                for (auto& slot : info.fingerSlots) {
                    if (bc.LinkCollection == slot.linkCollection) slot.hasConfidence = true;
                }
            }
        }
    }

    info.fingerSlots.erase(
        std::remove_if(info.fingerSlots.begin(), info.fingerSlots.end(),
                       [](const FingerSlotCaps& s) { return s.xMax <= s.xMin || s.yMax <= s.yMin; }),
        info.fingerSlots.end()
    );

    info.valid = !info.fingerSlots.empty();
    auto [inserted, _] = devices_.emplace(hDevice, std::move(info));
    return inserted->second.valid ? &inserted->second : nullptr;
}

void TouchpadEdgeEngine::HandleRawInput(HRAWINPUT hRawInput) {
    if (!enabled_ && !cornerLeftMinimize_ && !cornerRightClose_) {
        if (state_ != State::Idle || cornerArmed_ != CornerAction::None || cornerHasTrack_) Reset();
        return;
    }

    UINT dataSize = 0;
    if (GetRawInputData(hRawInput, RID_INPUT, nullptr, &dataSize, sizeof(RAWINPUTHEADER)) != 0 || dataSize == 0) {
        return;
    }

    BYTE stackBuf[512];
    std::vector<BYTE> heapBuf;
    BYTE* rawPtr = stackBuf;
    if (dataSize > sizeof(stackBuf)) {
        heapBuf.resize(dataSize);
        rawPtr = heapBuf.data();
    }
    if (GetRawInputData(hRawInput, RID_INPUT, rawPtr, &dataSize, sizeof(RAWINPUTHEADER)) != dataSize) {
        return;
    }

    auto* raw = reinterpret_cast<RAWINPUT*>(rawPtr);
    if (raw->header.dwType != RIM_TYPEHID) return;

    const DeviceInfo* dev = GetOrLoadDevice(raw->header.hDevice);
    if (!dev) return;

    auto pp = reinterpret_cast<PHIDP_PREPARSED_DATA>(const_cast<BYTE*>(dev->preparsed.data()));
    const DWORD reportSize  = raw->data.hid.dwSizeHid;
    const DWORD reportCount = raw->data.hid.dwCount;
    if (reportSize == 0 || reportCount == 0) return;

    std::vector<TouchContact> activeContacts;
    activeContacts.reserve(dev->fingerSlots.size());

    for (DWORD r = 0; r < reportCount; ++r) {
        PCHAR report = reinterpret_cast<PCHAR>(raw->data.hid.bRawData + r * reportSize);
        activeContacts.clear();

        bool buttonDown = false;
        if (dev->hasButton) {
            USAGE btnUsages[8]{};
            ULONG btnLen = 8;
            if (HidP_GetUsages(HidP_Input, kUsagePageButton, 0, btnUsages, &btnLen, pp, report, reportSize) == HIDP_STATUS_SUCCESS) {
                for (ULONG i = 0; i < btnLen; ++i) {
                    if (btnUsages[i] == 1) { buttonDown = true; break; }
                }
            }
        }

        for (const auto& slot : dev->fingerSlots) {
            USAGE digUsages[16]{};
            ULONG digLen = 16;
            bool tip  = false;
            bool conf = !slot.hasConfidence;

            if (HidP_GetUsages(HidP_Input, kUsagePageDigitizer, slot.linkCollection, digUsages, &digLen, pp, report, reportSize) == HIDP_STATUS_SUCCESS) {
                for (ULONG i = 0; i < digLen; ++i) {
                    if (digUsages[i] == kUsageTipSwitch)  tip  = true;
                    if (digUsages[i] == kUsageConfidence) conf = true;
                }
            }
            if (!tip) continue;

            ULONG rawId = 0, rawX = 0, rawY = 0;
            HidP_GetUsageValue(HidP_Input, kUsagePageDigitizer, slot.linkCollection, kUsageContactID, &rawId, pp, report, reportSize);
            if (HidP_GetUsageValue(HidP_Input, kUsagePageGenericDesktop, slot.linkCollection, kUsageX, &rawX, pp, report, reportSize) != HIDP_STATUS_SUCCESS) continue;
            if (HidP_GetUsageValue(HidP_Input, kUsagePageGenericDesktop, slot.linkCollection, kUsageY, &rawY, pp, report, reportSize) != HIDP_STATUS_SUCCESS) continue;

            TouchContact tc;
            tc.id        = static_cast<uint32_t>(rawId);
            tc.normX     = std::clamp(static_cast<float>(static_cast<LONG>(rawX) - slot.xMin) / static_cast<float>(slot.xMax - slot.xMin), 0.0f, 1.0f);
            tc.normY     = std::clamp(static_cast<float>(static_cast<LONG>(rawY) - slot.yMin) / static_cast<float>(slot.yMax - slot.yMin), 0.0f, 1.0f);
            tc.tip       = true;
            tc.confident = conf;
            activeContacts.push_back(tc);
        }

        ProcessFrame(activeContacts, buttonDown);
    }
}

void TouchpadEdgeEngine::NotifyHardwareTick(EdgeSide side) {
    lastHwTickTime_ = GetTickCount64();
    lastHwSide_     = side;
    accumDeltaY_    = 0.0f;
    lastYValid_     = false;
    if (state_ != State::ActiveLeft && state_ != State::ActiveRight) {
        GetCursorPos(&anchorCursor_);
        state_ = (side == EdgeSide::Left) ? State::ActiveLeft : State::ActiveRight;
        if (callbacks_.onCursorFreeze) {
            callbacks_.onCursorFreeze(true, anchorCursor_);
        }
    }
    lastTouchTick_ = lastHwTickTime_;
}

void TouchpadEdgeEngine::EndActiveGesture() {
    if (state_ == State::ActiveLeft || state_ == State::ActiveRight) {
        if (callbacks_.onCursorFreeze) {
            callbacks_.onCursorFreeze(false, anchorCursor_);
        }
    }
    accumDeltaY_ = 0.0f;
    lastYValid_  = false;
}

void TouchpadEdgeEngine::Reset() {
    EndActiveGesture();
    state_ = State::Idle;
    lastTouchTick_ = 0;
    ResetCornerState();
}

void TouchpadEdgeEngine::OnWatchdogTick() {
    ULONGLONG now = GetTickCount64();
    if ((state_ != State::Idle || cornerArmed_ != CornerAction::None || cornerHasTrack_) && lastTouchTick_ != 0) {
        if ((now - lastTouchTick_ > 280) && (now - lastHwTickTime_ > 280)) {
            Reset();
        }
    }
}

void TouchpadEdgeEngine::ProcessFrame(const std::vector<TouchContact>& contacts, bool buttonDown) {
    const ULONGLONG now = GetTickCount64();
    lastTouchTick_ = now;

    if (contacts.empty()) {
        ResetCornerState();
        if (now - lastHwTickTime_ > 160) {
            EndActiveGesture();
            state_ = State::Idle;
            lastTouchTick_ = 0;
        }
        return;
    }

    // 1. Top-left / top-right corner physical press detection (strictly buttonDown, never light tap)
    const bool cornersActive = cornerLeftMinimize_ || cornerRightClose_;
    if (cornersActive) {
        const bool inEdgeSlide = (state_ == State::ActiveLeft || state_ == State::ActiveRight);
        if (contacts.size() != 1 || !contacts[0].confident || inEdgeSlide) {
            cornerDisarmed_ = true;
            SetCornerArmed(CornerAction::None);
        } else {
            const TouchContact& cc = contacts[0];
            if (!cornerHasTrack_ || cc.id != cornerTrackedId_) {
                cornerHasTrack_      = true;
                cornerTrackedId_     = cc.id;
                cornerStartX_        = cc.normX;
                cornerStartY_        = cc.normY;
                cornerFiredForPress_ = false;
                CornerAction zone    = DetectCornerZone(cc.normX, cc.normY);
                cornerDisarmed_      = (zone == CornerAction::None);
                SetCornerArmed(zone);
            } else if (!cornerDisarmed_) {
                float cdx = std::fabs(cc.normX - cornerStartX_);
                float cdy = std::fabs(cc.normY - cornerStartY_);
                CornerAction zone = DetectCornerZone(cc.normX, cc.normY);
                if (zone == CornerAction::None || zone != cornerArmed_ || cdx > 0.055f || cdy > 0.065f) {
                    cornerDisarmed_ = true;
                    SetCornerArmed(CornerAction::None);
                }
            }

            if (buttonDown && !prevButtonDown_ && !cornerFiredForPress_ && !cornerDisarmed_ && cornerArmed_ != CornerAction::None) {
                cornerFiredForPress_ = true;
                CornerAction fired   = cornerArmed_;
                EndActiveGesture();
                state_ = State::Ignored;
                if (callbacks_.onCornerPress) {
                    callbacks_.onCornerPress(fired);
                }
            } else if (!buttonDown && cornerFiredForPress_) {
                // Disarm once the physical click releases so holding the finger cannot re-fire
                cornerDisarmed_ = true;
                SetCornerArmed(CornerAction::None);
            }
        }
        prevButtonDown_ = buttonDown;
    } else if (cornerArmed_ != CornerAction::None || cornerHasTrack_) {
        ResetCornerState();
    }

    if (!enabled_) {
        if (state_ != State::Idle) {
            EndActiveGesture();
            state_ = State::Idle;
        }
        return;
    }

    if (contacts.size() != 1 || buttonDown || !contacts[0].confident) {
        EndActiveGesture();
        state_ = State::Ignored;
        return;
    }

    const TouchContact& c = contacts[0];
    constexpr float kEdgeZone       = 0.055f;
    constexpr float kActiveMaxDrift = 0.072f;
    constexpr float kStepTravelY    = 0.050f;
    const bool hwActiveNow = (now - lastHwTickTime_) < 220;

    switch (state_) {
    case State::Idle: {
        bool recentHw = (now - lastHwTickTime_) < 180;
        if (recentHw && lastHwSide_ == EdgeSide::Left && c.normX <= kActiveMaxDrift) {
            state_ = State::ActiveLeft; trackId_ = c.id; lastY_ = c.normY; lastYValid_ = true; accumDeltaY_ = 0.0f;
            GetCursorPos(&anchorCursor_);
            if (callbacks_.onCursorFreeze) callbacks_.onCursorFreeze(true, anchorCursor_);
        } else if (recentHw && lastHwSide_ == EdgeSide::Right && c.normX >= (1.0f - kActiveMaxDrift)) {
            state_ = State::ActiveRight; trackId_ = c.id; lastY_ = c.normY; lastYValid_ = true; accumDeltaY_ = 0.0f;
            GetCursorPos(&anchorCursor_);
            if (callbacks_.onCursorFreeze) callbacks_.onCursorFreeze(true, anchorCursor_);
        } else if (c.normX <= kEdgeZone) {
            state_ = State::CandidateLeft; trackId_ = c.id; startX_ = c.normX; startY_ = c.normY; lastY_ = c.normY; lastYValid_ = true;
            GetCursorPos(&anchorCursor_);
        } else if (c.normX >= (1.0f - kEdgeZone)) {
            state_ = State::CandidateRight; trackId_ = c.id; startX_ = c.normX; startY_ = c.normY; lastY_ = c.normY; lastYValid_ = true;
            GetCursorPos(&anchorCursor_);
        } else {
            state_ = State::Ignored;
        }
        break;
    }

    case State::CandidateLeft:
    case State::CandidateRight: {
        if (c.id != trackId_) { state_ = State::Ignored; break; }
        float dx = std::fabs(c.normX - startX_);
        float dy = std::fabs(c.normY - startY_);
        if (dx > 0.036f && dx > dy * 0.85f) { state_ = State::Ignored; break; }

        if (dy >= 0.014f && dy >= dx * 1.25f) {
            EdgeSide side = (state_ == State::CandidateLeft) ? EdgeSide::Left : EdgeSide::Right;
            state_       = (side == EdgeSide::Left) ? State::ActiveLeft : State::ActiveRight;
            accumDeltaY_ = 0.0f;
            if (callbacks_.onCursorFreeze) callbacks_.onCursorFreeze(true, anchorCursor_);
            SetCursorPos(anchorCursor_.x, anchorCursor_.y);

            if (!hwActiveNow) {
                accumDeltaY_ += (startY_ - c.normY);
                while (accumDeltaY_ >= kStepTravelY)  { accumDeltaY_ -= kStepTravelY; if (callbacks_.onSoftwareStep) callbacks_.onSoftwareStep(side, true); }
                while (accumDeltaY_ <= -kStepTravelY) { accumDeltaY_ += kStepTravelY; if (callbacks_.onSoftwareStep) callbacks_.onSoftwareStep(side, false); }
            }
            lastY_ = c.normY; lastYValid_ = true;
        }
        break;
    }

    case State::ActiveLeft:
    case State::ActiveRight: {
        bool isLeft = (state_ == State::ActiveLeft);
        if (isLeft ? (c.normX > kActiveMaxDrift) : (c.normX < (1.0f - kActiveMaxDrift))) {
            EndActiveGesture();
            state_ = State::Ignored;
            break;
        }
        if (!lastYValid_ || c.id != trackId_) {
            trackId_ = c.id; lastY_ = c.normY; lastYValid_ = true;
            break;
        }
        float deltaY = lastY_ - c.normY;
        lastY_ = c.normY;
        if (hwActiveNow) { accumDeltaY_ = 0.0f; break; }

        if (std::fabs(deltaY) > 0.0004f && std::fabs(deltaY) < 0.20f) {
            accumDeltaY_ += deltaY;
            EdgeSide side = isLeft ? EdgeSide::Left : EdgeSide::Right;
            while (accumDeltaY_ >= kStepTravelY)  { accumDeltaY_ -= kStepTravelY; if (callbacks_.onSoftwareStep) callbacks_.onSoftwareStep(side, true); }
            while (accumDeltaY_ <= -kStepTravelY) { accumDeltaY_ += kStepTravelY; if (callbacks_.onSoftwareStep) callbacks_.onSoftwareStep(side, false); }
        }
        break;
    }

    case State::Ignored:
        break;
    }
}

bool TouchpadEdgeEngine::ProbeHardware(std::wstring& outReport) {
    UINT num = 0;
    if (GetRawInputDeviceList(nullptr, &num, sizeof(RAWINPUTDEVICELIST)) != 0 || num == 0) {
        outReport = L"No RawInput devices found.";
        return false;
    }
    std::vector<RAWINPUTDEVICELIST> list(num);
    if (GetRawInputDeviceList(list.data(), &num, sizeof(RAWINPUTDEVICELIST)) == static_cast<UINT>(-1)) {
        outReport = L"GetRawInputDeviceList failed.";
        return false;
    }

    TouchpadEdgeEngine tmp;
    for (const auto& d : list) {
        if (d.dwType != RIM_TYPEHID) continue;
        RID_DEVICE_INFO rdi{};
        rdi.cbSize = sizeof(rdi);
        UINT sz = sizeof(rdi);
        if (GetRawInputDeviceInfoW(d.hDevice, RIDI_DEVICEINFO, &rdi, &sz) == static_cast<UINT>(-1)) continue;
        if (rdi.hid.usUsagePage == kUsagePageDigitizer && rdi.hid.usUsage == kUsageTouchPad) {
            const DeviceInfo* info = tmp.GetOrLoadDevice(d.hDevice);
            if (info && info->valid) {
                wchar_t buf[256]{};
                swprintf_s(buf, L"Precision Touchpad OK (VID=0x%04X PID=0x%04X, Fingers=%zu)",
                           rdi.hid.dwVendorId, rdi.hid.dwProductId, info->fingerSlots.size());
                outReport = buf;
                return true;
            }
        }
    }
    outReport = L"No Windows Precision Touchpad found.";
    return false;
}

} // namespace turbox
