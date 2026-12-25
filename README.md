# SDR++ HAROGIC Desktop

Based on [SDR++](https://github.com/AlexandreRouma/SDRPlusPlus). See [license](license) for the upstream license. This single source tree is built natively on Windows x64, Ubuntu 22.04 x86_64, and Debian 12 arm64. It builds only HAROGIC Source, Radio, and RtAudio.

A HAROGIC device connected over USB needs the appropriate driver. The Windows 10/11 x64 runtime package checks for the driver at startup and offers to install it if needed.

## Build environment and version requirements

| Component | Requirement or tested version |
|---|---|
| Windows | x64; built successfully with the MSVC x64 environment from Visual Studio 2019 16.11 |
| Linux | Ubuntu 22.04 x86_64 and Debian 12 arm64 are the target systems; build natively on the matching architecture |
| CMake | **3.22 or newer**. The currently downloaded VOLK requires 3.22; the CMake 3.20 bundled with VS2019 is too old. A Windows build was completed with CMake 4.5.2 |
| Python | Python 3 and pip are required; Python 3.12.10 was tested on Windows |
| Ninja and Git | Both commands must be available; minimum versions have not been established |
| HTRA SDK | The bundled headers and platform libraries are version **0.55.100** |

The preparation scripts download vcpkg and VOLK from the network without pinning their commits. If future versions raise the tool requirements, update the table above accordingly.

## Install the device driver

The source package includes drivers in `driver/`. The built runtime directory also includes the driver files for its target platform.

On Windows, open the directory under `driver/windows/` that matches the OS version and architecture, then run its `Install_Driver.bat` **as Administrator**. The source package provides `Win7_x86/x64`, `Win8.1_x86/x64`, and `Win10_x86/x64`. Use the Windows 10 driver for Windows 11.

The Windows x64 runtime package includes the Windows 10/11 x64 driver in `driver/`. With a HAROGIC USB device connected, start `sdrpp.exe`. If the device is not bound to the driver, the program asks whether to install it. Accepting the prompt triggers a Windows administrator permission request. If no USB device is connected, or if you use ETH, the program starts without this prompt. Reconnect the device if it is still not detected after installation.

On Linux, install the two configuration files from `driver/linux/htraapi/configs/`. From the source root, run:

```bash
sudo install -m 644 driver/linux/htraapi/configs/htrausb.conf /etc/htrausb.conf
sudo install -m 644 driver/linux/htraapi/configs/htra-cyusb.rules /etc/udev/rules.d/htra-cyusb.rules
sudo udevadm control --reload-rules
```

Unplug and reconnect the USB device so the new rule takes effect. `htrausb.conf` provides device IDs; `htra-cyusb.rules` sets USB access permissions. The headers and platform libraries needed for the build are already under `htraapi/` in the source root. These commands do not modify `/opt/htraapi/`.

A Linux runtime package includes the two files and `INSTALL_DRIVER.txt`. Follow the commands in that file. ETH connections do not require the USB access rule.

## Windows x64: first-time setup

Ensure the machine has network access. In a regular Command Prompt, run `winget --version`. If `winget` is unavailable, install Windows App Installer or use the official installers for the tools below. Run an installation command only when its preceding check fails.

1. Check for the Visual Studio C++ tools. Open **x64 Native Tools Command Prompt for VS** from the Start menu, then run `echo %VSCMD_ARG_TGT_ARCH%` and `where cl`. The first command should print `x64`, and the second should find `cl.exe`. If the prompt or compiler is unavailable, run this in a regular Command Prompt:

   ```cmd
   winget install --id Microsoft.VisualStudio.2022.BuildTools --exact --source winget --override "--wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
   ```

   After installation, reopen **x64 Native Tools Command Prompt for VS**. An existing VS2019 installation can also be used if the checks pass; this project has been built with VS2019 16.11 x64.

2. In the VS x64 developer prompt, check Git, Python 3, and pip:

   ```cmd
   where git
   python --version
   python -m pip --version
   ```

   Install missing tools as needed, then reopen the developer prompt:

   ```cmd
   winget install --id Git.Git --exact --source winget
   winget install --id Python.Python.3.12 --exact --source winget
   ```

   `python --version` must report Python 3. If `where python` also lists a WindowsApps alias, make sure the actual Python installation appears first.

3. Check CMake and Ninja:

   ```cmd
   where cmake
   cmake --version
   where ninja
   ninja --version
   ```

   CMake must be **3.22 or newer**. Install either missing tool, or upgrade an older CMake, as needed:

   ```cmd
   winget install --id Kitware.CMake --exact --source winget
   winget install --id Ninja-build.Ninja --exact --source winget
   ```

   Reopen the developer prompt and check again. The first result from `where cmake` determines which version runs. If an older Visual Studio copy still comes first, locate the newer `cmake.exe` and prepend its `bin` directory to `PATH` in the current prompt, for example `set "PATH=C:\path\to\new\CMake\bin;%PATH%"`. Check `cmake --version` again. A portable CMake installed by winget may be under `%LOCALAPPDATA%\Microsoft\WinGet\Packages`.

4. Extract the source package. Its parent directory must be writable because the script creates `vcpkg/` and `volk/` there. The HTRA SDK is already under `htraapi/` in the source tree. From the VS x64 developer prompt, enter the source root and run:

   ```cmd
   cd /d "C:\path\to\SDRPlusPlus_HAROGIC"
   prepare_windows.bat
   ```

The script installs the Python `mako` package, prepares vcpkg and GNU Radio VOLK, installs glfw3, fftw3, zstd, and rtaudio, then calls `build_harogic.py`. The terminal shows the four stages and the result; full dependency and compiler output is saved in `build/prepare_windows.log`. If a stage fails, inspect that log for the error. On success, the runtime directory is `dist/SDRPlusPlus_HAROGIC_windows-x64/`, containing `sdrpp.exe`.

After preparing the dependencies, rebuild modified source from the same developer prompt with:

```cmd
python build_harogic.py
```

If the SDK is elsewhere, pass its path with `--sdk`. If vcpkg or VOLK is elsewhere, set `VCPKG_ROOT` or `VOLK_ROOT`, respectively.

### Windows 7 / Windows 8.1 x64 (not tested)

Drivers for these systems are included in the source package, but the current automatic installation flow and runtime package target Windows 10/11 x64. To build and test another x64 version:

1. In `build_harogic.py`, replace `ROOT / "driver/windows/Win10_x64"` with `ROOT / "driver/windows/Win7_x64"` or `ROOT / "driver/windows/Win8.1_x64"`, as appropriate. This selects the driver copied into the runtime package; it does not change how the SDR++ executable is compiled.
2. On a Windows x64 development machine that meets the tool requirements above, run `prepare_windows.bat`. If the dependencies are already prepared, run `python build_harogic.py`. The result is still placed in `dist/SDRPlusPlus_HAROGIC_windows-x64/`.
3. On the target machine, run `driver/Install_Driver.bat` from that runtime directory as Administrator before starting `sdrpp.exe`. Older Windows versions do not support the `pnputil /add-driver ... /install` syntax used by the current automatic installer, so install the driver manually.

Changing the driver and rebuilding does not establish application compatibility with an older OS. Test startup, USB/ETH connections, spectrum display, and audio on the target machine. The build script produces only an x64 executable. No driver adaptation steps are provided for Windows 8 (as distinct from Windows 8.1).

## Ubuntu 22.04 x86_64 and Debian 12 arm64

On a machine with the target architecture, ensure network access, a working apt repository, and sudo privileges. The preparation script does not install the libusb runtime needed by HTRA, so first run:

```bash
sudo apt install libusb-1.0-0
```

Enter the source root and run:

```bash
bash prepare_linux.sh
```

The script installs the compiler, CMake, Ninja, Python 3, pkg-config, patchelf, and the graphics, DSP, and audio development dependencies, then calls `build_harogic.py`. The runtime directory is `dist/SDRPlusPlus_HAROGIC_linux-x86_64/` or `dist/SDRPlusPlus_HAROGIC_linux-aarch64/`.

## Release and validation

`dist/` contains the runtime directories; the scripts do not create archives automatically. Compress each platform's runtime directory separately. After extraction on a target system, check startup, device UID, USB/ETH switching, spectrum display, and audio. Place device calibration files in the corresponding `CalFile/` directory.

The repository includes the HTRA SDK. Confirm redistribution rights before publishing the source and runtime libraries.
