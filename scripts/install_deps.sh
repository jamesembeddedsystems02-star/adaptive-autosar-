#!/usr/bin/env bash
# Installs the build dependencies and the COVESA vsomeip SOME/IP stack.
# Tested on Ubuntu 24.04 LTS (Boost 1.83); Ubuntu 22.04 works the same way.
#
#   sudo ./scripts/install_deps.sh
#
# Run it on every VM (or once on a base VM before cloning it).
set -euo pipefail

VSOMEIP_VERSION="${VSOMEIP_VERSION:-3.5.11}"
BUILD_DIR="${BUILD_DIR:-/opt/vsomeip-build}"

if [[ $EUID -ne 0 ]]; then
    echo "run with sudo" >&2
    exit 1
fi

export DEBIAN_FRONTEND=noninteractive
apt-get update
apt-get install -y build-essential cmake git pkg-config \
    libboost-system-dev libboost-thread-dev libboost-filesystem-dev \
    tcpdump iproute2 net-tools

if [[ -f /usr/local/lib/libvsomeip3.so.${VSOMEIP_VERSION} ]]; then
    echo "vsomeip ${VSOMEIP_VERSION} already installed in /usr/local, skipping build"
else
    rm -rf "$BUILD_DIR"
    git clone --depth 1 --branch "$VSOMEIP_VERSION" https://github.com/COVESA/vsomeip.git "$BUILD_DIR"
    cmake -S "$BUILD_DIR" -B "$BUILD_DIR/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr/local
    cmake --build "$BUILD_DIR/build" -j"$(nproc)"
    cmake --install "$BUILD_DIR/build"
fi
ldconfig

echo
echo "vsomeip installed:"
ls /usr/local/lib/libvsomeip3*.so.* | head -4
