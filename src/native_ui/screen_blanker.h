// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>

namespace turbox {

// Zero-lock, zero-standby pure-black RGB(0,0,0) full-virtual-screen OLED overlay.
// Wakes strictly on any new keyboard press or mouse/touchpad click; ignores mouse movement.
class ScreenBlanker {
public:
    ScreenBlanker();
    ~ScreenBlanker();

    bool Create(HINSTANCE hInst);
    void Destroy();

    void Show();
    void Hide();
    void Toggle();
    void OnDisplayChange();

    bool IsActive() const { return active_.load(std::memory_order_relaxed); }
    HWND Hwnd() const { return hwnd_; }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK LowLevelKeyProc(int nCode, WPARAM wp, LPARAM lp);

    LRESULT HandleMsg(UINT msg, WPARAM wp, LPARAM lp);
    void    ResizeToVirtualScreen();
    void    InstallKeyHook();
    void    UninstallKeyHook();

    HINSTANCE         hInst_         = nullptr;
    HWND              hwnd_          = nullptr;
    HWND              prevFg_        = nullptr;
    HHOOK             kbHook_        = nullptr;
    std::atomic<bool> active_{ false };
    ULONGLONG         activatedTick_ = 0;
    bool              heldAtShow_[256]{};
};

} // namespace turbox
