![EchoTurboX](assets/icons/echoturbox-brand.png)

**面向 HONOR MagicBook Art 14 骁龙版（Windows 11 ARM64）的轻量、零驱动、100% 可逆原生桌面控制套件**

[English](README.md) · **简体中文**

![Platform](https://img.shields.io/badge/Platform-Windows%2011%20ARM64-0078D4?style=flat-square)
![Device](https://img.shields.io/badge/Device-HONOR%20MagicBook%20Art%2014%20Snapdragon-141923?style=flat-square)
![Stack](https://img.shields.io/badge/Stack-C%2B%2B20%20%2B%20Direct2D%20%2B%20WebView2-5B687A?style=flat-square)
![License](https://img.shields.io/badge/License-MIT-2E7D32?style=flat-square)

![EchoTurboX 实时总览（冬日银辉 · 原生哑光）](docs/images/zh-CN/01-overview.png)

---

## 核心理念

EchoTurboX 是为 **HONOR MagicBook Art 14 骁龙版（`MRO-XXX` · Snapdragon X Elite `X1E-80-100`）** 打造的独立轻量化桌面套件，整合电源调度、温功耗/双风扇/电池/UFS 4.0 遥测、压感触控板、DWM 全桌面暖色护眼、OLED 一键息屏、灵动慧眼磁吸摄像头光效与荣耀物理功能键接管。

- **纯原生 ARM64 极简形态**：单一原生二进制 `EchoTurboX.exe`（`~695 KB`，MSVC C++20 `/O2 /MT`）+ 外置 `ui/` 目录；无内核驱动、无常驻后台服务、无计划任务，完全兼容企业级 HVCI / WDAC。
- **100% 可逆安全底线**：暂停调度、退出程序（`WM_DESTROY`）或系统关机（`WM_ENDSESSION`）时自动还原所有进程 EcoQoS、CPU Sets、Windows 电源覆盖层与自动 60 Hz 刷新率（退出或关机时同步将 `Magnification` 全桌面颜色矩阵写回单位矩阵并释放，零残留）；开机自启仅**只读检测** `shell:startup\EchoTurboX.lnk`，绝不写入 `HKCU\...\Run`。
- **常驻零提权，按需一次性授权**：日常 100% 以标准用户权限运行；仅在启用双风扇转速与 EC 电池充电保护时，通过 Win32 官方 `SetNamedSecurityInfoW(..., SE_WMIGUID_OBJECT)` 一次性授予当前用户 `OemWMIMethod` 访问权限，随时可在软件内一键彻底撤销。
- **原生双语与 Art 14 专属视觉**：内置 **简体中文 / English** 实时切换，完整适配 4 款 Art 14 官方机身配色皮肤（**冬日银辉 / 日出印象 / 夏日橄榄 / 云染丹霞**）与 2 套界面风格（**原生哑光 / 精工光雕**）。

---

## 界面一览

| 电源与调度 · 日出印象 | 电池与存储 · 夏日橄榄 |
| :---: | :---: |
| ![电源与调度](docs/images/zh-CN/02-power-scheduler.png) | ![电池与存储](docs/images/zh-CN/03-battery-storage.png) |
| **压感触控板 · 云染丹霞** | **屏幕与护眼 · 冬日银辉** |
| ![压感触控板](docs/images/zh-CN/04-touchpad.png) | ![屏幕与护眼](docs/images/zh-CN/05-display-eyecare.png) |
| **摄像头与按键 · 日出印象** | **外观与系统 · 云染丹霞** |
| ![摄像头与按键](docs/images/zh-CN/06-camera-keys.png) | ![外观与系统](docs/images/zh-CN/07-appearance-system.png) |

### 硬件浮层与双界面风格细节

![磁吸摄像头 5 态原生光效、同皮肤双界面风格对照、系统托盘与快捷面板、机身皮肤与边缘手势 HUD](docs/images/zh-CN/08-details-showcase.png)

---

## 核心功能模块

### 1. 骁龙三簇智能调度与屏幕守护（`src/power/`）
- **AC / DC 分治 6 态调度**：插电与电池独立配置 **静音节能 / 自动均衡 / 极致性能**，自动同步 Windows Power Overlay。
- **精细化后台治理**：在非性能档下为后台进程施加 EcoQoS、抑制 1 ms 高频时钟请求，并将后台任务收拢至能效簇（`C0–C3`）；窗口切回前台毫秒级恢复，活跃 WASAPI 音频会话自动豁免。
- **内置 OLED 刷新率与 HDR 守护**：针对内置 3.1K 120 Hz 面板（`INTERNAL`）支持电池自动切换 60 Hz（自动避让全屏与演示场景），并在**扩展多屏模式下支持对独立内屏手动/自动切换 `60 / 120 Hz`**（仅在复制屏或内屏未激活时安全拦截）；同时提供基于 Win11 `DisplayConfig` 的一键 `SDR ↔ HDR` 切换。

### 2. 低开销遥测、双风扇与 EC 电池保护（`src/telemetry/`）
- **合并单 PDH 采样（2 秒周期 / 60 秒趋势）**：封装与三簇温度及极值、CPU / GPU / 整机功耗（电池下结合原生 IOCTL 放电口径）、12 核实时负载与三簇频率、系统时钟分辨率。
- **零 UAC 电池体检**：读取电池健康度、满充/设计容量、循环次数、电芯厂商与真实电芯温度（`TZ37`）。
- **免提权双风扇与 EC 充电保护**：一次性 WMI ACL 授权后，在标准用户态下实时读取左右双风扇 RPM、电芯与 PD 适配器电压，支持 4 档 EC 充电限制（**居家 40–70%** / **办公 70–90%** / **差旅 95–100%** / **关闭 0–100%**）及「临时充满 100%」。

### 3. 零 UAC 原生 UFS 4.0 存储监测（`src/telemetry/ufs_monitor.*`）
- 通过 Windows 原生 `IOCTL_STORAGE_QUERY_PROPERTY (ProtocolTypeUfs)`（零管理员权限）读取 JEDEC 设备/几何/健康描述符：
  - **闪存健康**：`PreEOL` 状态、SLC/TLC 寿命磨损区间、容量、固件版本与出厂日期；
  - **SLC 缓存（WriteBooster）**：实时剩余可用率、分配容量与缓存磨损；
  - **链路与实时 I/O**：MIPI UniPro 链路速率（如 `UFS 4.0 Gear 5×2`）、近板参考温度（`TZ35`）、实时读取速度、实时写入速度与平均 I/O 延迟。

### 4. Art 14 压感触控板与手势增强（`src/touch/`）
- **全局 `Col05` 固件调控**：直连荣耀触控板专有集合（`VID 0x35CC / PID 0x0104 Col05`）设置全局压感灵敏度（标准/灵敏）与全板震动反馈强度（轻柔/标准/强劲），睡眠唤醒后自动重发恢复。
- **左右边缘滑条手势**：左边缘上下滑动通过 `\\.\LCD` 闭环低延迟调节亮度、右边缘上下滑动通过 Core Audio 调节音量，配合原生 Direct2D 垂直边缘 HUD 与 `WH_MOUSE_LL` 防光标漂移。
- **双顶角物理按压控制**：可选开启左上角物理按压最小化、右上角物理按压关闭当前窗口（严格仅响应物理按压、自动吞点击、系统壳窗口白名单 + Z-order 兜底），支持页头总开关一键停用/启用。

### 5. 屏幕与护眼（`src/display/` & `src/native_ui/screen_blanker.*`）
- **全桌面 DWM 暖色护眼**：基于 Win32 原生 `Magnification.dll` 合成层 5×5 对角颜色矩阵（零驱动、纯黑像素保持 `RGB(0,0,0)` 不发灰），补齐第一代骁龙 X 外接显示器时 Windows 夜间模式失效的短板；支持 `1%–100%` 步进 `1%` 的 **Mired 感知均匀曲线（`6500K → 4000K`，默认 `30% · 5470K`）**、正交绿–品红 **色调倾向单滑条微调（`-20 .. +20`，点击读数或双击一键归零）**、标题旁悬停 **已知说明浮层**、纯只读检测系统夜间模式叠加冲突轻提示、显示器热插拔与睡眠唤醒自动补刷；独立于 CPU 调度，暂停调度不会关闭护眼，退出或关机时 100% 写回单位矩阵。
- **OLED 纯黑一键息屏**：全虚拟屏 `RGB(0,0,0)` 原生置顶遮罩，不锁屏、不断网、不中断后台任务；忽略鼠标移动与滚轮，任意按键或点击立即唤醒，支持自定义全局快捷键（默认 `Ctrl + Alt + L`，清除后即不注册热键，且总览/小面板/托盘右键的一键息屏入口始终常驻）。

### 6. 灵动慧眼磁吸摄像头与荣耀物理功能键（`src/camera/` & `src/native_ui/camera_overlay.*`）
- **磁吸摄像头 5 态原生边缘光效**：零驱动订阅 `ROOT\WMI · OemWMIEvent`（`0x2E0–0x2E3`）并结合 `cfgmgr32` USB `VID_3277` `_PLD` 物理朝向，驱动 60fps Direct2D 边缘极光覆盖层，完整覆盖 **弹出 / 等待吸附 / 前置 / 后置 / 分离 / 收纳**，空闲 0% CPU。
- **荣耀物理功能键接管**：接管 `Fn+F10`（`0x028A`）、`Fn+F11`（`0x028B`）、`Fn+F12`（`0x028E`）；`Fn+F10 / F11` 可独立映射为 **呼出 EchoTurboX / 一键息屏 / 切换 HDR / 切换暖色护眼 / 任务管理器 / 不接管**，`Fn+F12` 支持 **PrintScreen / 系统截图 / 不接管**。

### 7. 系统托盘与悬停快捷面板（`src/native_ui/tray_icon.*` & `src/ui/`）
- **双形态托盘图标**：自由切换 **实时温度**（`Bahnschrift` 清晰整数、原生 Direct2D HSV 色轮、`65°C / 80°C` 高温自动变色）与 **应用图标**（高 DPI 自动裁边满幅铺满 16 DIP 托盘槽位）。
- **无白屏预热快捷面板**：鼠标在托盘图标连续悬停 700 ms 弹出，顶栏集成**紧凑性能模式下拉胶囊**与「主界面」入口，中部展示封装温度、整机功耗与三簇负载，底部为皮肤同化三等宽快捷按钮（**HDR / 暖色护眼 / 一键息屏**）；开启暖色护眼时小面板向上动态展开**两行全宽内嵌滑条（暖色强度 + 色调倾向，支持点击/双击归零）**，关闭即自动收起；左键单击打开主窗，右键提供含「暖色护眼」勾选态的完整快捷菜单。

---

## 硬件兼容性

| 机型平台 | 适配状态 | 说明 |
|---|---|---|
| **HONOR MagicBook Art 14 骁龙版 (`MRO-XXX`)** | **完整实机验证** | Windows 11 ARM64，全 7 页功能与全部硬件协议实机打磨通过 |
| **HONOR MagicBook Art 14 Intel 版 (`MRA / MRB-XXX`)** | 暂未提供 x64 构建 | 触控板 `Col05`、磁吸摄像头、WMI `Fn+F10/11/12` 与 `OemWMIMethod` 底层协议高度同源，但 CPU 温功耗遥测与混核调度策略不同，欢迎持有真机的开发者交流与提交 PR |

---

## 快速开始

### 方式一：直接运行（Release 绿色版）

1. 前往 [Releases](https://github.com/echoextension/EchoTurboX/releases) 下载最新 ARM64 压缩包并解压至任意目录；
2. 确保 `EchoTurboX.exe` 与同级 `ui/` 文件夹保持在同一目录，双击 `EchoTurboX.exe` 即可运行（配置持久化在 `HKCU\Software\EchoTurboX`）。

> **安全提示**：作为个人开源项目，预编译二进制未购买商业代码签名证书，首次运行可能触发 Windows SmartScreen 提示。如果你希望完全透明可控，推荐直接按下方方式从源码本地编译。

### 方式二：从源码编译（ARM64）

**环境要求**：
- Windows 11（推荐 ARM64 本机）
- Visual Studio 2022 Build Tools（需勾选 **MSVC v143 ARM64 C++ 生成工具** 与 **Windows 11 SDK**）
- Python 3（仅在你修改主原型并重新生成 `ui/` 时需要）

**单命令构建**：

```bat
build.bat
```

`build.bat` 会自动通过 `vswhere.exe` 定位 Visual Studio ARM64 工具链，并在首次构建时自动下载官方 `Microsoft.Web.WebView2 1.0.2903.40` ARM64 SDK 到 `build\webview2_sdk\`，以 `/std:c++20 /O2 /MT /W4` 零警告产出 `EchoTurboX.exe`。

### 开机自动启动（零注册表修改）

程序绝不自行写入注册表自启项。如需开机静默启动：
1. 在软件「**外观与系统 → 开机自动启动**」点击「**打开启动文件夹**」（即 `shell:startup`）；
2. 在其中创建指向 `EchoTurboX.exe` 的快捷方式，并在目标末尾添加 `--minimized`；
3. 程序会以只读方式识别该快捷方式，并尊重任务管理器的 `StartupApproved` 启动禁用状态。

### 命令行参数

| 参数 | 说明 |
|---|---|
| `EchoTurboX.exe` | 启动并打开主窗口（若已有实例运行，自动唤起主窗） |
| `EchoTurboX.exe --minimized` | 静默驻留系统托盘（推荐用于 `shell:startup` 快捷方式） |
| `EchoTurboX.exe --probe` | 执行只读硬件与环境诊断探针，将完整报告输出至 `%TEMP%\EchoTurboX_probe.txt` |
| `EchoTurboX.exe --grant-wmi-acl <SID>` | 一次性提权为指定用户 SID 授予 `OemWMIMethod` 非提权访问 ACL（应用内授权按钮自动调用） |
| `EchoTurboX.exe --revoke-wmi-acl` | 一次性提权撤销上述 ACL 并清理对应安全项（应用内撤销按钮自动调用） |

### 可选：自定义左上角贴纸

为遵守商标与版权合规，公开仓库默认在左上角铭牌显示原创 EchoTurboX Logo，不包含任何第三方品牌贴纸图片。如果你希望在本地显示个人自备贴纸，只需将 PNG 图片放入与 `EchoTurboX.exe` 同级的 `ui/badges/` 目录（支持 `snapdragon.png`、`core-ultra-5.png`、`core-ultra-7.png`），重启后点击左上角徽标即可循环切换。

---

## 项目结构与单真源 UI 工作流

```text
EchoTurboX/
├─ build.bat                            # MSVC 2022 ARM64 便携单命令构建脚本
├─ resource.rc / app.ico / app.manifest # Win32 版本资源、应用图标与 PerMonitorV2 ARM64 清单
├─ LICENSE                              # MIT 开源协议
├─ THIRD_PARTY_NOTICES.md               # 第三方开源图标、字体与构建依赖完整声明
├─ assets/icons/                        # EchoTurboX 原创 SVG 与多分辨率应用图标
├─ docs/
│  ├─ images/{en,zh-CN}/                # 中英文双语展示截图
│  └─ prototype/turbox-ui-baseline.html # 离线高保真交互原型（主窗与托盘面板单一真源）
├─ scripts/
│  └─ generate_ui.py                    # 从主原型切片生成生产 ui/main.html 与 ui/flyout.html
├─ ui/
│  ├─ main.html                         # 外置生产主窗口 UI（由 generate_ui.py 生成）
│  └─ flyout.html                       # 外置生产托盘快捷面板 UI（由 generate_ui.py 生成）
└─ src/
   ├─ main.cpp                          # 单实例入口、托盘交互、热键/手势路由与 JSON 通信
   ├─ core/                             # settings.h（注册表持久化）/ skin_palette.h（四皮肤双风格原生色板）
   ├─ display/                          # warm_filter.*（Magnification 全桌面 Mired 暖色护眼与夜间模式只读检测）
   ├─ power/                            # scheduler.* / power_overlay.* / display_refresh.*
   ├─ telemetry/                        # telemetry.* / honor_wmi.* / ufs_monitor.*
   ├─ touch/                            # haptic_col05.* / touchpad.* / controllers.*
   ├─ camera/                           # camera_monitor.*（WMI + USB _PLD 摄像头与 Fn 键监听）
   ├─ native_ui/                        # tray_icon.* / color_wheel.* / edge_hud.* / power_toast.* / camera_overlay.* / screen_blanker.*
   └─ ui/                               # webview_host.*（外置 ui/ 虚拟域宿主与预热管理）
```

> **单真源 UI 管线**：`ui/main.html` 与 `ui/flyout.html` 均由 `scripts/generate_ui.py` 从 `docs/prototype/turbox-ui-baseline.html` 自动提取生成，并在运行时通过 WebView2 虚拟域（`https://echoturbox.local/`）从同级 `ui/` 目录加载。纯前端界面修改只需编辑主原型并重新运行 `python scripts/generate_ui.py`，**无需重新编译 `EchoTurboX.exe`**。

---

## 开源协议、第三方组件与免责声明

- **项目协议**：本项目采用 [MIT License](LICENSE) 开源。
- **第三方声明**：内嵌的开源图标（Microsoft Fluent UI System Icons · MIT、Lucide Icons · ISC）、字体子集（Outfit · SIL OFL 1.1）及构建期依赖（Microsoft WebView2 SDK）的完整版权与协议文本均收录于 [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)。
- **社区致谢**：感谢全球 HONOR MagicBook Art 14 开源社区在 Windows 与 Linux 侧对硬件协议的长期探索与公开分享。
- **商标与免责声明**：EchoTurboX 是独立的个人开源项目，与 HONOR、Qualcomm、Intel、Microsoft、Micron 或任何硬件/软件厂商无任何官方关联、背书或赞助关系。文中提及的机型与芯片名称仅用于硬件兼容性说明；软件按“现状（AS IS）”提供，使用前建议自行审阅源码并评估适用性。
