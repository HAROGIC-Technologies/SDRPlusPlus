#include <core.h>

#if defined(_WIN32)
#include <windows.h>
#include <setupapi.h>
#include <shellapi.h>
#include <filesystem>
#include <string>
#endif

#if defined(__linux__) && !defined(__ANDROID__)
#include <cstdio>
#include <filesystem>
#endif

#if defined(_WIN32)
static bool needsUsbDriver() {
    HDEVINFO devices = SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES);
    if (devices == INVALID_HANDLE_VALUE) {
        return false;
    }

    bool missing = false;
    SP_DEVINFO_DATA device = {};
    device.cbSize = sizeof(device);
    for (DWORD index = 0; SetupDiEnumDeviceInfo(devices, index, &device); ++index) {
        wchar_t ids[4096] = {};
        if (!SetupDiGetDeviceRegistryPropertyW(devices, &device, SPDRP_HARDWAREID,
                                               nullptr, reinterpret_cast<PBYTE>(ids), sizeof(ids), nullptr)) {
            continue;
        }
        bool harogic = false;
        for (const wchar_t* id = ids; *id; id += wcslen(id) + 1) {
            if (_wcsnicmp(id, L"USB\\VID_367F&PID_0001", 21) == 0 ||
                _wcsnicmp(id, L"USB\\VID_6430&PID_0001", 21) == 0 ||
                _wcsnicmp(id, L"USB\\VID_6430&PID_0003", 21) == 0 ||
                _wcsnicmp(id, L"USB\\VID_6430&PID_0005", 21) == 0) {
                harogic = true;
                break;
            }
        }
        if (!harogic) {
            continue;
        }

        wchar_t service[256] = {};
        if (!SetupDiGetDeviceRegistryPropertyW(devices, &device, SPDRP_SERVICE,
                                               nullptr, reinterpret_cast<PBYTE>(service), sizeof(service), nullptr) ||
            _wcsicmp(service, L"CYUSB3") != 0) {
            missing = true;
            break;
        }
    }
    SetupDiDestroyDeviceInfoList(devices);
    return missing;
}

static void offerUsbDriverInstallation() {
    if (!needsUsbDriver()) {
        return;
    }

    wchar_t executable[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(nullptr, executable, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        return;
    }
    const auto inf = std::filesystem::path(executable).parent_path() / "driver" / "HTRA_USBDriver.inf";
    if (!std::filesystem::is_regular_file(inf)) {
        MessageBoxW(nullptr, L"HAROGIC USB driver files are missing from the program folder.",
                    L"HAROGIC driver", MB_OK | MB_ICONERROR);
        return;
    }
    if (MessageBoxW(nullptr, L"A connected HAROGIC USB device needs its driver. Install it now?",
                    L"HAROGIC driver", MB_YESNO | MB_ICONQUESTION) != IDYES) {
        return;
    }

    const std::wstring arguments = L"/add-driver \"" + inf.wstring() + L"\" /install";
    SHELLEXECUTEINFOW request = {};
    request.cbSize = sizeof(request);
    request.fMask = SEE_MASK_NOCLOSEPROCESS;
    request.lpVerb = L"runas";
    wchar_t systemDirectory[MAX_PATH] = {};
    if (!GetSystemDirectoryW(systemDirectory, MAX_PATH)) {
        return;
    }
    const std::wstring pnputil = (std::filesystem::path(systemDirectory) / "pnputil.exe").wstring();
    request.lpFile = pnputil.c_str();
    request.lpParameters = arguments.c_str();
    request.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&request)) {
        return;
    }
    WaitForSingleObject(request.hProcess, INFINITE);
    DWORD status = 1;
    GetExitCodeProcess(request.hProcess, &status);
    CloseHandle(request.hProcess);
    if (status != 0) {
        MessageBoxW(nullptr, L"Driver installation did not complete. Check the administrator prompt and driver package.",
                    L"HAROGIC driver", MB_OK | MB_ICONERROR);
    }
}
#endif

int main(int argc, char* argv[]) {
#if defined(_WIN32)
    offerUsbDriverInstallation();
#endif
#if defined(__linux__) && !defined(__ANDROID__)
    if (argc == 1) {
        namespace fs = std::filesystem;
        std::error_code ec;
        const auto exe = fs::read_symlink("/proc/self/exe", ec);
        if (!ec) {
            const auto dir = exe.parent_path();
            if (fs::is_regular_file(dir / "config.json", ec) &&
                fs::is_regular_file(dir / "modules" / "harogic_source.so", ec)) {
                fs::current_path(dir, ec);
                if (ec) {
                    std::fprintf(stderr, "Cannot enter SDR++ directory: %s\n", ec.message().c_str());
                    return 1;
                }
                char option[] = "-r";
                char root[] = ".";
                char* args[] = {argv[0], option, root, nullptr};
                return sdrpp_main(3, args);
            }
        }
    }
#endif
    return sdrpp_main(argc, argv);
}
