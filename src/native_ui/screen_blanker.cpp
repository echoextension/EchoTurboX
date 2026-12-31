// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#include "screen_blanker.h"
#include <dwmapi.h>
#include <cstring>

#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWCP_DONOTROUND
#define DWMWCP_DONOTROUND 1
#endif

namespace turbox {

namespace {

constexpr wchar_t   kBlankerClass[]  = L"TurboX_OledBlanker_Wnd";
constexpr UINT      kMsgWakeBlanker  = WM_APP + 141;
constexpr UINT_PTR  kTimerTopmost    = 1;
constexpr ULONGLONG kWakeGuardMs     = 350;

ScreenBlanker* g_activeBlanker = nullptr;

bool IsWinKey(DWORD vk) {
    return vk == VK_LWIN || vk == VK_RWIN;
}

} // namespace

ScreenBlanker::ScreenBlanker() = default;

ScreenBlanker::~ScreenBlanker() {
    Destroy();
}

bool ScreenBlanker::Create(HINSTANCE hInst) {
    hInst_ = hInst;
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst_;
    wc.hCursor       = nullptr;
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    wc.lpszClassName = kBlankerClass;
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kBlankerClass,
        L"",
        WS_POPUP,
        0, 0, 1, 1,
        nullptr, nullptr, hInst_, this
    );
    if (!hwnd_) return false;

    // Prevent Win11 DWM rounded corners from leaking desktop pixels at screen corners
    DWORD corner = DWMWCP_DONOTROUND;
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    return true;
}

void ScreenBlanker::Destroy() {
    Hide();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

void ScreenBlanker::ResizeToVirtualScreen() {
    if (!hwnd_) return;
    int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (vw <= 0 || vh <= 0) {
        vx = 0; vy = 0;
        vw = GetSystemMetrics(SM_CXSCREEN);
        vh = GetSystemMetrics(SM_CYSCREEN);
    }
    SetWindowPos(hwnd_, HWND_TOPMOST, vx, vy, vw, vh, SWP_SHOWWINDOW);
}

void ScreenBlanker::InstallKeyHook() {
    if (!kbHook_) {
        g_activeBlanker = this;
        kbHook_ = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyProc, hInst_, 0);
    }
}

void ScreenBlanker::UninstallKeyHook() {
    if (kbHook_) {
        UnhookWindowsHookEx(kbHook_);
        kbHook_ = nullptr;
    }
    if (g_activeBlanker == this) {
        g_activeBlanker = nullptr;
    }
}

void ScreenBlanker::Show() {
    if (!hwnd_ || active_.load(std::memory_order_relaxed)) return;

    prevFg_ = GetForegroundWindow();
    if (prevFg_ == hwnd_) prevFg_ = nullptr;

    // Snapshot keys currently held down (e.g. Ctrl+Alt+L) so holding or releasing them cannot self-wake
    for (int vk = 0; vk < 256; ++vk) {
        heldAtShow_[vk] = (GetAsyncKeyState(vk) & 0x8000) != 0;
    }

    activatedTick_ = GetTickCount64();
    active_.store(true, std::memory_order_relaxed);

    ResizeToVirtualScreen();
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    SetFocus(hwnd_);
    SetCapture(hwnd_);
    SetCursor(nullptr);
    InvalidateRect(hwnd_, nullptr, TRUE);
    UpdateWindow(hwnd_);

    InstallKeyHook();
    SetTimer(hwnd_, kTimerTopmost, 600, nullptr);
}

void ScreenBlanker::Hide() {
    if (!active_.exchange(false, std::memory_order_relaxed)) {
        UninstallKeyHook();
        return;
    }

    UninstallKeyHook();
    if (hwnd_) {
        KillTimer(hwnd_, kTimerTopmost);
        if (GetCapture() == hwnd_) {
            ReleaseCapture();
        }
        ShowWindow(hwnd_, SW_HIDE);
    }

    if (prevFg_ && IsWindow(prevFg_) && IsWindowVisible(prevFg_) && !IsIconic(prevFg_)) {
        SetForegroundWindow(prevFg_);
    }
    prevFg_ = nullptr;
}

void ScreenBlanker::Toggle() {
    if (IsActive()) Hide();
    else Show();
}

void ScreenBlanker::OnDisplayChange() {
    if (IsActive()) {
        ResizeToVirtualScreen();
    }
}

LRESULT CALLBACK ScreenBlanker::LowLevelKeyProc(int nCode, WPARAM wp, LPARAM lp) {
    ScreenBlanker* self = g_activeBlanker;
    if (nCode == HC_ACTION && self && self->active_.load(std::memory_order_relaxed)) {
        auto* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
        if (kb && (kb->flags & LLKHF_INJECTED) == 0) {
            const DWORD vk = kb->vkCode & 0xFFu;
            if (wp == WM_KEYUP || wp == WM_SYSKEYUP) {
                self->heldAtShow_[vk] = false;
                return CallNextHookEx(self->kbHook_, nCode, wp, lp);
            }
            if (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN) {
                // Allow Win key and Win+L through so user can still lock Windows directly while blanked
                if (IsWinKey(vk)) {
                    return CallNextHookEx(self->kbHook_, nCode, wp, lp);
                }
                if (vk == 'L' &&
                    (((GetAsyncKeyState(VK_LWIN) & 0x8000) != 0) || ((GetAsyncKeyState(VK_RWIN) & 0x8000) != 0))) {
                    PostMessageW(self->hwnd_, kMsgWakeBlanker, 0, 0);
                    return CallNextHookEx(self->kbHook_, nCode, wp, lp);
                }
                const ULONGLONG elapsed = GetTickCount64() - self->activatedTick_;
                if (elapsed < kWakeGuardMs || self->heldAtShow_[vk]) {
                    // Swallow hotkey hold/auto-repeat during guard without waking
                    return 1;
                }
                PostMessageW(self->hwnd_, kMsgWakeBlanker, 0, 0);
                return 1; // Consume the wake keystroke so it never types into underlying apps
            }
        }
    }
    return CallNextHookEx(self ? self->kbHook_ : nullptr, nCode, wp, lp);
}

LRESULT CALLBACK ScreenBlanker::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    auto* self = reinterpret_cast<ScreenBlanker*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->HandleMsg(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT ScreenBlanker::HandleMsg(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND: {
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        FillRect(reinterpret_cast<HDC>(wp), &rc, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        return 1;
    }

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd_, &ps);
        FillRect(hdc, &ps.rcPaint, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        EndPaint(hwnd_, &ps);
        return 0;
    }

    case WM_SETCURSOR:
        SetCursor(nullptr);
        return TRUE;

    // Strictly ignore mouse movement and wheel so desk vibration / accidental bump never wakes screen
    case WM_MOUSEMOVE:
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
        return 0;

    // Wake immediately on any explicit mouse/touchpad button click (after brief guard)
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
    case WM_XBUTTONDOWN:
        if (GetTickCount64() - activatedTick_ >= kWakeGuardMs) {
            Hide();
        }
        return 0;

    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        const DWORD vk = static_cast<DWORD>(wp) & 0xFFu;
        if (!IsWinKey(vk) &&
            (GetTickCount64() - activatedTick_ >= kWakeGuardMs) &&
            !heldAtShow_[vk] &&
            ((lp & 0x40000000L) == 0)) {
            Hide();
        }
        return 0;
    }

    case WM_KEYUP:
    case WM_SYSKEYUP: {
        const DWORD vk = static_cast<DWORD>(wp) & 0xFFu;
        heldAtShow_[vk] = false;
        return 0;
    }

    case kMsgWakeBlanker:
        Hide();
        return 0;

    case WM_TIMER:
        if (wp == kTimerTopmost && IsActive()) {
            // Re-assert topmost gently without disrupting lock screen / UAC secure desktop
            SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            if (GetCapture() != hwnd_ && GetForegroundWindow() == hwnd_) {
                SetCapture(hwnd_);
            }
        }
        return 0;

    case WM_CLOSE:
        Hide();
        return 0;
    }

    return DefWindowProcW(hwnd_, msg, wp, lp);
}

} // namespace turbox
