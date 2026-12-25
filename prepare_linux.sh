#!/usr/bin/env bash
# Install build dependencies for SDR++ HAROGIC on Ubuntu 22.04 x86_64 / Debian 12 arm64.
set -euo pipefail

SUDO=""
if [ "$(id -u)" -ne 0 ]; then
    SUDO="sudo"
fi

echo "=== SDR++ HAROGIC Linux dependency setup ==="
$SUDO apt update
$SUDO apt install -y build-essential cmake ninja-build python3 pkg-config patchelf \
    libfftw3-dev libvolk2-dev libglfw3-dev libgl-dev libzstd-dev librtaudio-dev

echo "Dependencies ready. Building SDR++ HAROGIC..."
cd "$(dirname "$0")"
python3 build_harogic.py "$@"
