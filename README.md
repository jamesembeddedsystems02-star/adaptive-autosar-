# Adaptive AUTOSAR over Ethernet: SOME/IP Radar Demo (C++17)

Two Adaptive AUTOSAR style applications that talk **SOME/IP over Ethernet**, built to run on two Ubuntu VMs in VirtualBox (or on one machine for a quick try).

- **`radar_provider`** (VM1, `192.168.56.10`) offers `RadarService`. It sends simulated radar detections as an **event**, accepts a **method** call to calibrate the azimuth, and exposes the radar mode as a **field** (get / set / notify).
- **`fusion_consumer`** (VM2, `192.168.56.11`) finds the service through **SOME/IP Service Discovery**, subscribes, and exercises every communication pattern, including an ApApplicationError.

The applications use an `ara::com`-style API (proxy/skeleton, `FindService`, `Subscribe`, `GetNewSamples`, `Future`/`Result`) on top of the open-source **[COVESA vsomeip](https://github.com/COVESA/vsomeip)** SOME/IP stack. Everything you can see in Wireshark is real SOME/IP and SOME/IP-SD.

```
 VM1 RadarEcu 192.168.56.10                         VM2 FusionEcu 192.168.56.11
┌────────────────────────────┐   SOME/IP-SD Offer   ┌────────────────────────────┐
│ radar_provider             │ ───────────────────► │ fusion_consumer            │
│  RadarServiceSkeleton      │ ◄─── Subscribe ───── │  RadarServiceProxy         │
│                            │ ── ObjectList 10 Hz ►│                            │
│  event  ObjectList  0x8001 │ ◄── Calibrate(1.5) ─ │  events.ObjectList         │
│  method Calibrate   0x0001 │ ──── Response ─────► │  methods.Calibrate()       │
│  field  Mode   0x0002/3/8002 ◄── Mode.Set(...) ── │  fields.Mode.Get/Set       │
└──────────── vsomeip ───────┘                      └──────── vsomeip ───────────┘
              └──────── VirtualBox host-only network (Ethernet) ────────┘
```

## Quick start

### On one Ubuntu machine (5 minutes)

```bash
git clone https://github.com/jamesembeddedsystems02-star/adaptive-autosar-.git
cd adaptive-autosar-
sudo ./scripts/install_deps.sh        # Boost, CMake, vsomeip 3.5.11 -> /usr/local
./scripts/build.sh                    # C++17 build: radar_provider, fusion_consumer, unit_tests

./scripts/run.sh provider local       # terminal 1
./scripts/run.sh consumer local       # terminal 2
```

### Over Ethernet between two VirtualBox VMs

Full walkthrough: **[docs/VIRTUALBOX_SETUP.md](docs/VIRTUALBOX_SETUP.md)**. In short:

1. Two Ubuntu 24.04 VMs. Adapter 1 = NAT (internet), adapter 2 = host-only network `192.168.56.0/24`.
2. On both: `sudo ./scripts/install_deps.sh && ./scripts/build.sh`
3. VM1: `sudo ./scripts/setup_network.sh vm1`, VM2: `sudo ./scripts/setup_network.sh vm2` (static IP + multicast route)
4. VM1: `./scripts/run.sh provider vm1`, VM2: `./scripts/run.sh consumer vm2`

### Without VirtualBox, but still over Ethernet

```bash
sudo tests/run_scenarios.sh smoke     # two network namespaces + a bridge, same IPs and configs as the VMs
```

## What the consumer does

```
[FUSN] RadarService found, instance 0x1                       <- SOME/IP-SD
[FUSN] ObjectList subscription: kSubscribed
[FUSN] Mode notification: ShortRange                          <- initial field value
[FUSN] ObjectList #13: 4 objects, nearest id 3 Pedestrian at 17.9 m / 14.3 deg
[FUSN] -> Calibrate(1.5 deg)
[FUSN] <- Calibrate: success=1 applied_offset=1.5 deg
[FUSN] -> Calibrate(9 deg)
[FUSN] <- Calibrate: error OffsetOutOfRange (code 1)          <- SOME/IP ERROR message, E_NOT_OK
[FUSN] -> Mode.Get()
[FUSN] <- Mode.Get: ShortRange
[FUSN] -> Mode.Set(LongRange)
[FUSN] Mode notification: LongRange                           <- field notifier
[FUSN] <- Mode.Set: now LongRange
[FUSN] stats: events 136 (+50) missed 0 sub kSubscribed calls ok/unavail/timeout 0/0/0
```

Restart the provider or pull VM2's virtual cable while it runs, and the consumer reports the loss, rediscovers the service and re-subscribes automatically.

## Repository layout

| Path | Contents |
|---|---|
| `apps/radar_provider/` | Provider executable: skeleton implementation, scene simulator |
| `apps/fusion_consumer/` | Consumer executable: FindService, subscriptions, method/field walkthrough, test options |
| `gen/` | Generated-style code for `RadarService`: data types, SOME/IP serializers, IDs, proxy, skeleton |
| `ara/` | Minimal `ara::core` / `ara::com` / `ara::log` API and the SOME/IP binding on vsomeip |
| `model/RadarService.arxml` | AUTOSAR model: data types, ServiceInterface, SOME/IP deployment, instances, machines |
| `config/` | vsomeip configurations: `vm1_radar_provider.json`, `vm2_fusion_consumer.json`, `local.json` |
| `scripts/` | `install_deps.sh`, `build.sh`, `setup_network.sh`, `run.sh` |
| `tests/` | Unit tests, ARXML/config consistency check, Ethernet scenario runner |
| `docs/` | Setup, architecture, Wireshark, testing, troubleshooting, test report |

## Documentation

| Document | Read it for |
|---|---|
| [VIRTUALBOX_SETUP.md](docs/VIRTUALBOX_SETUP.md) | Step-by-step VM creation, networking, running, things to try |
| [ARCHITECTURE.md](docs/ARCHITECTURE.md) | Layers, AUTOSAR concept mapping, SOME/IP IDs, wire format, message flow, threading, simplifications |
| [WIRESHARK.md](docs/WIRESHARK.md) | Capturing and decoding SOME/IP / SOME/IP-SD, filters, annotated trace |
| [TESTING.md](docs/TESTING.md) | Unit tests, consistency check, 10 Ethernet scenarios, sanitizers, soak |
| [TEST_REPORT.md](docs/TEST_REPORT.md) | Results of the last full validation run |
| [TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md) | Service not found, multicast routes, config errors, timeouts |

## Validation summary

All on Ubuntu 24.04, g++ 13.3, vsomeip 3.5.11. Details in [TEST_REPORT.md](docs/TEST_REPORT.md).

- 354 unit-test checks and 47 model/config consistency checks pass
- 9 Ethernet scenarios pass: normal run, consumer-first, provider restart, crash, hang (TTL detection), cable pull, 10 % packet loss, 5,000-call stress (~0.16 ms round trip), 200 Hz events with 0 missed
- 10-minute soak at 100 Hz: no lost events, no call timeouts, flat memory
- AddressSanitizer + UBSan + LeakSanitizer clean; ThreadSanitizer clean, with vsomeip itself instrumented

## Requirements

- Ubuntu 22.04 or 24.04 (other Linux distributions work if you install the equivalents)
- CMake ≥ 3.16, a C++17 compiler (g++ 9+ or clang 10+)
- Boost system/thread/filesystem (for vsomeip)
- vsomeip 3.4 or newer (`scripts/install_deps.sh` builds 3.5.11)

## Scope

This is a learning and prototyping project. It shows how an Adaptive application, its generated proxy/skeleton and a SOME/IP binding fit together on a real network. It is **not** a certified AUTOSAR stack: code generation, manifests, E2E protection, security, Execution Management and the other functional clusters are simplified or left out (see the table in [ARCHITECTURE.md](docs/ARCHITECTURE.md#deliberate-simplifications)). vsomeip is licensed under MPL-2.0 and is downloaded and built separately; it is not part of this repository.

## Related projects

- [AraConfig — Adaptive AUTOSAR ARXML Configuration Toolchain](https://github.com/jamesembeddedsystems02-star/adaptive-autosar-tool-)
- [Jetson Nano Simulator Online: JetSim](https://github.com/jamesembeddedsystems02-star/jetson-nano-virtual-Simulator-)
