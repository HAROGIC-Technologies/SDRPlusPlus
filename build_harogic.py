"""Build and package the native HAROGIC edition. See README.md."""
import argparse
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent
MODULES = {"harogic_source": "source_modules", "radio": "decoder_modules", "audio_sink": "sink_modules"}
CONFIG = {
    "modulesDirectory": "./modules", "resourcesDirectory": "./res", "modules": [],
    "moduleInstances": {label: {"module": mod, "enabled": True} for label, mod in
                        [("Harogic Source", "harogic_source"), ("Radio", "radio"), ("Audio Sink", "audio_sink")]},
    "source": "Harogic", "frequency": 101100000,
    "streams": {"Radio": {"sink": "Audio", "volume": 0.4, "muted": False}}
}


def run(*args, **kwargs):
    return subprocess.run([str(a) for a in args], check=True, **kwargs)


def locate_dependency(env_name, default, marker):
    # Prefer the adjacent workspace layout; ignore an unrelated VCPKG_ROOT/VOLK_ROOT
    # injected by Visual Studio Developer Command Prompt.
    for candidate in (default, os.environ.get(env_name)):
        if candidate and (Path(candidate) / marker).is_file():
            return Path(candidate).resolve()
    return default.resolve()


def first_file(name, folders):
    for folder in folders:
        candidate = folder / name
        if candidate.is_file():
            return candidate
    raise SystemExit(f"Missing {name} in " + ", ".join(map(str, folders)))


def first_htra_api(sdk, arch):
    folders = [sdk / "lib" / f"linux-{arch}", sdk / "lib" / f"linux_{arch}"]
    for folder in folders:
        direct = folder / "libhtraapi.so"
        if direct.is_file():
            return direct
        versions = sorted(folder.glob("libhtraapi.so.*"))
        for candidate in reversed(versions):
            if candidate.is_file():
                return candidate
    raise SystemExit("Missing libhtraapi.so in " + ", ".join(map(str, folders)))


def package_linux(app, build, sdk, arch):
    lib = app / "lib"
    lib.mkdir()
    shutil.copy2(first_file("libsdrpp_core.so", [build / "core", build]), lib)
    api = first_htra_api(sdk, arch)
    real = api.resolve(strict=True)
    shutil.copy2(real, lib / real.name)
    soname = run("patchelf", "--print-soname", real, capture_output=True, text=True).stdout.strip()
    if not soname or "/" in soname:
        raise SystemExit(f"Invalid SDK SONAME: {soname!r}")
    for alias in {soname, "libhtraapi.so", api.name} - {real.name}:
        (lib / alias).symlink_to(real.name)
    for src in api.parent.glob("libliquid.so*"):
        if src.is_file():
            shutil.copy2(src, lib / src.name)
    if not (lib / "libliquid.so").is_file():
        raise SystemExit(f"Missing SDK libliquid.so in {api.parent}")

    # DT_RPATH (--force-rpath) is inherited by transitive dependencies, so
    # indirect libraries such as libbsd.so.0 pulled in by system libraries
    # also resolve from the bundled lib/ directory instead of the host.
    exe = app / "sdrpp"
    modules = sorted((app / "modules").glob("*.so"))
    run("patchelf", "--force-rpath", "--set-rpath", "$ORIGIN/lib", exe)
    for mod in modules:
        run("patchelf", "--force-rpath", "--set-rpath", "$ORIGIN/../lib", mod)
    for obj in lib.iterdir():
        if not obj.is_symlink():
            run("patchelf", "--force-rpath", "--set-rpath", "$ORIGIN", obj)

    # The target desktop supplies its loader, glibc, display stack and device manager.
    system = re.compile(r"^(?:(?:libc|libm|libpthread|libdl|librt|libresolv|libutil|libanl|libudev|libGL|libOpenGL|libEGL|libgbm)\.so\.|lib(?:GLX|GLdispatch|GLES|drm|X|xcb|wayland)|ld-linux)")
    env = {k: v for k, v in os.environ.items() if k not in ("LD_LIBRARY_PATH", "LD_PRELOAD")}
    env["LC_ALL"] = "C"
    def deps(obj):
        output = run("ldd", obj, capture_output=True, text=True, env=env).stdout
        if "not found" in output:
            raise SystemExit(f"Unresolved libraries for {obj}:\n{output}")
        return re.findall(r"^\s*(\S+) => (/.*?) \(0x[0-9a-fA-F]+\)", output, re.M)

    for obj in [exe, *modules]:
        for name, path in deps(obj):
            if system.match(name) or (lib / name).exists():
                continue
            shutil.copy2(path, lib / name)
            run("patchelf", "--force-rpath", "--set-rpath", "$ORIGIN", lib / name)
    for obj in [exe, *modules]:
        for name, path in deps(obj):
            if not system.match(name) and Path(path).resolve().parent != lib.resolve():
                raise SystemExit(f"{obj.name}: unexpected external dependency {name} => {path}")


def package_windows(app, build, sdk, vcpkg, volk):
    shutil.copy2(first_file("sdrpp_core.dll", [build / "core", build]), app)
    sdk_dirs = [sdk / "lib/windows-x64", sdk]
    for name in ("htra_api.dll", "libliquid.dll", "vcomp140.dll"):
        shutil.copy2(first_file(name, sdk_dirs), app)
    for name in ("glfw3.dll", "fftw3f.dll", "zstd.dll", "rtaudio.dll"):
        shutil.copy2(first_file(name, [vcpkg / "installed/x64-windows/bin"]), app)
    shutil.copy2(first_file("volk.dll", [volk / "bin"]), app)
    # Use the release CRT from the active MSVC developer environment.
    redist = os.environ.get("VCToolsRedistDir")
    crt = sorted((Path(redist) / "x64").glob("Microsoft.VC*.CRT")) if redist else []
    if not crt:
        raise SystemExit("Set VCToolsRedistDir to the redistributable directory for the release CRT.")
    for dll in crt[-1].glob("*.dll"):
        shutil.copy2(dll, app)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--sdk", type=Path, default=Path(os.environ.get("HTRA_SDK_DIR", ROOT / "htraapi")))
    args = parser.parse_args()
    arch = platform.machine().lower()
    arch = {"amd64": "x86_64", "arm64": "aarch64"}.get(arch, arch)
    win = sys.platform == "win32"
    if not ((win and arch == "x86_64") or (sys.platform == "linux" and arch in ("x86_64", "aarch64"))):
        parser.error(f"Unsupported native build: {sys.platform}/{arch}")
    tag = "windows-x64" if win else f"linux-{arch}"
    sdk = args.sdk.resolve()
    build = ROOT / "build" / tag
    flags = []
    if win:
        vcpkg = locate_dependency("VCPKG_ROOT", ROOT.parent / "vcpkg", "scripts/buildsystems/vcpkg.cmake")
        volk = locate_dependency("VOLK_ROOT", ROOT.parent / "volk/install", "lib/cmake/volk/VolkConfig.cmake")
        flags += [f"-DCMAKE_TOOLCHAIN_FILE={vcpkg}/scripts/buildsystems/vcpkg.cmake",
                  "-DVCPKG_TARGET_TRIPLET=x64-windows", f"-DVolk_DIR={volk}/lib/cmake/volk",
                  "-DCMAKE_POLICY_VERSION_MINIMUM=3.5"]
    elif not shutil.which("patchelf"):
        parser.error("Install patchelf on this Linux build host first")
    run("cmake", "-S", ROOT, "-B", build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
        f"-DHTRA_SDK_DIR={sdk}", *flags)
    run("cmake", "--build", build, "--parallel", args.jobs, "--target", "sdrpp", *MODULES)

    dist = ROOT / "dist"
    dist.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dist) as temp:
        app = Path(temp) / f"SDRPlusPlus_HAROGIC_{tag}"
        (app / "modules").mkdir(parents=True)
        (app / "CalFile").mkdir()
        ext = ".dll" if win else ".so"
        for mod, group in MODULES.items():
            shutil.copy2(build / group / mod / (mod + ext), app / "modules")
        shutil.copy2(build / ("sdrpp.exe" if win else "sdrpp"), app)
        shutil.copytree(ROOT / "root/res", app / "res")
        if win:
            shutil.copytree(ROOT / "driver/windows/Win10_x64", app / "driver")
        else:
            driver = app / "driver"
            driver.mkdir()
            configs = ROOT / "driver/linux/htraapi/configs"
            for name in ("htrausb.conf", "htra-cyusb.rules"):
                shutil.copy2(configs / name, driver)
            (app / "INSTALL_DRIVER.txt").write_text(
                "For HAROGIC USB devices, run these commands from this directory before starting SDR++:\n"
                "sudo install -m 644 driver/htrausb.conf /etc/htrausb.conf\n"
                "sudo install -m 644 driver/htra-cyusb.rules /etc/udev/rules.d/htra-cyusb.rules\n"
                "sudo udevadm control --reload-rules\n"
                "Then reconnect the USB device. ETH connections do not need these USB rules.\n",
                encoding="utf-8",
            )
        shutil.copy2(ROOT / "license", app)
        (app / "config.json").write_text(json.dumps(CONFIG, indent=4) + "\n", encoding="utf-8")
        if win:
            package_windows(app, build, sdk, vcpkg, volk)
        else:
            package_linux(app, build, sdk, arch)
        result = dist / app.name
        if result.exists():
            shutil.rmtree(result)
        app.rename(result)
    print(result)


if __name__ == "__main__":
    main()
