# Troubleshooting

## The consumer keeps printing "waiting for RadarService..."

Work through these in order. Nearly every case is the first or second item.

1. **Multicast route missing.** On both VMs, `ip route get 224.244.224.245` must say `dev enp0s8`. If it shows the NAT interface (`enp0s3`), SD multicast leaves through the wrong adapter. Fix: `sudo ./scripts/setup_network.sh vm1` (or `vm2`), or temporarily `sudo ip route add 224.0.0.0/4 dev enp0s8`.
2. **IP addresses don't match the config.** `ip -br addr show enp0s8` must show `192.168.56.10` on VM1 and `.11` on VM2, matching `"unicast"` in the JSON file used. vsomeip binds to that address; if it doesn't exist on the machine, nothing is sent.
3. **Wrong config file.** Run through `./scripts/run.sh provider vm1` / `./scripts/run.sh consumer vm2`, which set `VSOMEIP_CONFIGURATION` for you.
4. **The VMs can't reach each other.** `ping 192.168.56.10` from VM2. If ping fails, check that both VMs' adapter 2 is attached to the *same* host-only network and that *Cable Connected* is ticked.
5. **Multicast blocked.** Set *Promiscuous Mode: Allow VMs* on adapter 2 of both VMs (VM powered off). On some hosts, VirtualBox host-only networking only passes multicast between VMs with this set.
6. **Firewall.** Ubuntu's `ufw` is off by default. If you enabled it: `sudo ufw allow 30490/udp && sudo ufw allow 30509/udp`.
7. **Cloned VM with an identical identity.** After cloning, both VMs must have different MAC addresses (clone option *Generate new MAC addresses*) and different IPs.

To see what's actually on the wire, run `sudo tcpdump -ni enp0s8 udp port 30490` on VM2. You should see an Offer from 192.168.56.10 every second.

## "vsomeip init failed for application ..."

The application name isn't in the JSON config, or `VSOMEIP_CONFIGURATION` points to a file that doesn't exist. The name comes from `VSOMEIP_APPLICATION_NAME` (set by `run.sh`) or, failing that, from the process name, and must appear under `"applications"`.

## "not registered with the routing manager after 5 s"

Each VM config makes its own application the routing manager (`"routing": "radar_provider"` / `"fusion_consumer"`), so this shouldn't happen. It does happen in **local mode** if you start the consumer before the provider, because the provider is the routing manager there. Start the provider first, or just wait: the consumer registers as soon as the provider is up.

## Local mode prints "SOME/IP eventgroups require SD to be enabled!"

vsomeip logs this when a subscription ends and Service Discovery is disabled, which is how `config/local.json` is set up. It's harmless: local communication doesn't use SD.

## Permission errors on /tmp/vsomeip-* or /dev/shm

vsomeip creates Unix sockets and a shared-memory segment named after the `"network"` setting (`vsomeip_vm1`, `vsomeip_vm2`, `vsomeip_local`). If you ran once with `sudo` and later without it, delete the root-owned leftovers: `sudo rm -rf /tmp/vsomeip_* /dev/shm/vsomeip_*`.

## Method calls time out under packet loss

Methods use UDP and SOME/IP has no retransmission of its own, so a lost request or response becomes a timeout (2 s in the demo). This is expected. The `packet_loss` test scenario shows it on purpose. For calls that must arrive, configure the method for TCP (`"reliable"` port in the JSON plus `create_request(true)`), or add retries at the application level.

## The interface isn't called enp0s8

Use whatever name `ip -br link` shows for the second adapter and pass it to the script: `sudo ./scripts/setup_network.sh vm1 enp0s9`. vsomeip itself doesn't care about the name, only the IP address.

## Building vsomeip fails

- Missing Boost: `sudo apt install libboost-system-dev libboost-thread-dev libboost-filesystem-dev`.
- Very new Boost (1.87+) removed APIs that older vsomeip releases used. `install_deps.sh` pins vsomeip 3.5.11, which builds with Ubuntu 22.04's and 24.04's Boost. On other distributions, set `VSOMEIP_VERSION` to a newer tag.
- After installing, `sudo ldconfig` so that `/usr/local/lib` is found (the script does this).
