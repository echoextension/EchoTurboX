// SPDX-License-Identifier: MIT
// Copyright (c) 2026 echoextension
#pragma once
#include <windows.h>
#include <cstdint>
#include "settings.h"

namespace turbox {

// Unified 0xRRGGBB hardware material tokens synced 1:1 with docs/prototype/turbox-ui-baseline.html
struct SkinPalette {
    uint32_t mainBorder;
    uint32_t flyoutBorder;
    uint32_t mainBg;
    uint32_t flyoutBg;
    uint32_t hudBg;
    uint32_t hudBorder;
    uint32_t hudText;
    uint32_t hudTrack;
    uint32_t hudIcon;
    uint32_t hudFillHi;
    uint32_t hudFillLo;
    uint32_t toastBg;
    uint32_t toastBorder;
    uint32_t toastText;
    uint32_t toastIcon;
    // Native ColorWheelDialog material tokens
    uint32_t wheelBg;
    uint32_t wheelBorder;
    uint32_t wheelText;
    uint32_t wheelMuted;
    uint32_t wheelAccent;
    uint32_t wheelAccTxt;
    uint32_t wheelBtnBg;
    uint32_t wheelBtnHov;
};

inline COLORREF RgbToColorRef(uint32_t rgb) {
    return RGB((rgb >> 16) & 0xFFu, (rgb >> 8) & 0xFFu, rgb & 0xFFu);
}

inline SkinPalette SkinPaletteFor(SkinId skin, bool dark, UiStyle style = UiStyle::Mica) {
    const bool isMica = (style == UiStyle::Mica);
    switch (skin) {
    case SkinId::Sunrise:
        if (!dark) {
            return {
                isMica ? 0xC3CDE0u : 0xC2CCE0u, 0xD0DCEFu,
                isMica ? 0xEFF3FAu : 0xDFE3EEu, isMica ? 0xEFF3FAu : 0xF5F8FDu,
                0xF5F8FDu, 0xD0DCEFu, 0x141923u, 0xDDE4F0u, 0x4B78B8u, 0x7CAEF2u, 0x2A4778u,
                0xF5F8FDu, 0xD0DCEFu, 0x141923u, 0x4B78B8u,
                0xF4F7FCu, 0xCCD8ECu, 0x141923u, 0x62738Eu, isMica ? 0x3A7BD5u : 0x244B85u, 0xFFFFFFu, 0xE7EEF8u, 0xDBE5F4u
            };
        }
        return {
            isMica ? 0x26314Au : 0x263248u, 0x2E3B56u,
            isMica ? 0x121826u : 0x131825u, isMica ? 0x121826u : 0x161D2Du,
            0x171E2Eu, 0x2E3B56u, 0xF4F7FBu, 0x29354Du, 0x9AC2F8u, 0x95C0FAu, 0x466AA8u,
            0x171E2Eu, 0x2E3B56u, 0xF4F7FBu, 0x9AC2F8u,
            0x151C2Bu, 0x2C3852u, 0xF4F7FBu, 0x8697B2u, isMica ? 0x6BA6F6u : 0x8BB9F8u, 0x101724u, 0x202A3Fu, 0x2B3752u
        };

    case SkinId::Olive:
        if (!dark) {
            return {
                isMica ? 0xC5D0C6u : 0x3C453Du, isMica ? 0xC5D0C6u : 0xC8CFC8u,
                isMica ? 0xE9EFE8u : 0x515A52u, isMica ? 0xE9EFE8u : 0xF7F9F6u,
                0xF6F8F5u, 0xC8CFC8u, 0x141923u, 0xDDE2DCu, 0x4F5D51u, 0x748275u, 0x343C35u,
                0xF6F8F5u, 0xC8CFC8u, 0x141923u, 0x4F5D51u,
                0xF2F6F1u, 0xC5D0C6u, 0x182119u, 0x5B6B5Du, isMica ? 0x3D6348u : 0x344637u, 0xFFFFFFu, 0xE4ECE3u, 0xD7E2D6u
            };
        }
        return {
            isMica ? 0x2D382Eu : 0x2A352Cu, 0x364137u,
            isMica ? 0x222A22u : 0x181D19u, isMica ? 0x222A22u : 0x1B211Cu,
            0x1E241Fu, 0x364137u, 0xF4F7FBu, 0x2E3830u, 0xBECDC0u, 0xBCCBBEu, 0x556457u,
            0x1E241Fu, 0x364137u, 0xF4F7FBu, 0xBECDC0u,
            0x202821u, 0x344036u, 0xF2F7F2u, 0x8FA091u, isMica ? 0x8CB893u : 0xB5C9B8u, 0x141B15u, 0x2A342Bu, 0x354236u
        };

    case SkinId::Danxia:
        if (!dark) {
            return {
                isMica ? 0xCCB1A1u : 0xC6AA9Au, 0xDCC3B4u,
                isMica ? 0xE8D4C6u : 0xDCC4B5u, isMica ? 0xE8D4C6u : 0xFBF5F0u,
                0xFBF6F2u, 0xDCC3B4u, 0x141923u, 0xEADAD0u, 0x84503Cu, 0xC1866Cu, 0x482F26u,
                0xFBF6F2u, 0xDCC3B4u, 0x141923u, 0x84503Cu,
                0xF8F0EAu, 0xD8BEB0u, 0x231712u, 0x7A5C4Eu, isMica ? 0x9C5B42u : 0x6E3E2Du, 0xFFFFFFu, 0xEFE2D8u, 0xE5D4C8u
            };
        }
        return {
            isMica ? 0x392822u : 0x3B2B25u, 0x48332Bu,
            isMica ? 0x1B1310u : 0x181110u, isMica ? 0x1B1310u : 0x1D1513u,
            0x241916u, 0x48332Bu, 0xF4F7FBu, 0x3B2A24u, 0xE2B49Du, 0xE2B59Eu, 0x7D4F3Fu,
            0x241916u, 0x48332Bu, 0xF4F7FBu, 0xE2B49Du,
            0x201714u, 0x433029u, 0xFBF5F2u, 0xA88B7Eu, isMica ? 0xD9A288u : 0xE2B59Eu, 0x1B110Eu, 0x2E211Cu, 0x3B2B25u
        };

    case SkinId::Winter:
    default:
        if (!dark) {
            return {
                isMica ? 0xD6D0C5u : 0xD4CEC3u, 0xDFDCD4u,
                isMica ? 0xF2EEE7u : 0xF3F1ECu, isMica ? 0xF2EEE7u : 0xFAF8F5u,
                0xFAF9F6u, 0xDFDCD4u, 0x141923u, 0xE4E2DCu, 0x706960u, 0xB3ABA0u, 0x2B2926u,
                0xFAF9F6u, 0xDFDCD4u, 0x141923u, 0x706960u,
                0xF8F6F1u, 0xDDD7CCu, 0x141923u, 0x76726Au, isMica ? 0x32353Du : 0x171A22u, 0xFFFFFFu, 0xECE8E0u, 0xE2DDD3u
            };
        }
        return {
            isMica ? 0x29292Fu : 0x282B33u, 0x36363Du,
            isMica ? 0x121216u : 0x161618u, isMica ? 0x121216u : 0x1B1B1Fu,
            0x1E1E22u, 0x36363Du, 0xF4F7FBu, 0x303037u, 0xD4CDC2u, 0xDFD8CCu, 0x7C7870u,
            0x1E1E22u, 0x36363Du, 0xF4F7FBu, 0xD4CDC2u,
            0x17181Du, 0x30323Bu, 0xF4F7FBu, 0x8B909Cu, isMica ? 0xD4CDC0u : 0xD4A853u, 0x131418u, 0x23252Du, 0x2E303Au
        };
    }
}

} // namespace turbox
