# VirtualBox setup: two ECUs on one Ethernet link

This guide builds the two-VM setup step by step. At the end:

- **VM1 "RadarEcu"** (`192.168.56.10`) runs `radar_provider`
- **VM2 "FusionEcu"** (`192.168.56.11`) runs `fusion_consumer`
- the two VMs talk SOME/IP over a VirtualBox **host-only network**, which behaves like a small Ethernet switch
- your Windows/Linux/macOS host can capture the traffic with Wireshark on the same network

```
 ┌────────────── Host PC (VirtualBox) ───────────────┐
 │                                                    │
 │   VM1 RadarEcu                VM2 FusionEcu        │
 │   ┌──────────────┐            ┌──────────────┐     │
 │   │radar_provider│            │fusion_consumer│    │
 │   │ enp0s3  NAT  │──internet  │ enp0s3  NAT  │──internet (apt, git)
 │   │ enp0s8 .10   │──┐      ┌──│ enp0s8 .11   │     │
 │   └──────────────┘  │      │  └──────────────┘     │
 │                ┌────┴──────┴────┐                  │
 │                │ Host-only net  │◄── Wireshark on the host
 │                │ 192.168.56.0/24│    ("VirtualBox Host-Only Ethernet Adapter")
 │                └────────────────┘                  │
 └────────────────────────────────────────────────────┘
```

Adapter 1 (NAT) is only for internet access (installing packages). All SOME/IP traffic uses adapter 2 (host-only).

Time needed: about 45 minutes, most of it waiting for the Ubuntu installer and the vsomeip build.

---

## 1. What you need

| Item | Version used for testing |
|---|---|
| VirtualBox | 7.x (6.1 works too) |
| Guest OS | Ubuntu Server 24.04 LTS (22.04 also works) |
| Per VM | 2 vCPU, 2 GB RAM, 20 GB disk |
| Host | Any OS that runs VirtualBox. Optional: Wireshark 3.6 or newer |

Download the Ubuntu Server ISO from ubuntu.com. The desktop edition works too; Server is just smaller.

## 2. Create the host-only network (once)

1. VirtualBox → **File → Tools → Network Manager** (older versions: *File → Host Network Manager*).
2. **Host-only Networks** tab → **Create**. VirtualBox usually names it `vboxnet0` (Linux/macOS) or *VirtualBox Host-Only Ethernet Adapter* (Windows).
3. Set:
   - IPv4 address `192.168.56.1`, mask `255.255.255.0`
   - **DHCP server: either setting is fine.** The VMs use static addresses `.10` and `.11`, which sit outside VirtualBox's default DHCP range (`.101`–`.254`).

> If your host-only network uses a different subnet, either change it to 192.168.56.0/24 or change the addresses in `config/*.json`, `scripts/setup_network.sh` and `model/RadarService.arxml` (run `python3 tests/check_consistency.py` afterwards).

## 3. Create VM1 (RadarEcu)

1. **New** → name `RadarEcu`, type Linux, Ubuntu (64-bit). Select the ISO and skip unattended install if you want to choose a user name yourself.
2. 2048 MB RAM, 2 CPUs, 20 GB disk.
3. **Settings → Network**:
   - **Adapter 1:** enabled, *Attached to:* **NAT**
   - **Adapter 2:** enabled, *Attached to:* **Host-only Adapter**, *Name:* the network from step 2
     - *Advanced → Promiscuous Mode:* **Allow VMs**
     - *Advanced → Cable Connected:* checked
4. Start the VM and install Ubuntu. Accept the defaults. Enabling **OpenSSH server** lets you use `ssh` from the host, which is handy for copy/paste.
5. After the first boot, log in and update the system:

```bash
sudo apt update && sudo apt -y upgrade
sudo apt -y install git
```

## 4. Get the project and install dependencies (VM1)

```bash
git clone https://github.com/jamesembeddedsystems02-star/adaptive-autosar-.git
cd adaptive-autosar-

sudo ./scripts/install_deps.sh     # Boost, CMake, tcpdump, builds vsomeip 3.5.11 into /usr/local (~5 min)
./scripts/build.sh                 # builds radar_provider, fusion_consumer and unit_tests
./build/unit_tests                 # should end with "0 failures"
```

## 5. Create VM2 (FusionEcu) by cloning VM1

Cloning saves you from installing Ubuntu and building twice.

1. Shut down VM1: `sudo poweroff`
2. Right-click `RadarEcu` → **Clone…**
   - Name: `FusionEcu`
   - **MAC Address Policy: Generate new MAC addresses for all network adapters** (important)
   - Clone type: **Full clone**
3. Start **VM2** and give it its own host name and machine ID, so the two VMs don't look identical on the network:

```bash
sudo hostnamectl set-hostname fusionecu
sudo rm -f /etc/machine-id && sudo systemd-machine-id-setup
sudo reboot
```

## 6. Configure the SOME/IP link (both VMs)

Find the name of adapter 2. It's usually `enp0s8`; it's the interface **without** a 10.0.2.x address:

```bash
ip -br addr
```

Then run on **VM1**:

```bash
cd ~/adaptive-autosar-
sudo ./scripts/setup_network.sh vm1          # add the interface name if it isn't enp0s8
```

and on **VM2**:

```bash
cd ~/adaptive-autosar-
sudo ./scripts/setup_network.sh vm2
```

The script writes `/etc/netplan/60-someip.yaml`, so the setting survives reboots. It does two things:

- assigns the static address (`.10` or `.11`) to adapter 2
- adds the route `224.0.0.0/4 dev enp0s8`. **This one matters.** Without it, Linux sends the SOME/IP-SD multicast out of the NAT adapter, which holds the default route, and the two VMs never discover each other.

The script ends by printing `ip route get 224.244.224.245`. The output must contain `dev enp0s8`.

Check the link from VM2:

```bash
ping -c 3 192.168.56.10
```

## 7. Run the demo

**VM1:**

```bash
./scripts/run.sh provider vm1
```

**VM2:**

```bash
./scripts/run.sh consumer vm2
```

You should see this on VM2, within about a second:

```
[FUSN] [INFO] RadarService found, instance 0x1
[FUSN] [INFO] ObjectList subscription: kSubscribed
[FUSN] [INFO] Mode notification: ShortRange
[FUSN] [INFO] ObjectList #13: 4 objects, nearest id 3 Pedestrian at 17.9 m / 14.3 deg, v_r -0.78 m/s
[FUSN] [INFO] -> Calibrate(1.5 deg)
[FUSN] [INFO] <- Calibrate: success=1 applied_offset=1.5 deg
[FUSN] [INFO] -> Calibrate(9 deg)
[FUSN] [INFO] <- Calibrate: error OffsetOutOfRange (code 1)
[FUSN] [INFO] -> Mode.Get()
[FUSN] [INFO] <- Mode.Get: ShortRange
[FUSN] [INFO] -> Mode.Set(LongRange)
[FUSN] [INFO] Mode notification: LongRange
[FUSN] [INFO] <- Mode.Set: now LongRange
...
[FUSN] [INFO] stats: events 136 (+50) missed 0 sub kSubscribed calls ok/unavail/timeout 0/0/0
```

Lines tagged `[info]` with a full date come from vsomeip itself (SD state, endpoints). To reduce them, set `"level": "warning"` under `logging` in the JSON file.

Stop either side with **Ctrl+C**.

### Things to try

| Try this | What you should see |
|---|---|
| Ctrl+C the provider on VM1, start it again | VM2 logs `RadarService lost` right away (StopOffer), then `found` and `kSubscribed` again |
| VirtualBox → VM2 → *Devices → Network → Connect Network Adapter 2* (uncheck it), wait 8 s, re-check | `lost` after the SD TTL (~3 s); after reconnecting, rediscovery and resubscription happen automatically |
| `./scripts/run.sh consumer vm2 --call-period-ms 200` while you restart the provider | Calls fail fast with `kServiceNotAvailable` while the service is down, and succeed again afterwards |
| `./scripts/run.sh provider vm1 --cycle-ms 10` | 100 Hz ObjectList, `missed 0` in the consumer stats |
| `./scripts/run.sh consumer vm2 --stress-calls 5000` | Round-trip latency statistics for the Calibrate method |

## 8. Watch it in Wireshark

On the **host**, capture on the VirtualBox host-only adapter. In a VM, you can run `sudo tcpdump -i enp0s8 -w someip.pcap udp` and copy the file out. Then follow [WIRESHARK.md](WIRESHARK.md).

## 9. Single VM instead of two

To try the API without networking, run both apps on one machine:

```bash
./scripts/run.sh provider local     # terminal 1
./scripts/run.sh consumer local     # terminal 2
```

Both apps then talk through vsomeip's local routing (Unix sockets). No SOME/IP packets go on the wire, so Wireshark shows nothing in this mode.

If something doesn't work, see [TROUBLESHOOTING.md](TROUBLESHOOTING.md).
