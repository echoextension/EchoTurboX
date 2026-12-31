// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#include "camera_monitor.h"
#include <cfgmgr32.h>
#include <dbt.h>
#include <devpropdef.h>
#include <wbemidl.h>
#include <wrl/client.h>
#include <cwctype>
#include <vector>

namespace turbox {

using Microsoft::WRL::ComPtr;

namespace {

// DEVPKEY_Device_PhysicalDeviceLocation: {540b947e-8b40-45bc-a8a2-6a0b894cbda2}, pid=9
constexpr DEVPROPKEY kDevPkeyPld = {
    { 0x540b947e, 0x8b40, 0x45bc, { 0xa8, 0xa2, 0x6a, 0x0b, 0x89, 0x4c, 0xbd, 0xa2 } },
    9
};

// GUID_DEVINTERFACE_USB_DEVICE & KSCATEGORY_VIDEO_CAMERA
constexpr GUID kGuidUsbDevice = { 0xA5DCBF10, 0x6530, 0x11D2, { 0x90, 0x1F, 0x00, 0xC0, 0x4F, 0xB9, 0x51, 0xED } };
constexpr GUID kGuidVideoCam  = { 0xE5323777, 0xF976, 0x4F5B, { 0x9B, 0x55, 0xB9, 0x46, 0x99, 0xC4, 0x6E, 0x44 } };

// Verified HONOR MagicBook Art 14 OemWMIEvent.Force codes (Snapdragon MRO-XXX & Intel MRA-XXX)
constexpr uint32_t kWmiCamEjected  = 0x2E0;
constexpr uint32_t kWmiCamStored   = 0x2E1;
constexpr uint32_t kWmiHallFront   = 0x2E2;
constexpr uint32_t kWmiHallRear    = 0x2E3;
constexpr uint32_t kWmiFnF10       = 0x28A;
constexpr uint32_t kWmiFnF11       = 0x28B;
constexpr uint32_t kWmiFnF12       = 0x28E;

std::wstring ToUpper(const std::wstring& s) {
    std::wstring out = s;
    for (auto& ch : out) ch = static_cast<wchar_t>(std::towupper(ch));
    return out;
}

class OemWmiSink final : public IWbemObjectSink {
public:
    using ForceFn = std::function<void(uint32_t)>;

    explicit OemWmiSink(ForceFn fn) : fn_(std::move(fn)) {}

    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IWbemObjectSink) {
            *ppv = static_cast<IWbemObjectSink*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE Indicate(LONG objCount, IWbemClassObject** objs) override {
        if (!objs || objCount <= 0) return WBEM_S_NO_ERROR;
        for (LONG i = 0; i < objCount; ++i) {
            if (!objs[i]) continue;
            VARIANT vt;
            VariantInit(&vt);
            if (SUCCEEDED(objs[i]->Get(L"Force", 0, &vt, nullptr, nullptr))) {
                uint32_t code = 0;
                bool valid = false;
                if (vt.vt == VT_I4)       { code = static_cast<uint32_t>(vt.lVal);  valid = true; }
                else if (vt.vt == VT_UI4) { code = static_cast<uint32_t>(vt.ulVal); valid = true; }
                else if (vt.vt == VT_I2)  { code = static_cast<uint32_t>(vt.iVal);  valid = true; }
                else if (vt.vt == VT_UI2) { code = static_cast<uint32_t>(vt.uiVal); valid = true; }
                if (valid && fn_) fn_(code);
            }
            VariantClear(&vt);
        }
        return WBEM_S_NO_ERROR;
    }

    HRESULT STDMETHODCALLTYPE SetStatus(LONG, HRESULT, BSTR, IWbemClassObject*) override {
        return WBEM_S_NO_ERROR;
    }

private:
    ForceFn            fn_;
    std::atomic<ULONG> ref_{ 1 };
};

} // namespace

MagneticCameraMonitor::MagneticCameraMonitor() {
    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
}

MagneticCameraMonitor::~MagneticCameraMonitor() {
    Stop();
    if (stopEvent_) {
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
    }
}

bool MagneticCameraMonitor::QueryUsbCameraState(bool& outPresent, int& outOrientation, std::wstring* outId) {
    outPresent     = false;
    outOrientation = 0;

    ULONG listLen = 0;
    CONFIGRET cr = CM_Get_Device_ID_List_SizeW(
        &listLen, L"USB", CM_GETIDLIST_FILTER_ENUMERATOR | CM_GETIDLIST_FILTER_PRESENT);
    if (cr != CR_SUCCESS || listLen <= 1) return true;

    std::vector<wchar_t> buf(listLen + 2, L'\0');
    cr = CM_Get_Device_ID_ListW(
        L"USB", buf.data(), listLen, CM_GETIDLIST_FILTER_ENUMERATOR | CM_GETIDLIST_FILTER_PRESENT);
    if (cr != CR_SUCCESS) return false;

    for (const wchar_t* p = buf.data(); *p != L'\0'; p += wcslen(p) + 1) {
        std::wstring id(p);
        std::wstring up = ToUpper(id);
        // HONOR MagicBook Art 14 Shine-Optics magnetic camera: VID_3277 (PID_00B6 Snapdragon / PID_00A8 Intel), UVC interface MI_00
        if (up.find(L"VID_3277") != std::wstring::npos && up.find(L"MI_00") != std::wstring::npos) {
            DEVINST devInst = 0;
            if (CM_Locate_DevNodeW(&devInst, const_cast<DEVINSTID_W>(id.c_str()), CM_LOCATE_DEVNODE_NORMAL) == CR_SUCCESS) {
                outPresent = true;
                if (outId) *outId = id;

                DEVPROPTYPE propType = 0;
                BYTE pld[64]{};
                ULONG pldSz = sizeof(pld);
                if (CM_Get_DevNode_PropertyW(devInst, &kDevPkeyPld, &propType, pld, &pldSz, 0) == CR_SUCCESS && pldSz >= 9) {
                    int panel = (pld[8] >> 3) & 0x07;
                    if (panel == 4) {
                        outOrientation = 1; // Front (0x61 on Snapdragon MRO-XXX / Front=4 on Intel MRA-XXX)
                    } else if (panel == 5 || pld[8] == 0x51) {
                        outOrientation = 2; // Rear  (0x51 on Snapdragon MRO-XXX / Back=5 on Intel MRA-XXX)
                    }
                }
                return true;
            }
        }
    }
    return true;
}

bool MagneticCameraMonitor::Start(HWND hostHwnd, EventCallback cb, FnKeyCallback fnKeyCb) {
    Stop();
    hostHwnd_      = hostHwnd;
    callback_      = std::move(cb);
    fnKeyCallback_ = std::move(fnKeyCb);

    // Snapshot initial USB camera presence without firing a startup popup
    bool initPresent = false;
    int initOrient   = 0;
    QueryUsbCameraState(initPresent, initOrient);
    wasUsbPresent_.store(initPresent, std::memory_order_relaxed);
    if (initOrient == 2) lastHallRear_.store(true, std::memory_order_relaxed);
    else if (initOrient == 1) lastHallRear_.store(false, std::memory_order_relaxed);

    // Register PnP notifications for USB & Camera device interfaces
    if (hostHwnd_) {
        DEV_BROADCAST_DEVICEINTERFACE_W dbi{};
        dbi.dbcc_size       = sizeof(dbi);
        dbi.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
        dbi.dbcc_classguid  = kGuidUsbDevice;
        devNotifUsb_ = RegisterDeviceNotificationW(hostHwnd_, &dbi, DEVICE_NOTIFY_WINDOW_HANDLE);

        dbi.dbcc_classguid  = kGuidVideoCam;
        devNotifCam_ = RegisterDeviceNotificationW(hostHwnd_, &dbi, DEVICE_NOTIFY_WINDOW_HANDLE);
    }

    stopping_.store(false, std::memory_order_relaxed);
    if (stopEvent_) ResetEvent(stopEvent_);
    wmiThread_ = std::thread(&MagneticCameraMonitor::WmiWorkerLoop, this);
    return true;
}

void MagneticCameraMonitor::Stop() {
    stopping_.store(true, std::memory_order_relaxed);
    if (stopEvent_) SetEvent(stopEvent_);
    if (wmiThread_.joinable()) {
        wmiThread_.join();
    }
    wmiSubscribed_.store(false, std::memory_order_relaxed);

    if (devNotifUsb_) { UnregisterDeviceNotification(devNotifUsb_); devNotifUsb_ = nullptr; }
    if (devNotifCam_) { UnregisterDeviceNotification(devNotifCam_); devNotifCam_ = nullptr; }
    hostHwnd_ = nullptr;
}

void MagneticCameraMonitor::OnWmiForceCode(uint32_t code) {
    ULONGLONG now = GetTickCount64();
    if (code == kWmiCamEjected) {
        ULONGLONG prev = lastEjectTick_.exchange(now, std::memory_order_relaxed);
        if (now - prev >= 250 && callback_) {
            callback_(CameraEvent::Ejected);
        }
    } else if (code == kWmiCamStored) {
        ULONGLONG prev = lastStoreTick_.exchange(now, std::memory_order_relaxed);
        if (now - prev >= 250 && callback_) {
            callback_(CameraEvent::Stored);
        }
    } else if (code == kWmiHallFront) {
        // Silently track Hall polarity — never pop UI on raw Hall bounce
        lastHallRear_.store(false, std::memory_order_relaxed);
    } else if (code == kWmiHallRear) {
        lastHallRear_.store(true, std::memory_order_relaxed);
    } else if (code == kWmiFnF10 || code == kWmiFnF11 || code == kWmiFnF12) {
        HonorFnKey fk = (code == kWmiFnF10) ? HonorFnKey::F10
                      : (code == kWmiFnF11) ? HonorFnKey::F11
                                            : HonorFnKey::F12;
        const int idx = static_cast<int>(fk);
        ULONGLONG prev = lastFnTick_[idx].exchange(now, std::memory_order_relaxed);
        if (now - prev >= 220 && fnKeyCallback_) {
            fnKeyCallback_(fk);
        }
    }
}

void MagneticCameraMonitor::CheckUsbStateNow() {
    bool curPresent = false;
    int orient      = 0;
    if (!QueryUsbCameraState(curPresent, orient)) return;

    bool prevPresent = wasUsbPresent_.exchange(curPresent, std::memory_order_relaxed);
    if (!prevPresent && curPresent) {
        // Newly magnetically docked! Trust hardware _PLD first, fall back to Hall polarity.
        bool isRear = (orient == 2) ? true : ((orient == 1) ? false : lastHallRear_.load(std::memory_order_relaxed));
        if (callback_) {
            callback_(isRear ? CameraEvent::Rear : CameraEvent::Front);
        }
    } else if (prevPresent && !curPresent) {
        // Detached from top magnetic dock (USB VID_3277 MI_00 removed)
        if (callback_) {
            callback_(CameraEvent::Detached);
        }
    }
}

void MagneticCameraMonitor::WmiWorkerLoop() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    while (!stopping_.load(std::memory_order_relaxed)) {
        ComPtr<IWbemLocator> locator;
        HRESULT hr = CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(locator.GetAddressOf()));
        if (FAILED(hr) || !locator) {
            WaitForSingleObject(stopEvent_, 3000);
            continue;
        }

        ComPtr<IWbemServices> services;
        BSTR ns = SysAllocString(L"ROOT\\WMI");
        hr = locator->ConnectServer(ns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, services.GetAddressOf());
        SysFreeString(ns);
        if (FAILED(hr) || !services) {
            WaitForSingleObject(stopEvent_, 3000);
            continue;
        }

        CoSetProxyBlanket(services.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                          RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);

        OemWmiSink* rawSink = new OemWmiSink([this](uint32_t code) {
            OnWmiForceCode(code);
        });

        BSTR lang  = SysAllocString(L"WQL");
        BSTR query = SysAllocString(L"SELECT * FROM OemWMIEvent");
        hr = services->ExecNotificationQueryAsync(lang, query, WBEM_FLAG_SEND_STATUS, nullptr, rawSink);
        SysFreeString(query);
        SysFreeString(lang);

        if (SUCCEEDED(hr)) {
            wmiSubscribed_.store(true, std::memory_order_relaxed);
            WaitForSingleObject(stopEvent_, INFINITE);
            services->CancelAsyncCall(rawSink);
            wmiSubscribed_.store(false, std::memory_order_relaxed);
            rawSink->Release();
            break;
        }

        rawSink->Release();
        WaitForSingleObject(stopEvent_, 5000);
    }

    CoUninitialize();
}

bool MagneticCameraMonitor::Probe(std::wstring& outSummary) {
    bool wmiOk = false;
    {
        ComPtr<IWbemLocator> locator;
        if (SUCCEEDED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(locator.GetAddressOf()))) && locator) {
            ComPtr<IWbemServices> svc;
            BSTR ns = SysAllocString(L"ROOT\\WMI");
            if (SUCCEEDED(locator->ConnectServer(ns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, svc.GetAddressOf())) && svc) {
                CoSetProxyBlanket(svc.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                                  RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
                BSTR cls = SysAllocString(L"OemWMIEvent");
                ComPtr<IWbemClassObject> obj;
                if (SUCCEEDED(svc->GetObject(cls, 0, nullptr, obj.GetAddressOf(), nullptr)) && obj) {
                    wmiOk = true;
                }
                SysFreeString(cls);
            }
            SysFreeString(ns);
        }
    }

    bool present = false;
    int orient   = 0;
    std::wstring devId;
    QueryUsbCameraState(present, orient, &devId);

    const wchar_t* orientStr = (orient == 1) ? L"Front" : ((orient == 2) ? L"Rear" : L"None");
    wchar_t buf[256]{};
    swprintf_s(buf, L"OemWMIEvent=%d, UsbPresent=%d, Orient=%ls", wmiOk ? 1 : 0, present ? 1 : 0, orientStr);
    outSummary = buf;
    return wmiOk;
}

} // namespace turbox
