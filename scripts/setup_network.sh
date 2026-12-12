#!/usr/bin/env bash
# Configures the SOME/IP Ethernet link on a VirtualBox Ubuntu VM.
#
#   sudo ./scripts/setup_network.sh vm1            # radar_provider  -> 192.168.56.10
#   sudo ./scripts/setup_network.sh vm2            # fusion_consumer -> 192.168.56.11
#   sudo ./scripts/setup_network.sh vm1 enp0s9     # if adapter 2 has another name
#
# What it does (persistently, via netplan):
#   - static IPv4 address on the host-only adapter (adapter 2, usually enp0s8)
#   - a multicast route 224.0.0.0/4 on that adapter, so SOME/IP-SD offers
#     (224.244.224.245:30490) leave through the SOME/IP link and not through
#     the NAT adapter that holds the default route
set -euo pipefail

ROLE="${1:-}"
IFACE="${2:-enp0s8}"

case "$ROLE" in
    vm1) ADDR="192.168.56.10" ;;
    vm2) ADDR="192.168.56.11" ;;
    *) echo "usage: sudo $0 vm1|vm2 [interface]" >&2; exit 1 ;;
esac

if [[ $EUID -ne 0 ]]; then
    echo "run with sudo" >&2
    exit 1
fi

if ! ip link show "$IFACE" >/dev/null 2>&1; then
    echo "interface '$IFACE' not found. Available interfaces:" >&2
    ip -br link >&2
    echo "pass the host-only adapter name as the second argument" >&2
    exit 1
fi

NETPLAN_FILE=/etc/netplan/60-someip.yaml
cat > "$NETPLAN_FILE" <<EOF
# Written by adaptive-autosar scripts/setup_network.sh ($ROLE)
network:
  version: 2
  ethernets:
    $IFACE:
      dhcp4: false
      addresses: [$ADDR/24]
      routes:
        - to: 224.0.0.0/4
          scope: link
EOF
chmod 600 "$NETPLAN_FILE"
netplan apply

# netplan apply can take a moment to bring the link up
for _ in $(seq 1 20); do
    ip -4 addr show "$IFACE" | grep -q "$ADDR" && break
    sleep 0.5
done

echo
echo "== $ROLE configured =="
ip -4 -br addr show "$IFACE"
ip route show 224.0.0.0/4
echo
echo "multicast route check (should say 'dev $IFACE'):"
ip route get 224.244.224.245
