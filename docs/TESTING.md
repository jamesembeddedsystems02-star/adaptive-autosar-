# Testing

Four levels, from fastest to longest. All of them run on a single Ubuntu machine or VM. The network tests use Linux network namespaces to build the same two-node topology as the VirtualBox setup, so no second VM is needed.

| Level | Command | Time | Needs root |
|---|---|---|---|
| Unit tests | `./build/unit_tests` (or `ctest --test-dir build`) | < 1 s | no |
| Model and config consistency | `python3 tests/check_consistency.py` | < 1 s | no |
| Ethernet scenarios | `sudo tests/run_scenarios.sh` | ~5 min | yes |
| Soak (stability) | `sudo SOAK_S=600 tests/run_scenarios.sh soak` | `SOAK_S` + 10 s | yes |

Results of the last full run: [TEST_REPORT.md](TEST_REPORT.md).

## 1. Unit tests: `tests/unit/test_main.cpp`

No network and no extra framework, so they build on a bare VM. They cover:

- SOME/IP serialization: big-endian integers, IEEE 754 float32, bool, dynamic arrays with a 32-bit **byte** length field, empty arrays
- rejection of malformed input: truncated data, array lengths beyond the buffer, lengths that aren't a multiple of the element size, trailing bytes, out-of-range enum values
- `ObjectList` round trip and exact wire size (`16 + 19·n`) for 0, 1, 6 and 64 objects
- `RadarMode` and `Calibrate` argument (de)serialization
- `ara::core::Result`, `Future`, `Promise` semantics, including error propagation and `ValueOrThrow`
- the instance manifest (InstanceSpecifier → instance ID) and the SOME/IP ID conventions (event IDs have bit 15 set)

## 2. Consistency check: `tests/check_consistency.py`

Validates that the three places describing the deployment agree:

- `model/RadarService.arxml` is well-formed, and every one of its references resolves to an element of the declared `DEST` type
- service, method, event, eventgroup and instance IDs, the version, the application error domain and code all match `gen/include/radar/*.h`
- IP addresses, UDP port, SD multicast address, TTL, cyclic offer delay and repetition settings match `config/*.json`
- both nodes use identical SD settings and distinct `network` names

Run it after you change any ID, address or SD timing.

## 3. Ethernet scenarios: `tests/run_scenarios.sh`

Topology, matching VirtualBox:

```
 ns someip_vm1                 ns someip_sw                ns someip_vm2
 radar_provider                bridge br0                  fusion_consumer
 enp0s8 192.168.56.10 ──veth── p1      p2 ──veth── enp0s8 192.168.56.11
```

Both applications run with the **unmodified** `config/vm1_*.json` and `config/vm2_*.json`. Each scenario writes its logs and a `capture.pcap` into `build/test-results/<scenario>/`, plus a `summary.md` table at the end.

| Scenario | What happens | Pass criteria |
|---|---|---|
| `smoke` | Normal run, 22 s | Walkthrough OK (2× Calibrate incl. error, Mode get/set), events received, **0 missed** |
| `consumer_first` | Consumer starts, provider follows 6 s later | Consumer finds the service and completes everything |
| `provider_restart` | Provider gets SIGTERM after 14 s, restarts 3 s later; consumer calls Calibrate every 200 ms throughout | Service lost and found again, subscription back to `kSubscribed`, events flowing at the end, calls fail fast (`kServiceNotAvailable`) while it's down |
| `provider_crash` | Same, but SIGKILL (no StopOffer) | Same criteria |
| `provider_hang` | Provider frozen with SIGSTOP for ~8 s, no traffic from the consumer; then SIGCONT | Loss detected **only** through SD TTL expiry (< 3 s), automatic recovery |
| `cable_pull` | Consumer's switch port down for ~8 s (the VM sees carrier loss, like unticking *Cable Connected*) | Loss detected, rediscovery and resubscription after link up |
| `packet_loss` | 10 % random drop of all inbound UDP on both nodes for 30 s | Keeps working: service found, events flowing, measured loss close to the injected rate, no crash |
| `stress` | 5,000 back-to-back Calibrate calls | 0 failures; reports min/avg/p50/p99/max latency |
| `high_rate` | ObjectList every 5 ms (200 Hz) for 25 s | > 3,000 events, ≤ 0.1 % missed |
| `soak` (not in default set) | 100 Hz events + 20 calls/s for `SOAK_S` seconds (default 300), RSS sampled every 10 s | 0 call timeouts, ≤ 0.1 % missed, RSS growth after a 60 s warm-up < 2 MB per process |

Run a subset by naming scenarios: `sudo tests/run_scenarios.sh smoke stress`.

### How the consumer reports results

`fusion_consumer` prints a statistics line every `--stats-period` seconds and, at the end, a machine-readable line:

```
RESULT pass=1 walkthrough=ok events=219 missed=0 mode_notifications=3 found=1 lost=0 calls_ok=0 calls_unavailable=0 calls_timeout=0 calls_other_error=0 stress_failures=0
```

`missed` counts gaps in the provider's `cycle_counter`, which makes it a direct measure of lost notifications.

## 4. Sanitizer builds

```bash
# AddressSanitizer + UndefinedBehaviorSanitizer (+ LeakSanitizer)
cmake -S . -B build-asan -DSANITIZE=address,undefined -DCMAKE_BUILD_TYPE=Debug
cmake --build build-asan -j
sudo BUILD_DIR=build-asan tests/run_scenarios.sh smoke provider_restart provider_crash cable_pull stress
```

The scenario runner fails a scenario if any sanitizer report appears in its logs.

**ThreadSanitizer needs vsomeip built with TSan too.** Otherwise TSan can't see the synchronization inside vsomeip (shared_ptr reference counts, internal mutexes) and reports false races wherever a vsomeip-owned message is freed. To get a meaningful result:

```bash
# 1. vsomeip with TSan into its own prefix
cmake -S /opt/vsomeip-build -B /opt/vsomeip-build/build-tsan -DCMAKE_BUILD_TYPE=RelWithDebInfo \
      -DCMAKE_INSTALL_PREFIX=/opt/vsomeip-tsan \
      -DCMAKE_CXX_FLAGS="-fsanitize=thread" -DCMAKE_SHARED_LINKER_FLAGS="-fsanitize=thread"
cmake --build /opt/vsomeip-build/build-tsan -j && sudo cmake --install /opt/vsomeip-build/build-tsan

# 2. the demo against it
cmake -S . -B build-tsan -DSANITIZE=thread -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH=/opt/vsomeip-tsan
cmake --build build-tsan -j
sudo LD_LIBRARY_PATH=/opt/vsomeip-tsan/lib BUILD_DIR=build-tsan tests/run_scenarios.sh smoke provider_restart provider_crash cable_pull stress
```

## Testing on the real VirtualBox VMs

The same checks work by hand on the two VMs:

```bash
# VM1
./scripts/run.sh provider vm1
# VM2: walkthrough + 30 s run, exit code 0 = pass
./scripts/run.sh consumer vm2 --duration 30; echo "exit code $?"
# VM2: latency
./scripts/run.sh consumer vm2 --stress-calls 5000 --duration 60
```

For failure cases, restart the provider (Ctrl+C) or toggle *Devices → Network → Connect Network Adapter 2* on VM2 while the consumer runs with `--call-period-ms 200 --stats-period 2`.
