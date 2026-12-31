// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#include "haptic_col05.h"
#include <hidsdi.h>
#include <hidpi.h>
#include <algorithm>
#include <cwctype>
#include <vector>

namespace turbox {

namespace {

constexpr DWORD  kHonorTouchpadVid = 0x35CC;
constexpr DWORD  kHonorTouchpadPid = 0x0104;
constexpr USHORT kVendorUsagePage  = 0xFF00;
constexpr BYTE   kReportIdEdge        = 0x0E;
constexpr BYTE   kCmdPressSensitivity = 0x01;
constexpr BYTE   kCmdHapticLevel      = 0x02;
constexpr BYTE   kCmdEnableLeft       = 0x07;
constexpr BYTE   kCmdEnableRight      = 0x08;
constexpr BYTE   kEdgeLeft         = 0x03;
constexpr BYTE   kEdgeRight        = 0x04;
constexpr BYTE   kDirUp            = 0x01;
constexpr BYTE   kDirDown          = 0x02;

bool WriteCol05Command(HANDLE h, USHORT outLen, BYTE cmd, BYTE val) {
    std::vector<BYTE> report(outLen, 0);
    report[0] = kReportIdEdge;
    report[1] = cmd;
    report[2] = val;
    DWORD written = 0;
    BOOL ok = WriteFile(h, report.data(), static_cast<DWORD>(report.size()), &written, nullptr);
    return (ok != FALSE && written == report.size());
}

std::wstring ToLower(std::wstring s) {
    for (auto& ch : s) ch = static_cast<wchar_t>(std::towlower(ch));
    return s;
}

} // namespace

HonorCol05Controller::HonorCol05Controller() {
    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
}

HonorCol05Controller::~HonorCol05Controller() {
    StopReader();
    if (stopEvent_) {
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
    }
}

std::wstring HonorCol05Controller::FindCol05Path() {
    UINT num = 0;
    if (GetRawInputDeviceList(nullptr, &num, sizeof(RAWINPUTDEVICELIST)) != 0 || num == 0) {
        return L"";
    }
    std::vector<RAWINPUTDEVICELIST> list(num);
    if (GetRawInputDeviceList(list.data(), &num, sizeof(RAWINPUTDEVICELIST)) == static_cast<UINT>(-1)) {
        return L"";
    }

    for (const auto& d : list) {
        if (d.dwType != RIM_TYPEHID) continue;
        RID_DEVICE_INFO rdi{};
        rdi.cbSize = sizeof(rdi);
        UINT sz = sizeof(rdi);
        if (GetRawInputDeviceInfoW(d.hDevice, RIDI_DEVICEINFO, &rdi, &sz) == static_cast<UINT>(-1)) continue;
        if (rdi.hid.dwVendorId == kHonorTouchpadVid &&
            rdi.hid.dwProductId == kHonorTouchpadPid &&
            rdi.hid.usUsagePage == kVendorUsagePage) {
            UINT nsz = 0;
            if (GetRawInputDeviceInfoW(d.hDevice, RIDI_DEVICENAME, nullptr, &nsz) == 0 && nsz > 0) {
                std::wstring path(nsz, L'\0');
                if (GetRawInputDeviceInfoW(d.hDevice, RIDI_DEVICENAME, path.data(), &nsz) != static_cast<UINT>(-1)) {
                    while (!path.empty() && path.back() == L'\0') path.pop_back();
                    std::wstring lo = ToLower(path);
                    if (lo.find(L"col05") != std::wstring::npos || rdi.hid.usUsage == 0x0001) {
                        return path;
                    }
                }
            }
        }
    }
    return L"";
}

bool HonorCol05Controller::ApplyPressSensitivity(int level) {
    level = std::clamp(level, 0, 1);
    std::wstring path = FindCol05Path();
    if (path.empty()) return false;

    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    USHORT outLen = 9;
    PHIDP_PREPARSED_DATA pp = nullptr;
    if (HidD_GetPreparsedData(h, &pp) && pp) {
        HIDP_CAPS caps{};
        if (HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS && caps.OutputReportByteLength >= 3) {
            outLen = caps.OutputReportByteLength;
        }
        HidD_FreePreparsedData(pp);
    }

    bool ok = WriteCol05Command(h, outLen, kCmdPressSensitivity, static_cast<BYTE>(level));
    CloseHandle(h);
    return ok;
}

bool HonorCol05Controller::ApplyHapticLevel(int level) {
    level = std::clamp(level, 0, 2);
    std::wstring path = FindCol05Path();
    if (path.empty()) return false;

    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    USHORT outLen = 9;
    PHIDP_PREPARSED_DATA pp = nullptr;
    if (HidD_GetPreparsedData(h, &pp) && pp) {
        HIDP_CAPS caps{};
        if (HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS && caps.OutputReportByteLength >= 3) {
            outLen = caps.OutputReportByteLength;
        }
        HidD_FreePreparsedData(pp);
    }

    bool okLevel = WriteCol05Command(h, outLen, kCmdHapticLevel, static_cast<BYTE>(level));
    WriteCol05Command(h, outLen, kCmdEnableLeft,  1);
    WriteCol05Command(h, outLen, kCmdEnableRight, 1);
    CloseHandle(h);
    return okLevel;
}

bool HonorCol05Controller::ApplyAllSettings(int pressSensitivity, int hapticLevel) {
    pressSensitivity = std::clamp(pressSensitivity, 0, 1);
    hapticLevel      = std::clamp(hapticLevel, 0, 2);
    std::wstring path = FindCol05Path();
    if (path.empty()) return false;

    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    USHORT outLen = 9;
    PHIDP_PREPARSED_DATA pp = nullptr;
    if (HidD_GetPreparsedData(h, &pp) && pp) {
        HIDP_CAPS caps{};
        if (HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS && caps.OutputReportByteLength >= 3) {
            outLen = caps.OutputReportByteLength;
        }
        HidD_FreePreparsedData(pp);
    }

    bool okSens  = WriteCol05Command(h, outLen, kCmdPressSensitivity, static_cast<BYTE>(pressSensitivity));
    bool okLevel = WriteCol05Command(h, outLen, kCmdHapticLevel,      static_cast<BYTE>(hapticLevel));
    WriteCol05Command(h, outLen, kCmdEnableLeft,  1);
    WriteCol05Command(h, outLen, kCmdEnableRight, 1);
    CloseHandle(h);
    return okSens && okLevel;
}

bool HonorCol05Controller::StartReader(TickCallback cb) {
    StopReader();
    std::wstring path = FindCol05Path();
    if (path.empty()) return false;

    callback_ = std::move(cb);
    stopping_.store(false, std::memory_order_relaxed);
    if (stopEvent_) ResetEvent(stopEvent_);

    thread_ = std::thread(&HonorCol05Controller::ReaderLoop, this);
    return true;
}

void HonorCol05Controller::StopReader() {
    stopping_.store(true, std::memory_order_relaxed);
    if (stopEvent_) SetEvent(stopEvent_);
    if (thread_.joinable()) {
        thread_.join();
    }
    connected_.store(false, std::memory_order_relaxed);
}

void HonorCol05Controller::ReaderLoop() {
    HANDLE ioEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ioEvent) return;

    while (!stopping_.load(std::memory_order_relaxed)) {
        std::wstring path = FindCol05Path();
        if (path.empty()) {
            connected_.store(false, std::memory_order_relaxed);
            WaitForSingleObject(stopEvent_, 2000);
            continue;
        }

        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            connected_.store(false, std::memory_order_relaxed);
            WaitForSingleObject(stopEvent_, 2000);
            continue;
        }

        USHORT inLen = 9;
        PHIDP_PREPARSED_DATA pp = nullptr;
        if (HidD_GetPreparsedData(h, &pp) && pp) {
            HIDP_CAPS caps{};
            if (HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS && caps.InputReportByteLength >= 3) {
                inLen = caps.InputReportByteLength;
            }
            HidD_FreePreparsedData(pp);
        }

        connected_.store(true, std::memory_order_relaxed);
        std::vector<BYTE> buf(inLen, 0);

        while (!stopping_.load(std::memory_order_relaxed)) {
            ResetEvent(ioEvent);
            OVERLAPPED ov{};
            ov.hEvent = ioEvent;
            DWORD bytesRead = 0;

            BOOL ok = ReadFile(h, buf.data(), static_cast<DWORD>(buf.size()), &bytesRead, &ov);
            if (!ok) {
                DWORD err = GetLastError();
                if (err != ERROR_IO_PENDING) break;
                HANDLE waits[2] = { ioEvent, stopEvent_ };
                DWORD wr = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                if (wr != WAIT_OBJECT_0) {
                    // Hard safety contract (T1): wait for canceled I/O to complete before freeing stack OVERLAPPED & buf
                    if (CancelIoEx(h, &ov) || GetLastError() != ERROR_NOT_FOUND) {
                        DWORD unused = 0;
                        GetOverlappedResult(h, &ov, &unused, TRUE);
                    }
                    break;
                }
                if (!GetOverlappedResult(h, &ov, &bytesRead, FALSE)) break;
            }

            if (bytesRead >= 3 && buf[0] == kReportIdEdge) {
                BYTE side = buf[1];
                BYTE dir  = buf[2];
                if ((side == kEdgeLeft || side == kEdgeRight) && (dir == kDirUp || dir == kDirDown)) {
                    if (callback_) {
                        callback_(side == kEdgeLeft ? HardwareEdge::Left : HardwareEdge::Right, dir == kDirUp);
                    }
                }
            }
        }

        connected_.store(false, std::memory_order_relaxed);
        CloseHandle(h);
        if (!stopping_.load(std::memory_order_relaxed)) {
            WaitForSingleObject(stopEvent_, 1000);
        }
    }

    CloseHandle(ioEvent);
}

} // namespace turbox
