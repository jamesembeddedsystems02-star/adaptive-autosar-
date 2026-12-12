#!/usr/bin/env bash
# Configures and builds the demo into ./build
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cmake -S "$ROOT" -B "$ROOT/build" -DCMAKE_BUILD_TYPE="${BUILD_TYPE:-Release}"
cmake --build "$ROOT/build" -j"$(nproc)"
echo
echo "built: $ROOT/build/radar_provider and $ROOT/build/fusion_consumer"
