@echo off
rem ============================================================
rem PeripheralBattery - build script
rem Battery display plugin for TrafficMonitor: keyboard, mouse and gamepad,
rem combined into one taskbar item.
rem
rem Requirements:
rem   Visual Studio with "Desktop development with C++"
rem   (Windows 10/11 SDK is installed together with that workload)
rem
rem Usage:
rem   Run `build.bat` from any shell. Outputs go to .\out\
rem ============================================================
setlocal

rem ---- locate Visual Studio via vswhere (fallback: common paths) ----
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VCVARS="
if exist "%VSWHERE%" (
    for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -property installationPath`) do set "VSROOT=%%i"
)
if not defined VSROOT (
    for %%d in (
        "%ProgramFiles(x86)%\Microsoft Visual Studio\18\BuildTools"
        "%ProgramFiles(x86)%\Microsoft Visual Studio\18\Community"
        "%ProgramFiles%\Microsoft Visual Studio\2022\Community"
        "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools"
        "%ProgramFiles%\Microsoft Visual Studio\2019\Community"
    ) do (
        if not defined VSROOT if exist "%%~d\VC\Auxiliary\Build\vcvars64.bat" set "VSROOT=%%~d"
    )
)
if defined VSROOT if exist "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%VSROOT%\VC\Auxiliary\Build\vcvars64.bat"
if not defined VCVARS (
    echo [ERROR] vcvars64.bat not found.
    echo         Install Visual Studio with the "Desktop development with C++" workload,
    echo         then run this script again.
    exit /b 1
)
call "%VCVARS%" >nul
if errorlevel 1 exit /b 1

rem ---- newest MSVC toolset under VSROOT ----
set "MSVCVER="
for /f "delims=" %%i in ('dir /b /ad /o-n "%VSROOT%\VC\Tools\MSVC"') do if not defined MSVCVER set "MSVCVER=%%i"
if not defined MSVCVER (
    echo [ERROR] MSVC toolset not found under "%VSROOT%\VC\Tools\MSVC"
    exit /b 1
)

rem ---- Windows SDK: try several known locations ----
set "KITROOT="
if exist "%VSROOT%\Windows Kits\10\Include" set "KITROOT=%VSROOT%\Windows Kits\10"
if not defined KITROOT if exist "%ProgramFiles%\Microsoft Visual Studio\Windows Kits\10\Include" set "KITROOT=%ProgramFiles%\Microsoft Visual Studio\Windows Kits\10"
if not defined KITROOT if exist "C:\Program Files (x86)\Windows Kits\10\Include" set "KITROOT=C:\Program Files (x86)\Windows Kits\10"
if not defined KITROOT (
    echo [ERROR] Windows SDK not found. Install Visual Studio's "Desktop development with C++" workload.
    exit /b 1
)
set "KITVER="
for /f "delims=" %%i in ('dir /b /ad /o-n "%KITROOT%\Include"') do if not defined KITVER set "KITVER=%%i"
if not defined KITVER (
    echo [ERROR] No SDK include version found under "%KITROOT%\Include"
    exit /b 1
)

set "MSVCROOT=%VSROOT%\VC\Tools\MSVC\%MSVCVER%"
set "INCLUDE=%MSVCROOT%\include;%KITROOT%\Include\%KITVER%\ucrt;%KITROOT%\Include\%KITVER%\shared;%KITROOT%\Include\%KITVER%\um"
set "LIB=%MSVCROOT%\lib\x64;%KITROOT%\Lib\%KITVER%\ucrt\x64;%KITROOT%\Lib\%KITVER%\um\x64"
rem rc.exe / dumpbin.exe live in the SDK and MSVC bin folders: without them on
rem PATH the resource step fails with "'rc' is not recognized"
set "PATH=%MSVCROOT%\bin\Hostx64\x64;%KITROOT%\bin\%KITVER%\x64;%PATH%"

set ROOT=%~dp0
if not exist "%ROOT%out" mkdir "%ROOT%out"
cd /d "%ROOT%out"

echo.
echo == [1/3] Build plugin DLL ==
rem /MD: share the VC++ runtime with the host process. TrafficMonitor.exe itself
rem imports mfc140u.dll / MSVCP140.dll / VCRUNTIME140*.dll, so any machine that
rem can run TrafficMonitor already has them -- linking the CRT statically would
rem only add ~160 KB with no benefit.
rem /Gy /Gw keep every function / data item in its own section so the linker
rem can drop the unused ones (/OPT:REF) and fold duplicates (/OPT:ICF).
rem /O1 以体积优先（比 /O2 小约 18%）；/GR- 关闭本插件未用到的 C++ RTTI；
rem 保留默认 /GS 栈保护，不用 /GS- 换那 4 KB。
cl /nologo /c /EHsc /utf-8 /DUNICODE /D_UNICODE /DNDEBUG /O1 /MD /Gy /Gw /W3 /GR- ^
    /I"%ROOT%src\common" ^
    /I"%ROOT%src\devices\g87" /I"%ROOT%src\devices\a5_ultra" ^
    /I"%ROOT%src\devices\ds5" /I"%ROOT%src\devices\g7_pro" /I"%ROOT%src\devices\k5_ultra" ^
    /I"%ROOT%src\plugin" ^
    "%ROOT%src\common\HidUtil.cpp" ^
    "%ROOT%src\common\InputActivity.cpp" ^
    "%ROOT%src\common\OverlappedIo.cpp" ^
    "%ROOT%src\devices\g87\G87Device.cpp" ^
    "%ROOT%src\devices\g87\G87Reader.cpp" ^
    "%ROOT%src\devices\a5_ultra\A5UltraDevice.cpp" ^
    "%ROOT%src\devices\a5_ultra\A5UltraReader.cpp" ^
    "%ROOT%src\devices\ds5\DualSenseDevice.cpp" ^
    "%ROOT%src\devices\ds5\DualSenseReader.cpp" ^
    "%ROOT%src\devices\g7_pro\G7Device.cpp" ^
    "%ROOT%src\devices\g7_pro\G7Reader.cpp" ^
    "%ROOT%src\devices\k5_ultra\K5Device.cpp" ^
    "%ROOT%src\devices\k5_ultra\K5Reader.cpp" ^
    "%ROOT%src\plugin\PluginConfig.cpp" ^
    "%ROOT%src\plugin\PeripheralItem.cpp" ^
    "%ROOT%src\plugin\BatteryDraw.cpp" ^
    "%ROOT%src\plugin\PluginDisplay.cpp" ^
    "%ROOT%src\plugin\PluginOptions.cpp" ^
    "%ROOT%src\plugin\Plugin.cpp" ^
    "%ROOT%src\plugin\dllmain.cpp"
if errorlevel 1 exit /b 1

echo.
echo == [2/3] Compile resources (plugin icon + version info) ==
rem Version.h lives in src\common: add it to the rc include path as well
rc /nologo /I "%ROOT%src\plugin" /I "%ROOT%src\common" /fo "%ROOT%out\Plugin.res" "%ROOT%src\plugin\Plugin.rc"
if errorlevel 1 exit /b 1

link /nologo /DLL /OUT:PeripheralBattery.dll /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF /INCREMENTAL:NO ^
    G87Device.obj G87Reader.obj ^
    A5UltraDevice.obj A5UltraReader.obj ^
    DualSenseDevice.obj DualSenseReader.obj ^
    G7Device.obj G7Reader.obj ^
    K5Device.obj K5Reader.obj ^
    HidUtil.obj InputActivity.obj OverlappedIo.obj ^
    PluginConfig.obj ^
    PeripheralItem.obj BatteryDraw.obj PluginDisplay.obj PluginOptions.obj ^
    Plugin.obj dllmain.obj Plugin.res ^
    kernel32.lib user32.lib gdi32.lib gdiplus.lib setupapi.lib hid.lib uuid.lib comdlg32.lib advapi32.lib
if errorlevel 1 exit /b 1

echo.
echo == [3/3] Check exports ==
dumpbin /exports PeripheralBattery.dll | findstr /C:"TMPluginGetInstance"
if errorlevel 1 (
    echo [ERROR] Export TMPluginGetInstance not found
    exit /b 1
)

echo.
echo [OK] Build finished:
echo      %ROOT%out\PeripheralBattery.dll
echo      (copy to TrafficMonitor's plugins folder, then enable the "peripheralBattery" item)
endlocal
