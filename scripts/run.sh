#!/usr/bin/env bash
# Starts one of the demo executables with the matching vsomeip configuration.
#
#   ./scripts/run.sh provider vm1     # on VM1 (192.168.56.10)
#   ./scripts/run.sh consumer vm2     # on VM2 (192.168.56.11)
#   ./scripts/run.sh provider local   # single machine, two terminals
#   ./scripts/run.sh consumer local
#
# Extra arguments are passed through, e.g. --duration 30 or --cycle-ms 50.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WHAT="${1:-}"
WHERE="${2:-}"
shift 2 || true

case "$WHAT" in
    provider) APP=radar_provider ;;
    consumer) APP=fusion_consumer ;;
    *) echo "usage: $0 provider|consumer vm1|vm2|local [--duration S] [--cycle-ms MS]" >&2; exit 1 ;;
esac

case "$WHERE" in
    local) CONFIG="$ROOT/config/local.json" ;;
    vm1)   CONFIG="$ROOT/config/vm1_radar_provider.json" ;;
    vm2)   CONFIG="$ROOT/config/vm2_fusion_consumer.json" ;;
    *) echo "usage: $0 provider|consumer vm1|vm2|local" >&2; exit 1 ;;
esac

if [[ "$WHERE" == vm1 && "$APP" != radar_provider ]] || [[ "$WHERE" == vm2 && "$APP" != fusion_consumer ]]; then
    echo "note: vm1 runs the provider and vm2 the consumer; using $CONFIG anyway" >&2
fi

BIN="$ROOT/build/$APP"
if [[ ! -x "$BIN" ]]; then
    echo "$BIN not found. Build first: ./scripts/build.sh" >&2
    exit 1
fi

export VSOMEIP_CONFIGURATION="$CONFIG"
export VSOMEIP_APPLICATION_NAME="$APP"
echo "starting $APP with $CONFIG"
exec "$BIN" "$@"
