@echo off
setlocal EnableExtensions
set "SCRIPT_DIR=%~dp0"
pushd "%SCRIPT_DIR%.." || exit /b 1
set "WORKDIR=%CD%"
popd

echo === SDR++ HAROGIC Windows dependency setup ===
echo Workspace: %WORKDIR%

rem Run this script from "x64 Native Tools Command Prompt for VS".
if "%VSCMD_ARG_TGT_ARCH%"=="x64" goto :msvc_ok
echo [ERROR] Open "x64 Native Tools Command Prompt for VS" and run this script there.
exit /b 1
:msvc_ok

rem Make Visual Studio's bundled CMake and Ninja available if not already on PATH.
where cmake >nul 2>&1
if errorlevel 1 set "NEED_CMAKE=1"
where ninja >nul 2>&1
if errorlevel 1 set "NEED_NINJA=1"
if not defined NEED_CMAKE if not defined NEED_NINJA goto :tools_ready

set "VSPATH=%VSINSTALLDIR%"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not defined VSPATH if exist "%VSWHERE%" (
    for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -property installationPath`) do set "VSPATH=%%i"
)
if defined VSPATH (
    set "PATH=%VSPATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;%VSPATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%"
)
:tools_ready

where cmake >nul 2>&1
if errorlevel 1 (
    echo [ERROR] cmake not found. Install CMake and add it to PATH.
    exit /b 1
)
where ninja >nul 2>&1
if errorlevel 1 (
    echo [ERROR] ninja not found. Install Ninja and add it to PATH.
    exit /b 1
)
where python >nul 2>&1
if errorlevel 1 (
    echo [ERROR] python not found. Install Python 3 and add it to PATH.
    exit /b 1
)
where git >nul 2>&1
if errorlevel 1 (
    echo [ERROR] git not found. Install Git for Windows.
    exit /b 1
)

set "LOG_DIR=%SCRIPT_DIR%build"
if not exist "%LOG_DIR%" mkdir "%LOG_DIR%" || exit /b 1
set "LOG=%LOG_DIR%\prepare_windows.log"
>"%LOG%" echo SDR++ HAROGIC Windows build log
set "PIP_DISABLE_PIP_VERSION_CHECK=1"
set "VCPKG_ROOT=%WORKDIR%\vcpkg"
echo Detailed output: %LOG%

set "STEP=Python dependency"
echo [1/4] Installing Python build dependency (mako)...
python -m pip install mako >>"%LOG%" 2>&1
if errorlevel 1 goto :failed

set "STEP=vcpkg and runtime libraries"
echo [2/4] Preparing vcpkg and runtime libraries...
if not exist "%WORKDIR%\vcpkg\.vcpkg-root" (
    git clone https://github.com/microsoft/vcpkg.git "%WORKDIR%\vcpkg" >>"%LOG%" 2>&1
    if errorlevel 1 goto :failed
)
call "%WORKDIR%\vcpkg\bootstrap-vcpkg.bat" >>"%LOG%" 2>&1
if errorlevel 1 goto :failed
"%WORKDIR%\vcpkg\vcpkg.exe" install glfw3:x64-windows fftw3:x64-windows zstd:x64-windows rtaudio:x64-windows >>"%LOG%" 2>&1
if errorlevel 1 goto :failed

set "STEP=GNU Radio VOLK"
echo [3/4] Preparing GNU Radio VOLK...
if not exist "%WORKDIR%\volk\CMakeLists.txt" (
    git clone --recursive https://github.com/gnuradio/volk.git "%WORKDIR%\volk" >>"%LOG%" 2>&1
    if errorlevel 1 goto :failed
) else if exist "%WORKDIR%\volk\.git" (
    git -C "%WORKDIR%\volk" submodule update --init --recursive >>"%LOG%" 2>&1
    if errorlevel 1 goto :failed
)
cmake -S "%WORKDIR%\volk" -B "%WORKDIR%\volk\build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="%WORKDIR%\volk\install" -DENABLE_TESTING=OFF -DCMAKE_POLICY_VERSION_MINIMUM=3.5 >>"%LOG%" 2>&1
if errorlevel 1 goto :failed
cmake --build "%WORKDIR%\volk\build" --parallel >>"%LOG%" 2>&1
if errorlevel 1 goto :failed
cmake --install "%WORKDIR%\volk\build" >>"%LOG%" 2>&1
if errorlevel 1 goto :failed

set "STEP=SDR++ HAROGIC build"
echo [4/4] Building SDR++ HAROGIC...
cd /d "%SCRIPT_DIR%" || goto :failed
python build_harogic.py >>"%LOG%" 2>&1
if errorlevel 1 goto :failed
echo [OK] Runtime: %SCRIPT_DIR%dist\SDRPlusPlus_HAROGIC_windows-x64
echo Build log: %LOG%
endlocal
exit /b 0

:failed
echo [ERROR] %STEP% failed. See %LOG%
endlocal
exit /b 1
