![EchoTurboX](assets/icons/echoturbox-brand.png)

**A lightweight, driver-free, 100% reversible native desktop control suite for HONOR MagicBook Art 14 Snapdragon (Windows 11 ARM64)**

**English** · [简体中文](README_zh-CN.md)

![Platform](https://img.shields.io/badge/Platform-Windows%2011%20ARM64-0078D4?style=flat-square)
![Device](https://img.shields.io/badge/Device-HONOR%20MagicBook%20Art%2014%20Snapdragon-141923?style=flat-square)
![Stack](https://img.shields.io/badge/Stack-C%2B%2B20%20%2B%20Direct2D%20%2B%20WebView2-5B687A?style=flat-square)
![License](https://img.shields.io/badge/License-MIT-2E7D32?style=flat-square)

![EchoTurboX Overview (Starry Gray · Native Mica)](docs/images/en/01-overview.png)

---

## Core Philosophy

EchoTurboX is an independent, lightweight desktop utility purpose-built for the **HONOR MagicBook Art 14 Snapdragon (`MRO-XXX` · Snapdragon X Elite `X1E-80-100`)**, unifying power scheduling, thermal/power/dual-fan/battery/UFS 4.0 telemetry, haptic touchpad controls, DWM fullscreen warm eye-care, OLED quick screen blanking, magnetic camera edge-lighting overlays, and HONOR physical function-key remapping.

- **Minimal Native ARM64 Footprint**: Single native binary `EchoTurboX.exe` (`~695 KB`, MSVC C++20 `/O2 /MT`) paired with an external `ui/` folder — zero kernel drivers, zero background services, zero scheduled tasks, and fully compatible with enterprise HVCI / WDAC.
- **100% Reversible Safety Baseline**: Pausing the scheduler, exiting the app (`WM_DESTROY`), or shutting down Windows (`WM_ENDSESSION`) restores every modified process EcoQoS, CPU Set, Windows Power Overlay, and auto-60 Hz refresh state (exit and shutdown also write back the identity `Magnification` color matrix and uninitialize cleanly with zero residue). Startup detection is **strictly read-only** against `shell:startup\EchoTurboX.lnk` and never writes to `HKCU\...\Run`.
- **Standard-User Resident with On-Demand One-Time Grant**: Runs 100% non-elevated for daily use. Only when enabling dual-fan RPM and EC battery charge limits does it invoke the official Win32 `SetNamedSecurityInfoW(..., SE_WMIGUID_OBJECT)` API once to grant your current user account access to `OemWMIMethod`, which can be completely revoked with one click at any time.
- **Native Bilingual UI & Art 14 Aesthetics**: Live **English / 简体中文** switching, all 4 official Art 14 chassis skins (**Starry Gray / Sunrise White / Emerald Green / Mocha Brown**), and 2 selectable interface styles (**Native Mica / Sculpted Glaze**).

---

## Screenshots

| Power & Tuning · Sunrise White | Battery & Storage · Emerald Green |
| :---: | :---: |
| ![Power & Tuning](docs/images/en/02-power-scheduler.png) | ![Battery & Storage](docs/images/en/03-battery-storage.png) |
| **Haptic Touchpad · Mocha Brown** | **Display & Eye Care · Starry Gray** |
| ![Haptic Touchpad](docs/images/en/04-touchpad.png) | ![Display & Eye Care](docs/images/en/05-display-eyecare.png) |
| **Camera & Keys · Sunrise White** | **Appearance · Mocha Brown** |
| ![Camera & Keys](docs/images/en/06-camera-keys.png) | ![Appearance](docs/images/en/07-appearance-system.png) |

### Hardware Overlays & Dual-Style Craft Details

![Magnetic Camera 5-State Overlays, Same-Skin Dual-Style Comparison, System Tray & Quick Flyout, Chassis Skins & Edge Gesture HUDs](docs/images/en/08-details-showcase.png)

---

## Key Capabilities

### 1. Snapdragon 3-Cluster Smart Scheduler & Display Guard (`src/power/`)
- **Independent AC / DC 6-State Profiles**: Separate **Quiet / Balanced / Turbo** profiles for plugged-in and battery operation, automatically synced with Windows Power Overlay.
- **Precision Background Governance**: Applies EcoQoS, suppresses 1 ms high-frequency timer requests, and packs background workloads onto the efficiency cluster (`C0–C3`) in non-Turbo profiles, with millisecond foreground restoration and automatic exemption for active WASAPI audio sessions.
- **Internal OLED Refresh & HDR Guard**: Automatically switches the internal 3.1K 120 Hz panel (`INTERNAL`) to 60 Hz on battery (yielding to fullscreen/presentation apps), and **supports independent internal `60 / 120 Hz` switching in Extended multi-monitor mode** (safely blocking only Clone mode or an inactive internal panel); also provides one-click `SDR ↔ HDR` toggling via native Windows 11 `DisplayConfig`.

### 2. Low-Overhead Telemetry, Dual Fans & EC Battery Guard (`src/telemetry/`)
- **Single Consolidated PDH Query (2 s cadence / 60 s trend)**: Package and per-cluster temperatures with min/max tracking, CPU / GPU / system power (with native battery IOCTL discharge fallback on DC), 12-core real-time loads, 3-cluster frequencies, and system timer resolution.
- **Zero-UAC Battery Health**: Reads battery health percentage, full/design capacity, cycle count, cell vendor, and real Li-ion cell temperature (`TZ37`).
- **Non-Elevated Dual Fans & EC Charge Limits**: Once authorized via the one-time WMI ACL, reads left/right fan RPM plus cell and USB-PD adapter voltages as a standard user, and controls all 4 EC charge presets (**Home 40–70%** / **Office 70–90%** / **Travel 95–100%** / **Off 0–100%**) along with **Full Charge Once** to 100%.

### 3. Zero-UAC Native UFS 4.0 Storage Monitor (`src/telemetry/ufs_monitor.*`)
- Queries JEDEC device, geometry, and health descriptors without admin elevation via native `IOCTL_STORAGE_QUERY_PROPERTY (ProtocolTypeUfs)`:
  - **Flash Health**: `PreEOL` status, SLC/TLC wear range, capacity, firmware revision, and manufacturing date;
  - **SLC Cache (WriteBooster)**: Live available percentage, allocated size, and buffer wear estimate;
  - **Link & Live I/O**: MIPI UniPro link rate (e.g., `UFS 4.0 Gear 5×2`), near-board reference temperature (`TZ35`), live read speed, live write speed, and average I/O latency.

### 4. Art 14 Haptic Touchpad & Gesture Suite (`src/touch/`)
- **Global `Col05` Firmware Control**: Communicates directly with the HONOR vendor HID collection (`VID 0x35CC / PID 0x0104 Col05`) to adjust global press sensitivity (**Standard / Sensitive**) and full-pad haptic intensity (**Light / Medium / Firm**), automatically re-applied after sleep/wake.
- **Left / Right Edge Slide Gestures**: Smooth left-edge brightness (`\\.\LCD` low-latency closed loop) and right-edge volume (Core Audio) control paired with native Direct2D vertical edge HUDs and `WH_MOUSE_LL` cursor drift prevention.
- **Top-Corner Physical Press Actions**: Optional top-left physical press to minimize and top-right physical press to close the active window (strictly physical click, click-swallowing, protected shell whitelist + Z-order fallback), with a non-destructive master gesture toggle.

### 5. Display & Eye Care (`src/display/` & `src/native_ui/screen_blanker.*`)
- **Fullscreen DWM Warm Eye Care**: Uses native Win32 `Magnification.dll` compositor 5×5 diagonal color matrices (driver-free, keeping pure black at `RGB(0,0,0)` with zero raised blacks), filling the gap where Windows Night Light fails on external monitors connected to first-gen Snapdragon X laptops. Features a perceptually uniform `1%–100%` (step `1%`) **Mired curve (`6500K → 4000K`, default `30% · 5470K`)**, an orthogonal **Color Tint slider (`-20 .. +20`, green–magenta Duv micro-tint with one-click / double-click reset to Standard)**, an inline hover **Known Behavior** info popover beside the heading, a read-only Windows Night Light overlap hint, automatic re-apply on display hot-plug and resume, independence from CPU scheduler pause, and guaranteed identity restoration on exit or shutdown.
- **Pure-Black OLED Quick Screen Blank**: Full virtual-screen `RGB(0,0,0)` topmost overlay that blanks OLED pixels without locking Windows or interrupting background tasks — ignores mouse movement/scroll, wakes on any keypress or click, and supports a customizable global hotkey (default `Ctrl + Alt + L`; clearing unregisters the hotkey while keeping Quick Blank permanently accessible across Overview, Flyout, and Tray Menu).

### 6. Magnetic Camera Overlays & HONOR Function Keys (`src/camera/` & `src/native_ui/camera_overlay.*`)
- **5-State Magnetic Camera Overlays**: Driver-free `ROOT\WMI · OemWMIEvent` (`0x2E0–0x2E3`) subscription combined with `cfgmgr32` USB `VID_3277` `_PLD` orientation detection drives 60 fps Direct2D edge-aurora overlays covering **Ejected / Camera Ready to Dock / Front / Rear / Detached / Stored** at 0% idle CPU.
- **HONOR Physical Function-Key Reclamation**: Captures `Fn+F10` (`0x028A`), `Fn+F11` (`0x028B`), and `Fn+F12` (`0x028E`); `Fn+F10 / F11` independently map to **Toggle EchoTurboX**, **Blank Screen**, **Toggle HDR**, **Toggle Warm Eye Care**, **Task Manager**, or **Disabled**, while `Fn+F12` maps to **Print Screen**, **Snipping Tool**, or **Disabled**.

### 7. System Tray & Pre-Warmed Quick Flyout (`src/native_ui/tray_icon.*` & `src/ui/`)
- **Dual Tray Icon Modes**: Switch freely between **Live Temp** (crisp `Bahnschrift` integer digits, native Direct2D HSV color wheel, and `65°C / 80°C` high-temp highlights) and **App Icon** (auto-trimmed full-bleed high-DPI logo filling the 16 DIP tray slot).
- **Zero-White-Flash Hover Flyout**: Opens after a continuous 700 ms tray hover with a **compact top performance-mode dropdown** + Open button, live thermal/power/3-cluster telemetry, and 3 equal-width skin-harmonized quick action buttons (**HDR / Warm Care / Blank**); turning on **Warm Eye Care** smoothly expands the flyout upward to reveal two full-width embedded sliders (**Warmth Strength + Color Tint** with click/double-click reset) and collapses right back when turned off. Single left-click opens the main window and right-click opens the full context menu including a checked **Warm Eye Care** toggle.

---

## Hardware Compatibility

| Platform | Status | Notes |
|---|---|---|
| **HONOR MagicBook Art 14 Snapdragon (`MRO-XXX`)** | **Fully verified on device** | Windows 11 ARM64 — all 7 pages and every hardware protocol tested live |
| **HONOR MagicBook Art 14 Intel (`MRA / MRB-XXX`)** | No x64 build yet | Shares identical `Col05` touchpad, magnetic camera, WMI `Fn+F10/11/12`, and `OemWMIMethod` chassis protocols, while CPU thermal/power counters and hybrid-core scheduling differ — contributions from Intel owners are welcome |

---

## Quick Start

### Option 1: Prebuilt Portable Release

1. Download the latest ARM64 archive from [Releases](https://github.com/echoextension/EchoTurboX/releases) and extract it to any folder;
2. Keep `EchoTurboX.exe` and the sibling `ui/` folder together, then launch `EchoTurboX.exe` (settings are stored in `HKCU\Software\EchoTurboX`).

> **Security Note**: As an independent open-source project, prebuilt binaries are not signed with a commercial code-signing certificate and may trigger Windows SmartScreen on first launch. For full transparency, building locally from source with `build.bat` is recommended.

### Option 2: Build from Source (ARM64)

**Prerequisites**:
- Windows 11 (ARM64 machine recommended)
- Visual Studio 2022 Build Tools with **MSVC v143 ARM64 C++ Build Tools** and **Windows 11 SDK**
- Python 3 (only required if you edit the master prototype and regenerate `ui/`)

**Single-Command Build**:

```bat
build.bat
```

`build.bat` automatically locates the Visual Studio ARM64 toolchain via `vswhere.exe`, downloads the official `Microsoft.Web.WebView2 1.0.2903.40` ARM64 SDK into `build\webview2_sdk\` on first run, and compiles `EchoTurboX.exe` with `/std:c++20 /O2 /MT /W4` at zero warnings.

### Launch at Startup (Zero Registry Writes)

EchoTurboX never writes startup entries to the registry. To start minimized with Windows:
1. Open **Appearance → Launch at startup** and click **Open Startup Folder** (`shell:startup`);
2. Create a shortcut pointing to `EchoTurboX.exe` with `--minimized` appended to the target;
3. The app detects the shortcut and respects Task Manager's `StartupApproved` disabled state in read-only mode.

### Command-Line Arguments

| Argument | Description |
|---|---|
| `EchoTurboX.exe` | Launch and show the main window (or wake the existing single instance) |
| `EchoTurboX.exe --minimized` | Start silently in the system tray (recommended for `shell:startup` shortcuts) |
| `EchoTurboX.exe --probe` | Run a read-only hardware and environment diagnostic probe to `%TEMP%\EchoTurboX_probe.txt` |
| `EchoTurboX.exe --grant-wmi-acl <SID>` | One-time elevated helper granting `OemWMIMethod` non-elevated ACL for the given user SID (invoked by the in-app Authorize button) |
| `EchoTurboX.exe --revoke-wmi-acl` | One-time elevated helper revoking the ACL and cleaning up the security entry (invoked by the in-app Revoke button) |

### Optional: Local Custom Top-Left Stickers

To respect third-party trademarks, the public repository displays the original EchoTurboX logo on the top-left hardware plaque and ships no third-party brand stickers. If you wish to use personal local stickers, place PNG files in a sibling `ui/badges/` folder next to `EchoTurboX.exe` (`snapdragon.png`, `core-ultra-5.png`, `core-ultra-7.png`), restart, and click the plaque badge to cycle through them.

---

## Project Structure & Single-Source UI Pipeline

```text
EchoTurboX/
├─ build.bat                            # Portable MSVC 2022 ARM64 single-command build script
├─ resource.rc / app.ico / app.manifest # Win32 version info, app icon, and PerMonitorV2 ARM64 manifest
├─ LICENSE                              # MIT License
├─ THIRD_PARTY_NOTICES.md               # Full notices for embedded icons, font subsets, and build SDK
├─ assets/icons/                        # Original EchoTurboX SVG and multi-resolution app icons
├─ docs/
│  ├─ images/{en,zh-CN}/                # Mirrored bilingual English & Simplified Chinese screenshots
│  └─ prototype/turbox-ui-baseline.html # Offline high-fidelity interactive prototype (single UI source of truth)
├─ scripts/
│  └─ generate_ui.py                    # Slices the master prototype into ui/main.html & ui/flyout.html
├─ ui/
│  ├─ main.html                         # External production main window UI (generated by generate_ui.py)
│  └─ flyout.html                       # External production tray flyout UI (generated by generate_ui.py)
└─ src/
   ├─ main.cpp                          # Single-instance host, tray UX, hotkey/gesture routing & JSON bridge
   ├─ core/                             # settings.h (registry persistence) / skin_palette.h (4-skin dual-style palette)
   ├─ display/                          # warm_filter.* (Magnification fullscreen Mired warm eye-care & read-only Night Light check)
   ├─ power/                            # scheduler.* / power_overlay.* / display_refresh.*
   ├─ telemetry/                        # telemetry.* / honor_wmi.* / ufs_monitor.*
   ├─ touch/                            # haptic_col05.* / touchpad.* / controllers.*
   ├─ camera/                           # camera_monitor.* (WMI + USB _PLD camera & Fn-key listener)
   ├─ native_ui/                        # tray_icon.* / color_wheel.* / edge_hud.* / power_toast.* / camera_overlay.* / screen_blanker.*
   └─ ui/                               # webview_host.* (external ui/ virtual-host & pre-warming manager)
```

> **Single-Source UI Pipeline**: Both `ui/main.html` and `ui/flyout.html` are automatically generated by `scripts/generate_ui.py` from `docs/prototype/turbox-ui-baseline.html` and loaded from the sibling `ui/` directory over a WebView2 virtual host (`https://echoturbox.local/`). Pure UI refinements only require editing the master prototype and running `python scripts/generate_ui.py` — **no `EchoTurboX.exe` recompile needed**.

---

## License, Third-Party Notices & Disclaimer

- **License**: Released under the [MIT License](LICENSE).
- **Third-Party Assets**: Full copyright and license texts for embedded open-source assets (Microsoft Fluent UI System Icons · MIT, Lucide Icons · ISC, Outfit font subsets · SIL OFL 1.1) and the build-time dependency (Microsoft WebView2 SDK) are documented in [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).
- **Community Acknowledgements**: Thanks to the global HONOR MagicBook Art 14 open-source community across both Windows and Linux for exploring and sharing chassis hardware protocols.
- **Trademark & Project Disclaimer**: EchoTurboX is an independent community open-source project and is not affiliated with, endorsed by, or sponsored by HONOR, Qualcomm, Intel, Microsoft, Micron, or any hardware/software vendor. Product and processor names are referenced solely to identify hardware compatibility. The software is provided "AS IS" — please review the source code and evaluate suitability before use.

