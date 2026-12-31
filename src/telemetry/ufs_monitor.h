// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#pragma once
#include <windows.h>
#include <cstdint>
#include <string>

namespace turbox {

struct UfsSnapshot {
    bool         present      = false;
    int          diskIndex    = -1;

    std::wstring model;        // e.g. "MICRON MT001TAYAX8U40"
    std::wstring firmware;     // e.g. "0106"
    std::wstring mfgDate;      // e.g. "2024-03"
    std::wstring specVer;      // e.g. "UFS 4.0"
    int          capGb        = 0;  // GiB raw capacity, e.g. 953

    int          preEol       = 0;  // 1=Normal, 2=Warning, 3=Critical
    int          lifeEstA     = 0;  // 0x01..0x0B
    int          lifeEstB     = 0;  // 0x01..0x0B
    std::wstring wearText     = L"--";

    bool         throttled    = false;
    int          highTempC    = 85;

    int          wbAvailPct   = -1; // 0..100%
    int          wbSizeGb     = 0;  // GiB currently allocated
    std::wstring wbWearText   = L"--";

    int          linkGear     = 0;  // e.g. 5 (HS-Gear 5)
    int          linkLanes    = 0;  // e.g. 2
};

class UfsMonitor {
public:
    UfsMonitor();
    ~UfsMonitor();

    UfsMonitor(const UfsMonitor&) = delete;
    UfsMonitor& operator=(const UfsMonitor&) = delete;

    // Auto-discovers the first UFS physical drive (zero UAC: dwDesiredAccess = 0) and reads static descriptors.
    bool Initialize();

    // Polls lightweight dynamic attributes (2s cadence) and low-frequency health descriptor (60s cadence).
    void Sample(bool forceHealthSync = false);

    const UfsSnapshot& Snapshot() const { return snap_; }

    static bool Probe(std::wstring& outReport);

private:
    bool QueryUfs(DWORD dataType, DWORD reqVal, DWORD subVal,
                  uint8_t* outBuf, size_t outCap, size_t& outLen, DWORD& fixedRet) const;
    bool QueryAttribute(DWORD idn, uint32_t& outVal) const;
    bool QueryDmeAttribute(DWORD idn, uint32_t& outVal) const;
    std::wstring ReadStringDescriptor(DWORD index) const;
    void ReadStaticDescriptors();
    void ReadHealthDescriptor();
    void ReadDynamicAttributes();

    static std::wstring FormatWearRange(int estCode);
    static std::wstring FormatSpecVersion(uint16_t spec);
    static std::wstring FormatMfgDateBcd(uint16_t bcd);
    static int          ExtractDmeByte(uint32_t raw);

    HANDLE      hDev_            = INVALID_HANDLE_VALUE;
    uint64_t    allocUnitBytes_  = 4ULL * 1024ULL * 1024ULL;
    ULONGLONG   lastHealthMs_    = 0;
    UfsSnapshot snap_;
};

} // namespace turbox
