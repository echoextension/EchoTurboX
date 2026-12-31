// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#include "ufs_monitor.h"

#include <winioctl.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <cwctype>
#include <locale>
#include <sstream>
#include <vector>

namespace turbox {

namespace {

constexpr int   kBusTypeUfsValue = 19; // BusTypeUfs (0x13) in STORAGE_BUS_TYPE

// JEDEC UFS 3.1/4.0 Descriptor IDNs
constexpr DWORD kDescDevice      = 0x00;
constexpr DWORD kDescString      = 0x05;
constexpr DWORD kDescGeometry    = 0x07;
constexpr DWORD kDescHealth      = 0x09;

// JEDEC UFS 3.1/4.0 Attribute IDNs
constexpr DWORD kAttrHighTemp    = 0x19;
constexpr DWORD kAttrThrottling  = 0x1B;
constexpr DWORD kAttrWbAvail     = 0x1D;
constexpr DWORD kAttrWbLifeEst   = 0x1E;
constexpr DWORD kAttrWbCurSize   = 0x1F;

// MIPI UniPro PA DME Attribute IDs
constexpr DWORD kDmeActiveTxLanes = 0x1560;
constexpr DWORD kDmeTxGear        = 0x1568;
constexpr DWORD kDmeRxGear        = 0x1583;

uint16_t Be16(const uint8_t* p) {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

uint32_t Be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8)  |
            static_cast<uint32_t>(p[3]);
}

uint64_t Be64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = (v << 8) | p[i];
    return v;
}

std::wstring TrimWide(std::wstring s) {
    while (!s.empty() && (s.back() == L'\0' || std::iswspace(s.back()))) s.pop_back();
    size_t pos = 0;
    while (pos < s.size() && std::iswspace(s[pos])) ++pos;
    if (pos > 0) s.erase(0, pos);
    return s;
}

std::wstring AsciiToWideTrim(const char* s) {
    if (!s || !*s) return L"";
    std::wstring out;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s); *p; ++p) {
        if (*p >= 0x20 && *p < 0x7F) out.push_back(static_cast<wchar_t>(*p));
    }
    return TrimWide(std::move(out));
}

bool StartsWithNoCase(const std::wstring& s, const std::wstring& prefix) {
    if (prefix.empty() || s.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (std::towlower(s[i]) != std::towlower(prefix[i])) return false;
    }
    return true;
}

} // namespace

UfsMonitor::UfsMonitor() = default;

UfsMonitor::~UfsMonitor() {
    if (hDev_ != INVALID_HANDLE_VALUE) {
        CloseHandle(hDev_);
        hDev_ = INVALID_HANDLE_VALUE;
    }
}

std::wstring UfsMonitor::FormatWearRange(int estCode) {
    if (estCode >= 1 && estCode <= 10) {
        const int lo = (estCode - 1) * 10;
        const int hi = estCode * 10;
        return std::to_wstring(lo) + L"\u2013" + std::to_wstring(hi) + L"%";
    }
    if (estCode == 0x0B) return L">100%";
    return L"--";
}

std::wstring UfsMonitor::FormatSpecVersion(uint16_t spec) {
    const int major = (spec >> 8) & 0xFF;
    const int minor = (spec >> 4) & 0x0F;
    if (major < 1 || major > 9) return L"UFS";
    return L"UFS " + std::to_wstring(major) + L"." + std::to_wstring(minor);
}

std::wstring UfsMonitor::FormatMfgDateBcd(uint16_t bcd) {
    const int mHi = (bcd >> 12) & 0xF;
    const int mLo = (bcd >> 8)  & 0xF;
    const int yHi = (bcd >> 4)  & 0xF;
    const int yLo =  bcd        & 0xF;
    if (mHi > 9 || mLo > 9 || yHi > 9 || yLo > 9) return L"";
    const int month = mHi * 10 + mLo;
    const int year  = 2000 + yHi * 10 + yLo;
    if (month < 1 || month > 12 || year < 2015 || year > 2099) return L"";
    wchar_t buf[16]{};
    swprintf_s(buf, L"%04d-%02d", year, month);
    return buf;
}

int UfsMonitor::ExtractDmeByte(uint32_t raw) {
    if (raw > 0xFFu && (raw & 0x00FFFFFFu) == 0u) {
        return static_cast<int>((raw >> 24) & 0xFFu);
    }
    return static_cast<int>(raw & 0xFFu);
}

bool UfsMonitor::QueryUfs(DWORD dataType, DWORD reqVal, DWORD subVal,
                          uint8_t* outBuf, size_t outCap, size_t& outLen, DWORD& fixedRet) const {
    outLen   = 0;
    fixedRet = 0;
    if (hDev_ == INVALID_HANDLE_VALUE) return false;

    constexpr DWORD kDataLen = 256;
    const DWORD bufSize = static_cast<DWORD>(offsetof(STORAGE_PROPERTY_QUERY, AdditionalParameters))
                        + static_cast<DWORD>(sizeof(STORAGE_PROTOCOL_SPECIFIC_DATA))
                        + kDataLen;
    std::vector<uint8_t> buf(bufSize, 0);

    auto* q = reinterpret_cast<STORAGE_PROPERTY_QUERY*>(buf.data());
    q->PropertyId = StorageDeviceProtocolSpecificProperty;
    q->QueryType  = PropertyStandardQuery;

    auto* p = reinterpret_cast<STORAGE_PROTOCOL_SPECIFIC_DATA*>(q->AdditionalParameters);
    p->ProtocolType                = ProtocolTypeUfs;
    p->DataType                    = dataType;
    p->ProtocolDataRequestValue    = reqVal;
    p->ProtocolDataRequestSubValue = subVal;
    p->ProtocolDataOffset          = sizeof(STORAGE_PROTOCOL_SPECIFIC_DATA);
    p->ProtocolDataLength          = kDataLen;

    DWORD br = 0;
    if (!DeviceIoControl(hDev_, IOCTL_STORAGE_QUERY_PROPERTY,
                         buf.data(), bufSize, buf.data(), bufSize, &br, nullptr)) {
        return false;
    }
    if (br < sizeof(STORAGE_PROTOCOL_DATA_DESCRIPTOR)) return false;

    const auto* desc = reinterpret_cast<const STORAGE_PROTOCOL_DATA_DESCRIPTOR*>(buf.data());
    const auto& rd   = desc->ProtocolSpecificData;
    fixedRet = rd.FixedProtocolReturnData;

    if (outBuf && outCap > 0 && rd.ProtocolDataOffset > 0 && rd.ProtocolDataLength > 0) {
        const auto* base = reinterpret_cast<const uint8_t*>(&rd);
        const size_t baseOff = static_cast<size_t>(base - buf.data());
        if (baseOff + rd.ProtocolDataOffset < br) {
            const size_t avail = static_cast<size_t>(br) - baseOff - rd.ProtocolDataOffset;
            const size_t take  = std::min<size_t>({ avail, static_cast<size_t>(rd.ProtocolDataLength), outCap });
            std::memcpy(outBuf, base + rd.ProtocolDataOffset, take);
            outLen = take;
        }
    }
    return true;
}

bool UfsMonitor::QueryAttribute(DWORD idn, uint32_t& outVal) const {
    uint8_t raw[16]{};
    size_t len = 0;
    DWORD fixed = 0;
    if (!QueryUfs(UfsDataTypeQueryAttribute, idn, 0, raw, sizeof(raw), len, fixed)) return false;
    if (fixed != 0) {
        outVal = fixed;
    } else if (len >= 4) {
        outVal = Be32(raw);
    } else if (len > 0) {
        outVal = raw[0];
    } else {
        outVal = 0;
    }
    return true;
}

bool UfsMonitor::QueryDmeAttribute(DWORD idn, uint32_t& outVal) const {
    uint8_t raw[16]{};
    size_t len = 0;
    DWORD fixed = 0;
    if (!QueryUfs(UfsDataTypeQueryDmeAttribute, idn, 0, raw, sizeof(raw), len, fixed)) return false;
    if (fixed != 0) {
        outVal = fixed;
    } else if (len >= 4) {
        outVal = Be32(raw);
    } else {
        outVal = 0;
    }
    return true;
}

std::wstring UfsMonitor::ReadStringDescriptor(DWORD index) const {
    uint8_t raw[256]{};
    size_t len = 0;
    DWORD fixed = 0;
    if (!QueryUfs(UfsDataTypeQueryDescriptor, kDescString, index, raw, sizeof(raw), len, fixed) || len < 4) {
        return L"";
    }
    std::wstring out;
    for (size_t i = 2; i + 1 < len; i += 2) {
        wchar_t ch = static_cast<wchar_t>((static_cast<uint16_t>(raw[i]) << 8) | raw[i + 1]);
        if (ch == L'\0') break;
        if (ch >= 0x20 && ch < 0x7F) out.push_back(ch);
    }
    return TrimWide(std::move(out));
}

void UfsMonitor::ReadStaticDescriptors() {
    uint8_t raw[256]{};
    size_t len = 0;
    DWORD fixed = 0;

    // 1. Device Descriptor (0x00)
    if (QueryUfs(UfsDataTypeQueryDescriptor, kDescDevice, 0, raw, sizeof(raw), len, fixed) && len >= 0x2B) {
        snap_.specVer = FormatSpecVersion(Be16(&raw[0x10]));
        snap_.mfgDate = FormatMfgDateBcd(Be16(&raw[0x12]));

        const DWORD iMfg  = raw[0x14];
        const DWORD iProd = raw[0x15];
        const DWORD iRev  = raw[0x2A];

        std::wstring mfg  = ReadStringDescriptor(iMfg);
        std::wstring prod = ReadStringDescriptor(iProd);
        std::wstring rev  = ReadStringDescriptor(iRev);

        if (!prod.empty()) {
            if (!mfg.empty() && !StartsWithNoCase(prod, mfg)) {
                snap_.model = mfg + L" " + prod;
            } else {
                snap_.model = prod;
            }
        }
        if (!rev.empty()) snap_.firmware = rev;
    }

    // 2. Geometry Descriptor (0x07)
    if (QueryUfs(UfsDataTypeQueryDescriptor, kDescGeometry, 0, raw, sizeof(raw), len, fixed) && len >= 0x12) {
        const uint64_t raw512 = Be64(&raw[0x04]);
        const uint32_t seg512 = Be32(&raw[0x0D]);
        const uint8_t  auSegs = raw[0x11];
        if (raw512 > 0) {
            const double gib = (static_cast<double>(raw512) * 512.0) / (1024.0 * 1024.0 * 1024.0);
            snap_.capGb = static_cast<int>(std::llround(gib));
        }
        if (seg512 > 0 && auSegs > 0) {
            allocUnitBytes_ = static_cast<uint64_t>(seg512) * 512ULL * static_cast<uint64_t>(auSegs);
        }
    }

    // 3. UniPro M-PHY Link Gear & Lanes (DME Attributes)
    uint32_t dmeVal = 0;
    if (QueryDmeAttribute(kDmeTxGear, dmeVal) || QueryDmeAttribute(kDmeRxGear, dmeVal)) {
        const int g = ExtractDmeByte(dmeVal);
        if (g >= 1 && g <= 6) snap_.linkGear = g;
    }
    if (QueryDmeAttribute(kDmeActiveTxLanes, dmeVal)) {
        const int l = ExtractDmeByte(dmeVal);
        if (l >= 1 && l <= 4) snap_.linkLanes = l;
    }

    // 4. High Temperature Boundary (0x19)
    uint32_t attrVal = 0;
    if (QueryAttribute(kAttrHighTemp, attrVal) && attrVal > 80u && attrVal < 250u) {
        snap_.highTempC = static_cast<int>(attrVal) - 80;
    }
}

void UfsMonitor::ReadHealthDescriptor() {
    uint8_t raw[64]{};
    size_t len = 0;
    DWORD fixed = 0;
    if (QueryUfs(UfsDataTypeQueryDescriptor, kDescHealth, 0, raw, sizeof(raw), len, fixed) && len >= 5) {
        snap_.preEol   = static_cast<int>(raw[2]);
        snap_.lifeEstA = static_cast<int>(raw[3]);
        snap_.lifeEstB = static_cast<int>(raw[4]);
        const int worst = std::max(snap_.lifeEstA, snap_.lifeEstB);
        snap_.wearText = FormatWearRange(worst);
    }

    uint32_t wbLife = 0;
    if (QueryAttribute(kAttrWbLifeEst, wbLife)) {
        snap_.wbWearText = FormatWearRange(static_cast<int>(wbLife & 0xFFu));
    }

    lastHealthMs_ = GetTickCount64();
}

void UfsMonitor::ReadDynamicAttributes() {
    uint32_t v = 0;
    if (QueryAttribute(kAttrThrottling, v)) {
        snap_.throttled = ((v & 0xFFu) != 0u);
    }
    if (QueryAttribute(kAttrWbAvail, v)) {
        const int step = static_cast<int>(v & 0xFFu);
        snap_.wbAvailPct = std::clamp(step * 10, 0, 100);
    }
    if (QueryAttribute(kAttrWbCurSize, v) && v > 0 && allocUnitBytes_ > 0) {
        const double gib = (static_cast<double>(v) * static_cast<double>(allocUnitBytes_))
                         / (1024.0 * 1024.0 * 1024.0);
        snap_.wbSizeGb = static_cast<int>(std::llround(gib));
    }
}

bool UfsMonitor::Initialize() {
    if (hDev_ != INVALID_HANDLE_VALUE) return snap_.present;

    for (int idx = 0; idx < 8; ++idx) {
        std::wstring path = L"\\\\.\\PhysicalDrive" + std::to_wstring(idx);
        HANDLE h = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;

        STORAGE_PROPERTY_QUERY q{};
        q.PropertyId = StorageDeviceProperty;
        q.QueryType  = PropertyStandardQuery;
        std::vector<uint8_t> out(1024, 0);
        DWORD br = 0;
        bool isUfs = false;
        std::wstring fallbackModel;
        std::wstring fallbackFw;

        if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof(q),
                            out.data(), static_cast<DWORD>(out.size()), &br, nullptr) &&
            br >= sizeof(STORAGE_DEVICE_DESCRIPTOR)) {
            const auto* d = reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(out.data());
            if (static_cast<int>(d->BusType) == kBusTypeUfsValue) {
                isUfs = true;
                std::wstring ven  = (d->VendorIdOffset && d->VendorIdOffset < br)
                                  ? AsciiToWideTrim(reinterpret_cast<const char*>(out.data() + d->VendorIdOffset)) : L"";
                std::wstring prod = (d->ProductIdOffset && d->ProductIdOffset < br)
                                  ? AsciiToWideTrim(reinterpret_cast<const char*>(out.data() + d->ProductIdOffset)) : L"";
                fallbackFw        = (d->ProductRevisionOffset && d->ProductRevisionOffset < br)
                                  ? AsciiToWideTrim(reinterpret_cast<const char*>(out.data() + d->ProductRevisionOffset)) : L"";
                if (!prod.empty()) {
                    fallbackModel = (!ven.empty() && !StartsWithNoCase(prod, ven)) ? (ven + L" " + prod) : prod;
                }
            }
        }

        if (isUfs) {
            hDev_           = h;
            snap_.present   = true;
            snap_.diskIndex = idx;
            snap_.model     = std::move(fallbackModel);
            snap_.firmware  = std::move(fallbackFw);
            snap_.specVer   = L"UFS";
            ReadStaticDescriptors();
            ReadHealthDescriptor();
            ReadDynamicAttributes();
            return true;
        }
        CloseHandle(h);
    }

    snap_.present = false;
    return false;
}

void UfsMonitor::Sample(bool forceHealthSync) {
    if (!snap_.present || hDev_ == INVALID_HANDLE_VALUE) return;
    ReadDynamicAttributes();
    const ULONGLONG now = GetTickCount64();
    if (forceHealthSync || lastHealthMs_ == 0 || (now - lastHealthMs_) >= 60000ULL) {
        ReadHealthDescriptor();
    }
}

bool UfsMonitor::Probe(std::wstring& outReport) {
    UfsMonitor mon;
    if (!mon.Initialize()) {
        outReport = L"No UFS drive detected";
        return false;
    }
    const auto& s = mon.Snapshot();
    std::wostringstream ss;
    ss.imbue(std::locale::classic());
    ss << L"Disk" << s.diskIndex << L" " << s.model
       << L" (" << s.specVer << L", FW " << s.firmware
       << L", Mfg " << (s.mfgDate.empty() ? L"N/A" : s.mfgDate)
       << L", " << s.capGb << L" GiB), "
       << L"PreEOL=" << s.preEol << L" Wear=" << s.wearText
       << L", WB=" << s.wbAvailPct << L"% (" << s.wbSizeGb << L" GiB, wear " << s.wbWearText << L"), "
       << L"Link=Gear" << s.linkGear << L"x" << s.linkLanes
       << L", Throttled=" << (s.throttled ? 1 : 0) << L" (max " << s.highTempC << L"C)";
    outReport = ss.str();
    return s.present && s.preEol > 0;
}

} // namespace turbox
