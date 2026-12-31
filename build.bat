@echo off
setlocal
if /i "%VSCMD_ARG_TGT_ARCH%"=="arm64" goto :env_ready

set "VCVARS="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :fallback_vs
for /f "usebackq tokens=*" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.ARM64 -property installationPath`) do (
    if exist "%%I\VC\Auxiliary\Build\vcvarsarm64.bat" set "VCVARS=%%I\VC\Auxiliary\Build\vcvarsarm64.bat"
)

:fallback_vs
if defined VCVARS goto :init_vs
for %%E in (BuildTools Community Professional Enterprise) do (
    if not defined VCVARS if exist "C:\Program Files (x86)\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvarsarm64.bat" set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvarsarm64.bat"
    if not defined VCVARS if exist "C:\Program Files\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvarsarm64.bat" set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvarsarm64.bat"
)

:init_vs
if not defined VCVARS (
    echo [ERROR] Could not locate Visual Studio ARM64 C++ Build Tools ^(vcvarsarm64.bat^).
    exit /b 1
)
call "%VCVARS%" >nul
if errorlevel 1 (
    echo [ERROR] Failed to initialize Visual Studio ARM64 environment from "%VCVARS%".
    exit /b 1
)

:env_ready
cd /d "%~dp0"

tasklist /FI "IMAGENAME eq EchoTurboX.exe" /NH 2>nul | findstr /I /C:"EchoTurboX.exe" >nul
if not errorlevel 1 (
    echo [ERROR] EchoTurboX.exe is currently running and locks the output binary.
    echo         Please exit EchoTurboX from the system tray first, then re-run build.bat.
    exit /b 1
)

if not exist build mkdir build

set "WV2_INC=build\webview2_sdk\build\native\include"
set "WV2_LIB=build\webview2_sdk\build\native\arm64\WebView2LoaderStatic.lib"
if not exist "%WV2_LIB%" (
    echo [INFO] Downloading official Microsoft.Web.WebView2 1.0.2903.40 ARM64 SDK...
    if not exist build\wv2_pkg mkdir build\wv2_pkg
    curl.exe -fsSL -o build\wv2_pkg\wv2.zip "https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/1.0.2903.40"
    if errorlevel 1 exit /b 1
    powershell -NoProfile -Command "Expand-Archive -Path 'build\wv2_pkg\wv2.zip' -DestinationPath 'build\webview2_sdk' -Force; Remove-Item 'build\wv2_pkg\wv2.zip' -Force"
    if errorlevel 1 exit /b 1
)

if not exist ui\main.html (
    python scripts\generate_ui.py
    if errorlevel 1 exit /b 1
)

rc.exe /nologo /fo build\resource.res resource.rc
if errorlevel 1 exit /b 1

cl.exe /nologo /std:c++20 /O2 /MT /W4 /utf-8 /EHsc /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
    /I"%WV2_INC%" /Isrc ^
    src\main.cpp ^
    src\display\warm_filter.cpp ^
    src\power\scheduler.cpp src\power\power_overlay.cpp src\power\display_refresh.cpp ^
    src\telemetry\telemetry.cpp src\telemetry\honor_wmi.cpp src\telemetry\ufs_monitor.cpp ^
    src\touch\haptic_col05.cpp src\touch\touchpad.cpp src\touch\controllers.cpp ^
    src\camera\camera_monitor.cpp ^
    src\native_ui\tray_icon.cpp src\native_ui\color_wheel.cpp src\native_ui\edge_hud.cpp src\native_ui\power_toast.cpp src\native_ui\camera_overlay.cpp src\native_ui\screen_blanker.cpp ^
    src\ui\webview_host.cpp ^
    build\resource.res ^
    /Fo:build\ /Fe:EchoTurboX.exe ^
    /link /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF ^
    "%WV2_LIB%" ^
    user32.lib gdi32.lib shell32.lib advapi32.lib ole32.lib oleaut32.lib wbemuuid.lib ^
    dwmapi.lib pdh.lib powrprof.lib setupapi.lib cfgmgr32.lib hid.lib d2d1.lib dwrite.lib windowscodecs.lib shcore.lib version.lib shlwapi.lib magnification.lib

if errorlevel 1 (
    echo [ERROR] Build failed.
    exit /b 1
)
echo [OK] Built "%~dp0EchoTurboX.exe" successfully.
