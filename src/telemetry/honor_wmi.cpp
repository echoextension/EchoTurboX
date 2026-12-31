// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#include "honor_wmi.h"

#include <aclapi.h>
#include <batclass.h>
#include <devguid.h>
#include <sddl.h>
#include <setupapi.h>
#include <winioctl.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwctype>
#include <locale>
#include <sstream>
#include <vector>

namespace turbox {

namespace {

// HONOR MagicBook Art 14 Snapdragon (MRO-XXX / C233) OemWMIMethod WMI GUID
constexpr wchar_t kHonorWmiGuid[]       = L"abbc0f5b-8ea1-11d1-a000-c90629100000";
constexpr wchar_t kWmiSecurityRegPath[] = L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Security";
constexpr wchar_t kDefaultRelPath[]     = L"OemWMIMethod.InstanceName=\"ACPI\\\\PNP0C14\\\\HWMI_0\"";

// Verified OemWMIfun commands (little-endian uint64 in first 8 bytes of u8Input[64])
constexpr uint64_t kCmdFan0Rpm        = 0x00000802ULL;
constexpr uint64_t kCmdFan1Rpm        = 0x00010802ULL;
constexpr uint64_t kCmdVoltAdapterPd  = 0x00010902ULL;
constexpr uint64_t kCmdVoltBattery    = 0x00200902ULL;
constexpr uint64_t kCmdSetBatThresh   = 0x00001003ULL;
constexpr uint64_t kCmdGetBatThresh   = 0x00001103ULL;
constexpr uint64_t kCmdSetChargeOnce  = 0x00001203ULL;
constexpr uint64_t kCmdGetChargeOnce  = 0x00001303ULL;

std::wstring TrimWide(std::wstring s) {
    while (!s.empty() && (s.back() == L'\0' || std::iswspace(s.back()))) s.pop_back();
    size_t start = 0;
    while (start < s.size() && std::iswspace(s[start])) ++start;
    if (start > 0) s.erase(0, start);
    return s;
}

bool IsAccessDeniedHr(HRESULT hr) {
    return hr == WBEM_E_ACCESS_DENIED || hr == E_ACCESSDENIED ||
           hr == HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED);
}

bool ExtractUint8ArrayFromVariant(const VARIANT& v, std::array<uint8_t, 256>& outBuf) {
    outBuf.fill(0);
    if ((v.vt & VT_ARRAY) == 0 || !v.parray) return false;

    SAFEARRAY* sa = v.parray;
    LONG lb = 0, ub = -1;
    if (FAILED(SafeArrayGetLBound(sa, 1, &lb)) || FAILED(SafeArrayGetUBound(sa, 1, &ub)) || ub < lb) {
        return false;
    }
    const LONG count = std::min<LONG>(ub - lb + 1, static_cast<LONG>(outBuf.size()));
    const VARTYPE elemType = static_cast<VARTYPE>(v.vt & VT_TYPEMASK);

    if (elemType == VT_UI1 || elemType == VT_I1) {
        void* raw = nullptr;
        if (FAILED(SafeArrayAccessData(sa, &raw)) || !raw) return false;
        std::memcpy(outBuf.data(), raw, static_cast<size_t>(count));
        SafeArrayUnaccessData(sa);
        return true;
    }
    if (elemType == VT_I4 || elemType == VT_UI4) {
        void* raw = nullptr;
        if (FAILED(SafeArrayAccessData(sa, &raw)) || !raw) return false;
        const auto* arr = static_cast<const uint32_t*>(raw);
        for (LONG i = 0; i < count; ++i) outBuf[static_cast<size_t>(i)] = static_cast<uint8_t>(arr[i] & 0xFFu);
        SafeArrayUnaccessData(sa);
        return true;
    }
    if (elemType == VT_VARIANT) {
        for (LONG i = 0; i < count; ++i) {
            LONG idx = lb + i;
            VARIANT item{};
            VariantInit(&item);
            if (SUCCEEDED(SafeArrayGetElement(sa, &idx, &item))) {
                if (item.vt == VT_UI1)      outBuf[static_cast<size_t>(i)] = item.bVal;
                else if (item.vt == VT_I4)  outBuf[static_cast<size_t>(i)] = static_cast<uint8_t>(item.lVal & 0xFF);
                else if (item.vt == VT_UI4) outBuf[static_cast<size_t>(i)] = static_cast<uint8_t>(item.ulVal & 0xFF);
                VariantClear(&item);
            }
        }
        return true;
    }
    return false;
}

bool ApplyWmiGuidSddl(const std::wstring& sddl) {
    PSECURITY_DESCRIPTOR pSd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &pSd, nullptr) || !pSd) {
        return false;
    }
    BOOL daclPresent   = FALSE;
    BOOL daclDefaulted = FALSE;
    PACL pDacl         = nullptr;
    bool ok            = false;
    if (GetSecurityDescriptorDacl(pSd, &daclPresent, &pDacl, &daclDefaulted) && daclPresent && pDacl) {
        wchar_t guidBuf[64]{};
        wcsncpy_s(guidBuf, kHonorWmiGuid, _TRUNCATE);
        DWORD rc = SetNamedSecurityInfoW(guidBuf, SE_WMIGUID_OBJECT, DACL_SECURITY_INFORMATION,
                                         nullptr, nullptr, pDacl, nullptr);
        ok = (rc == ERROR_SUCCESS);
    }
    LocalFree(pSd);
    return ok;
}

bool QueryWmiUint32Property(IWbemServices* svc, const wchar_t* className, const wchar_t* propName, uint32_t& outVal) {
    outVal = 0;
    if (!svc) return false;
    BSTR bClass = SysAllocString(className);
    if (!bClass) return false;

    IEnumWbemClassObject* en = nullptr;
    HRESULT hr = svc->CreateInstanceEnum(bClass, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en);
    SysFreeString(bClass);
    if (FAILED(hr) || !en) return false;

    IWbemClassObject* obj = nullptr;
    ULONG ret = 0;
    bool found = false;
    if (SUCCEEDED(en->Next(1500, 1, &obj, &ret)) && ret == 1 && obj) {
        VARIANT v{};
        VariantInit(&v);
        if (SUCCEEDED(obj->Get(propName, 0, &v, nullptr, nullptr))) {
            if (v.vt == VT_I4 && v.lVal >= 0) {
                outVal = static_cast<uint32_t>(v.lVal);
                found = true;
            } else if (v.vt == VT_UI4) {
                outVal = v.ulVal;
                found = true;
            }
        }
        VariantClear(&v);
        obj->Release();
    }
    en->Release();
    return found;
}

bool QueryWmiStringProperty(IWbemServices* svc, const wchar_t* className, const wchar_t* propName, std::wstring& outVal) {
    outVal.clear();
    if (!svc) return false;
    BSTR bClass = SysAllocString(className);
    if (!bClass) return false;

    IEnumWbemClassObject* en = nullptr;
    HRESULT hr = svc->CreateInstanceEnum(bClass, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en);
    SysFreeString(bClass);
    if (FAILED(hr) || !en) return false;

    IWbemClassObject* obj = nullptr;
    ULONG ret = 0;
    bool found = false;
    if (SUCCEEDED(en->Next(1500, 1, &obj, &ret)) && ret == 1 && obj) {
        VARIANT v{};
        VariantInit(&v);
        if (SUCCEEDED(obj->Get(propName, 0, &v, nullptr, nullptr)) && v.vt == VT_BSTR && v.bstrVal) {
            outVal = TrimWide(v.bstrVal);
            found = !outVal.empty();
        }
        VariantClear(&v);
        obj->Release();
    }
    en->Release();
    return found;
}

} // namespace

HonorWmiHardware::HonorWmiHardware() = default;

HonorWmiHardware::~HonorWmiHardware() {
    ReleaseWmi();
}

void HonorWmiHardware::ReleaseWmi() {
    if (inParamsDef_) {
        inParamsDef_->Release();
        inParamsDef_ = nullptr;
    }
    if (svc_) {
        svc_->Release();
        svc_ = nullptr;
    }
    instanceRelPath_.clear();
}

bool HonorWmiHardware::EnsureWmiConnected() {
    if (svc_) return true;

    IWbemLocator* loc = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator,
                                  reinterpret_cast<void**>(&loc));
    if (FAILED(hr) || !loc) return false;

    BSTR ns = SysAllocString(L"ROOT\\WMI");
    if (!ns) {
        loc->Release();
        return false;
    }

    IWbemServices* svc = nullptr;
    hr = loc->ConnectServer(ns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &svc);
    SysFreeString(ns);
    loc->Release();
    if (FAILED(hr) || !svc) return false;

    CoSetProxyBlanket(svc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                      RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
    svc_ = svc;

    // Inspect MOF class schema (always readable by standard users) to cache OemWMIfun input template
    BSTR bClass = SysAllocString(L"OemWMIMethod");
    if (bClass) {
        IWbemClassObject* clsObj = nullptr;
        if (SUCCEEDED(svc_->GetObject(bClass, 0, nullptr, &clsObj, nullptr)) && clsObj) {
            snap_.wmiClassPresent = true;
            IWbemClassObject* inDef = nullptr;
            if (SUCCEEDED(clsObj->GetMethod(L"OemWMIfun", 0, &inDef, nullptr)) && inDef) {
                inParamsDef_ = inDef;
            }
            clsObj->Release();
        }
        SysFreeString(bClass);
    }

    return true;
}

bool HonorWmiHardware::DiscoverInstancePath(bool& outAccessDenied) {
    outAccessDenied = false;
    if (!instanceRelPath_.empty()) return true;
    if (!EnsureWmiConnected() || !snap_.wmiClassPresent) return false;

    BSTR bClass = SysAllocString(L"OemWMIMethod");
    if (!bClass) return false;

    IEnumWbemClassObject* en = nullptr;
    HRESULT hr = svc_->CreateInstanceEnum(bClass, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en);
    SysFreeString(bClass);
    if (IsAccessDeniedHr(hr)) {
        outAccessDenied = true;
        return false;
    }
    if (FAILED(hr) || !en) return false;

    IWbemClassObject* obj = nullptr;
    ULONG ret = 0;
    hr = en->Next(1500, 1, &obj, &ret);
    if (IsAccessDeniedHr(hr)) {
        outAccessDenied = true;
    } else if (SUCCEEDED(hr) && ret == 1 && obj) {
        VARIANT v{};
        VariantInit(&v);
        if (SUCCEEDED(obj->Get(L"__RELPATH", 0, &v, nullptr, nullptr)) && v.vt == VT_BSTR && v.bstrVal) {
            instanceRelPath_ = v.bstrVal;
        }
        VariantClear(&v);
        obj->Release();
    }
    en->Release();

    if (instanceRelPath_.empty() && !outAccessDenied) {
        instanceRelPath_ = kDefaultRelPath;
    }
    return !instanceRelPath_.empty();
}

bool HonorWmiHardware::ExecOemFun(uint64_t cmd, std::array<uint8_t, 256>& outBuf, bool& outAccessDenied) {
    outAccessDenied = false;
    outBuf.fill(0);

    if (!EnsureWmiConnected() || !inParamsDef_) return false;
    if (!DiscoverInstancePath(outAccessDenied)) return false;

    IWbemClassObject* inParams = nullptr;
    if (FAILED(inParamsDef_->SpawnInstance(0, &inParams)) || !inParams) return false;

    SAFEARRAY* sa = SafeArrayCreateVector(VT_UI1, 0, 64);
    if (!sa) {
        inParams->Release();
        return false;
    }
    void* raw = nullptr;
    if (SUCCEEDED(SafeArrayAccessData(sa, &raw)) && raw) {
        std::memset(raw, 0, 64);
        std::memcpy(raw, &cmd, sizeof(cmd));
        SafeArrayUnaccessData(sa);
    }

    VARIANT vIn{};
    VariantInit(&vIn);
    vIn.vt     = VT_ARRAY | VT_UI1;
    vIn.parray = sa;
    HRESULT hr = inParams->Put(L"u8Input", 0, &vIn, 0);
    VariantClear(&vIn); // releases sa
    if (FAILED(hr)) {
        inParams->Release();
        return false;
    }

    BSTR bPath   = SysAllocString(instanceRelPath_.c_str());
    BSTR bMethod = SysAllocString(L"OemWMIfun");
    IWbemClassObject* outParams = nullptr;
    if (bPath && bMethod) {
        hr = svc_->ExecMethod(bPath, bMethod, 0, nullptr, inParams, &outParams, nullptr);
    } else {
        hr = E_OUTOFMEMORY;
    }
    if (bPath)   SysFreeString(bPath);
    if (bMethod) SysFreeString(bMethod);
    inParams->Release();

    if (IsAccessDeniedHr(hr)) {
        outAccessDenied = true;
        if (outParams) outParams->Release();
        return false;
    }
    if (hr == RPC_E_DISCONNECTED || hr == WBEM_E_TRANSPORT_FAILURE) {
        if (outParams) outParams->Release();
        ReleaseWmi();
        return false;
    }
    if (FAILED(hr) || !outParams) {
        if (outParams) outParams->Release();
        return false;
    }

    VARIANT vOut{};
    VariantInit(&vOut);
    bool ok = false;
    if (SUCCEEDED(outParams->Get(L"u8Output", 0, &vOut, nullptr, nullptr))) {
        if (ExtractUint8ArrayFromVariant(vOut, outBuf) && outBuf[0] == 0) {
            ok = true;
        }
    }
    VariantClear(&vOut);
    outParams->Release();
    return ok;
}

bool HonorWmiHardware::ReadNativeBatteryHealthIoctl() {
    HDEVINFO hdev = SetupDiGetClassDevsW(&GUID_DEVCLASS_BATTERY, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (hdev == INVALID_HANDLE_VALUE) return false;

    SP_DEVICE_INTERFACE_DATA did{};
    did.cbSize = sizeof(did);
    bool gotValid = false;

    for (DWORD idx = 0; SetupDiEnumDeviceInterfaces(hdev, nullptr, &GUID_DEVCLASS_BATTERY, idx, &did); ++idx) {
        DWORD reqSize = 0;
        SetupDiGetDeviceInterfaceDetailW(hdev, &did, nullptr, 0, &reqSize, nullptr);
        if (reqSize == 0) continue;

        std::vector<BYTE> buf(reqSize, 0);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buf.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(hdev, &did, detail, reqSize, nullptr, nullptr)) continue;

        HANDLE hBat = CreateFileW(detail->DevicePath, GENERIC_READ | GENERIC_WRITE,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hBat == INVALID_HANDLE_VALUE) continue;

        ULONG wait = 0, tag = 0;
        DWORD br = 0;
        if (DeviceIoControl(hBat, IOCTL_BATTERY_QUERY_TAG, &wait, sizeof(wait), &tag, sizeof(tag), &br, nullptr) && tag != 0) {
            BATTERY_QUERY_INFORMATION bqi{};
            bqi.BatteryTag       = tag;
            bqi.InformationLevel = BatteryInformation;

            BATTERY_INFORMATION bi{};
            if (DeviceIoControl(hBat, IOCTL_BATTERY_QUERY_INFORMATION, &bqi, sizeof(bqi), &bi, sizeof(bi), &br, nullptr)) {
                const bool isRelative = (bi.Capabilities & BATTERY_CAPACITY_RELATIVE) != 0;
                if (!isRelative && bi.DesignedCapacity > 0 && bi.FullChargedCapacity > 0) {
                    snap_.batteryDesignWh  = static_cast<double>(bi.DesignedCapacity) / 1000.0;
                    snap_.batteryFullWh    = static_cast<double>(bi.FullChargedCapacity) / 1000.0;
                    snap_.batteryHealthPct = std::clamp(100.0 * snap_.batteryFullWh / snap_.batteryDesignWh, 0.0, 100.0);
                    gotValid = true;
                }
                if (bi.CycleCount > 0 || gotValid) {
                    snap_.batteryCycleCount = static_cast<int>(bi.CycleCount);
                }
            }

            bqi.InformationLevel = BatteryManufactureName;
            wchar_t manuf[128]{};
            if (DeviceIoControl(hBat, IOCTL_BATTERY_QUERY_INFORMATION, &bqi, sizeof(bqi), manuf, sizeof(manuf) - sizeof(wchar_t), &br, nullptr)) {
                std::wstring trimmed = TrimWide(manuf);
                if (!trimmed.empty()) snap_.batteryVendor = std::move(trimmed);
            }
        }
        CloseHandle(hBat);
        if (gotValid) break;
    }

    SetupDiDestroyDeviceInfoList(hdev);
    return gotValid;
}

bool HonorWmiHardware::ReadNativeBatteryHealthWmi() {
    if (!EnsureWmiConnected()) return false;
    uint32_t design = 0, full = 0, cycles = 0;
    bool okDesign = QueryWmiUint32Property(svc_, L"BatteryStaticData", L"DesignedCapacity", design);
    bool okFull   = QueryWmiUint32Property(svc_, L"BatteryFullChargedCapacity", L"FullChargedCapacity", full);
    if (okDesign && okFull && design > 0 && full > 0) {
        snap_.batteryDesignWh  = static_cast<double>(design) / 1000.0;
        snap_.batteryFullWh    = static_cast<double>(full) / 1000.0;
        snap_.batteryHealthPct = std::clamp(100.0 * snap_.batteryFullWh / snap_.batteryDesignWh, 0.0, 100.0);
    }
    if (QueryWmiUint32Property(svc_, L"BatteryCycleCount", L"CycleCount", cycles)) {
        snap_.batteryCycleCount = static_cast<int>(cycles);
    }
    if (snap_.batteryVendor.empty()) {
        std::wstring manuf;
        if (QueryWmiStringProperty(svc_, L"BatteryStaticData", L"ManufactureName", manuf)) {
            snap_.batteryVendor = std::move(manuf);
        }
    }
    return okDesign && okFull && design > 0 && full > 0;
}

void HonorWmiHardware::ReadNativeBatteryHealth() {
    if (!ReadNativeBatteryHealthIoctl()) {
        ReadNativeBatteryHealthWmi();
    } else if (snap_.batteryVendor.empty()) {
        if (EnsureWmiConnected()) {
            std::wstring manuf;
            if (QueryWmiStringProperty(svc_, L"BatteryStaticData", L"ManufactureName", manuf)) {
                snap_.batteryVendor = std::move(manuf);
            }
        }
    }
    lastHealthReadMs_ = GetTickCount64();
}

std::wstring HonorWmiHardware::MapThresholdsToMode(int startPct, int endPct) {
    if (startPct == 40 && endPct == 70)  return L"home";
    if (startPct == 70 && endPct == 90)  return L"office";
    if (startPct == 95 && endPct == 100) return L"travel";
    if (endPct <= 75 && endPct > 0)      return L"home";
    if (endPct <= 92 && endPct > 75)     return L"office";
    if (startPct >= 90 && endPct == 100) return L"travel";
    return L"off";
}

void HonorWmiHardware::ClearAuthorizedTelemetry() {
    snap_.wmiAuthorized      = false;
    snap_.fansValid          = false;
    snap_.fan0Rpm            = 0;
    snap_.fan1Rpm            = 0;
    snap_.fan0TargetRpm      = 0;
    snap_.fan1TargetRpm      = 0;
    snap_.batteryVoltV       = 0.0;
    snap_.adapterVoltV       = 0.0;
    snap_.batteryGuardMode   = L"off";
    snap_.batteryChargeStart = 0;
    snap_.batteryChargeEnd   = 100;
    snap_.batteryChargeOnce  = false;
}

void HonorWmiHardware::SyncEcBatteryThresholds() {
    if (!snap_.wmiAuthorized) return;
    std::array<uint8_t, 256> out{};
    bool denied = false;
    if (ExecOemFun(kCmdGetBatThresh, out, denied)) {
        const int st = static_cast<int>(out[1]);
        const int ed = static_cast<int>(out[2]);
        if (ed > 0 && ed <= 100 && st >= 0 && st <= ed) {
            snap_.batteryChargeStart = st;
            snap_.batteryChargeEnd   = ed;
            snap_.batteryGuardMode   = MapThresholdsToMode(st, ed);
        }
    } else if (denied) {
        ClearAuthorizedTelemetry();
        return;
    }

    if (ExecOemFun(kCmdGetChargeOnce, out, denied)) {
        snap_.batteryChargeOnce = (out[1] == 1);
    } else if (denied) {
        ClearAuthorizedTelemetry();
        return;
    }
    lastEcSyncMs_ = GetTickCount64();
}

void HonorWmiHardware::Initialize() {
    ReadNativeBatteryHealth();
    RefreshAuthorization();
}

bool HonorWmiHardware::RefreshAuthorization() {
    // Drop cached instance path so newly granted or newly revoked WMI ACLs are tested cleanly
    instanceRelPath_.clear();
    lastAuthProbeMs_ = GetTickCount64();

    if (!EnsureWmiConnected() || !snap_.wmiClassPresent) {
        ClearAuthorizedTelemetry();
        return false;
    }

    std::array<uint8_t, 256> out{};
    bool denied = false;
    if (ExecOemFun(kCmdFan0Rpm, out, denied)) {
        snap_.wmiAuthorized = true;
        Sample(true);
        return true;
    }

    ClearAuthorizedTelemetry();
    return false;
}

void HonorWmiHardware::Sample(bool forceEcSync) {
    const ULONGLONG now = GetTickCount64();

    // Refresh native battery health every 60 seconds (zero UAC)
    if (lastHealthReadMs_ == 0 || (now - lastHealthReadMs_) >= 60000ULL) {
        ReadNativeBatteryHealth();
    }

    if (!snap_.wmiAuthorized) {
        // Gentle 30-second background re-probe in case ACL was granted externally
        if (snap_.wmiClassPresent && (now - lastAuthProbeMs_) >= 30000ULL) {
            RefreshAuthorization();
        }
        return;
    }

    std::array<uint8_t, 256> out0{}, out1{};
    bool denied = false;
    bool ok0 = ExecOemFun(kCmdFan0Rpm, out0, denied);
    if (denied) {
        ClearAuthorizedTelemetry();
        return;
    }
    bool ok1 = ExecOemFun(kCmdFan1Rpm, out1, denied);
    if (denied) {
        ClearAuthorizedTelemetry();
        return;
    }

    if (ok0 && ok1) {
        snap_.fan0Rpm       = static_cast<int>(out0[1]) | (static_cast<int>(out0[2]) << 8);
        snap_.fan0TargetRpm = static_cast<int>(out0[3]) | (static_cast<int>(out0[4]) << 8);
        snap_.fan1Rpm       = static_cast<int>(out1[1]) | (static_cast<int>(out1[2]) << 8);
        snap_.fan1TargetRpm = static_cast<int>(out1[3]) | (static_cast<int>(out1[4]) << 8);
        snap_.fansValid     = true;
    } else {
        snap_.fansValid = false;
    }

    // Battery cell voltage (mV at out[2..3]) and PD adapter voltage (mV at out[2..3])
    std::array<uint8_t, 256> outVb{}, outVa{};
    if (ExecOemFun(kCmdVoltBattery, outVb, denied)) {
        const int mv = static_cast<int>(outVb[2]) | (static_cast<int>(outVb[3]) << 8);
        if (mv > 1000 && mv < 30000) snap_.batteryVoltV = static_cast<double>(mv) / 1000.0;
    } else if (denied) {
        ClearAuthorizedTelemetry();
        return;
    }

    if (ExecOemFun(kCmdVoltAdapterPd, outVa, denied)) {
        const int mv = static_cast<int>(outVa[2]) | (static_cast<int>(outVa[3]) << 8);
        snap_.adapterVoltV = (mv >= 3000 && mv <= 35000) ? (static_cast<double>(mv) / 1000.0) : 0.0;
    } else if (denied) {
        ClearAuthorizedTelemetry();
        return;
    }

    if (forceEcSync || lastEcSyncMs_ == 0 || (now - lastEcSyncMs_) >= 10000ULL) {
        SyncEcBatteryThresholds();
    }
}

bool HonorWmiHardware::SetBatteryGuardMode(const std::wstring& modeKey) {
    if (!snap_.wmiAuthorized) return false;

    uint64_t startPct = 0;
    uint64_t endPct   = 100;
    if (modeKey == L"home") {
        startPct = 40;
        endPct   = 70;
    } else if (modeKey == L"office") {
        startPct = 70;
        endPct   = 90;
    } else if (modeKey == L"travel") {
        startPct = 95;
        endPct   = 100;
    } else if (modeKey == L"off") {
        startPct = 0;
        endPct   = 100;
    } else {
        return false;
    }

    std::array<uint8_t, 256> out{};
    bool denied = false;
    const uint64_t cmd = kCmdSetBatThresh | (startPct << 16) | (endPct << 24);
    if (!ExecOemFun(cmd, out, denied)) {
        if (denied) ClearAuthorizedTelemetry();
        return false;
    }

    // Clear any lingering one-time full charge flag when switching presets
    if (snap_.batteryChargeOnce) {
        std::array<uint8_t, 256> outOnce{};
        ExecOemFun(kCmdSetChargeOnce | (2ULL << 16), outOnce, denied);
    }

    SyncEcBatteryThresholds();
    return true;
}

bool HonorWmiHardware::SetBatteryChargeOnce(bool enable) {
    if (!snap_.wmiAuthorized) return false;
    std::array<uint8_t, 256> out{};
    bool denied = false;
    const uint64_t flag = enable ? 1ULL : 2ULL;
    if (!ExecOemFun(kCmdSetChargeOnce | (flag << 16), out, denied)) {
        if (denied) ClearAuthorizedTelemetry();
        return false;
    }
    SyncEcBatteryThresholds();
    return true;
}

std::wstring HonorWmiHardware::GetCurrentUserSidString() {
    HANDLE hTok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hTok) || !hTok) return L"";

    DWORD need = 0;
    GetTokenInformation(hTok, TokenUser, nullptr, 0, &need);
    std::wstring result;
    if (need > 0) {
        std::vector<BYTE> buf(need, 0);
        if (GetTokenInformation(hTok, TokenUser, buf.data(), need, &need)) {
            const auto* tu = reinterpret_cast<const TOKEN_USER*>(buf.data());
            LPWSTR sidStr = nullptr;
            if (tu && tu->User.Sid && ConvertSidToStringSidW(tu->User.Sid, &sidStr) && sidStr) {
                result = sidStr;
                LocalFree(sidStr);
            }
        }
    }
    CloseHandle(hTok);
    return result;
}

bool HonorWmiHardware::GrantWmiAclForSid(const std::wstring& sid) {
    if (sid.size() < 8 || sid.compare(0, 4, L"S-1-") != 0) return false;
    PSID parsed = nullptr;
    if (!ConvertStringSidToSidW(sid.c_str(), &parsed) || !parsed) return false;
    LocalFree(parsed);

    // Least privilege: System + Administrators keep full control; only current user gets READ_CONTROL | WMIGUID_QUERY | WMIGUID_EXECUTE
    const std::wstring sddl =
        L"D:(A;;0x00120FFF;;;SY)(A;;0x00120FFF;;;BA)(A;;0x00020011;;;" + sid + L")";
    return ApplyWmiGuidSddl(sddl);
}

bool HonorWmiHardware::RevokeWmiAcl() {
    // 1. Live-reset kernel WMI GUID DACL to factory SY+BA only (takes effect immediately without reboot)
    const bool liveReset = ApplyWmiGuidSddl(L"D:(A;;0x00120FFF;;;SY)(A;;0x00120FFF;;;BA)");
    // 2. Remove persisted custom security descriptor value from HKLM registry
    const LSTATUS rc = RegDeleteKeyValueW(HKEY_LOCAL_MACHINE, kWmiSecurityRegPath, kHonorWmiGuid);
    const bool regClean = (rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND);
    return liveReset && regClean;
}

bool HonorWmiHardware::Probe(std::wstring& outReport) {
    HonorWmiHardware hw;
    hw.Initialize();
    const auto& s = hw.Snapshot();
    std::wostringstream ss;
    ss.imbue(std::locale::classic());
    ss << L"WmiClass=" << (s.wmiClassPresent ? 1 : 0)
       << L", Authorized=" << (s.wmiAuthorized ? 1 : 0)
       << L", Health=" << s.batteryHealthPct << L"% (" << s.batteryFullWh << L"/" << s.batteryDesignWh << L"Wh)"
       << L", Cycles=" << s.batteryCycleCount
       << L", Vendor=" << (s.batteryVendor.empty() ? L"N/A" : s.batteryVendor);
    if (s.wmiAuthorized) {
        ss << L", Fans=" << (s.fansValid ? (std::to_wstring(s.fan0Rpm) + L"/" + std::to_wstring(s.fan1Rpm) + L" RPM") : L"N/A")
           << L", Vbat=" << s.batteryVoltV << L"V, Vpd=" << s.adapterVoltV << L"V"
           << L", Guard=" << s.batteryGuardMode << L" (" << s.batteryChargeStart << L"-" << s.batteryChargeEnd
           << L"%, once=" << (s.batteryChargeOnce ? 1 : 0) << L")";
    }
    outReport = ss.str();
    return s.batteryHealthPct > 0.0;
}

} // namespace turbox
