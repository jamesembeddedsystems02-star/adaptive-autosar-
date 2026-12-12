# Test report

Results of the full validation run on the code in this repository. How to reproduce each step is in [TESTING.md](TESTING.md).

## Environment

| Item | Value |
|---|---|
| OS | Ubuntu 24.04.5 LTS, kernel 6.18 (x86_64, 2 vCPU, 8 GB) |
| Compiler | g++ 13.3.0, C++17, `-Wall -Wextra -Wpedantic` (0 warnings) |
| Build system | CMake 3.28 |
| SOME/IP stack | COVESA vsomeip 3.5.11, Boost 1.83 |
| Network | Two network namespaces + Linux bridge (veth "Ethernet"), same IPs and unmodified VM configs as the VirtualBox setup |
| Capture / dissection | tcpdump, Wireshark/tshark 4.2.2 |

## Summary

| Area | Result |
|---|---|
| Unit tests | **PASS**: 12 test groups, 354 checks, 0 failures |
| Model / config consistency | **PASS**: 47 checks (41 ARXML references resolved, all IDs/ports/addresses/SD timing consistent) |
| Shell scripts (shellcheck) | **PASS**: no warnings |
| Netplan file from `setup_network.sh` | **PASS**: `netplan generate` produces `Address=192.168.56.10/24` and `Route Destination=224.0.0.0/4 Scope=link` |
| Ethernet scenarios | **PASS**: 9 / 9 |
| Soak, 10 min | **PASS**: 59,999 events, 0 missed, 9,806 calls, 0 timeouts, no memory growth |
| AddressSanitizer + UBSan + LeakSanitizer | **PASS**: 0 reports in 6 scenarios |
| ThreadSanitizer (vsomeip also instrumented) | **PASS**: 0 reports in 6 scenarios |
| Wireshark dissection | **PASS**: SD Offer/Find/Subscribe/SubscribeAck, Request/Response/Error, Notifications all decode correctly |

## Ethernet scenarios

`sudo tests/run_scenarios.sh`, release build:

| Scenario | Result | Details |
|---|---|---|
| smoke | PASS | 220 events, **0 missed**, walkthrough OK (Calibrate ok + OffsetOutOfRange error, Mode get, Mode set ×2 with notifications) |
| consumer_first | PASS | Provider started 6 s after the consumer; discovered and fully exercised (190 events) |
| provider_restart | PASS | SIGTERM → StopOffer: loss seen in **0.1 s**; rediscovered and re-subscribed; 156 calls ok, 15 failed fast with `kServiceNotAvailable`, **0 timeouts** |
| provider_crash | PASS | SIGKILL: loss seen in **0.1 s** (see note 1); recovered; 155 ok / 16 unavailable / 0 timeouts |
| provider_hang | PASS | SIGSTOP ~8 s, no consumer traffic: loss detected by **SD TTL expiry after 2.1 s** (TTL 3 s); recovered after SIGCONT |
| cable_pull | PASS | Consumer's link down ~8 s: loss detected after **3.1 s** (TTL); rediscovered and re-subscribed after link up; 127 ok / 31 unavailable / 1 timeout (the call in flight when the cable went) |
| packet_loss | PASS | 10 % inbound UDP drop on both nodes: service stays usable; measured event loss **10.3 %** (matches injected rate); 39 calls ok / 9 timeouts (~19 % round-trip loss expected for UDP request + response); walkthrough reported one lost call, which is expected without retries |
| stress | PASS | 5,000 back-to-back Calibrate calls in 0.82 s, **0 failures**; latency min 86 µs, avg 164 µs, p50 156 µs, p99 284 µs, max 874 µs |
| high_rate | PASS | ObjectList at 200 Hz for 25 s: 4,987 events, **0 missed** |

### Soak

`sudo SOAK_S=600 tests/run_scenarios.sh soak`: ObjectList at 100 Hz plus one Calibrate call every 50 ms, for 600 s.

| Metric | Value |
|---|---|
| Events received | 59,999 |
| Events missed (cycle-counter gaps) | 0 |
| Method calls ok / timeout | 9,806 / 0 |
| Subscription state | `kSubscribed` throughout |
| Provider RSS | 8,516 kB at start → 8,560 kB at 590 s (**+16 kB** after the 60 s warm-up) |
| Consumer RSS | 8,528 kB at start → 8,544 kB at 590 s (**+0 kB** after the 60 s warm-up) |

The soak ran on the build just before two robustness changes: unregistering method handlers on `StopOfferService()`, and not bursting to catch up after a provider pause. Neither touches the steady-state path the soak measures. All other results above are from the final code.

## Sanitizers

| Build | Scenarios | Reports |
|---|---|---|
| `-fsanitize=address,undefined` (+ LeakSanitizer at exit) | smoke, provider_restart, provider_crash, provider_hang, cable_pull, stress | 0 |
| `-fsanitize=thread`, vsomeip rebuilt with `-fsanitize=thread` | smoke, provider_restart, provider_crash, provider_hang, cable_pull, stress | 0 |

## Findings and fixes made during validation

1. **Crash detection was faster than the SD TTL.** After SIGKILL, the consumer's next UDP request got an ICMP "port unreachable" from the still-running OS. vsomeip treats that as a lost connection and marks the service unavailable within about 0.1 s. A frozen process or a dead ECU sends no ICMP, so the `provider_hang` and `cable_pull` scenarios were added to cover detection that relies on the TTL alone (2–3 s, bounded by the 3 s TTL).
2. **Method round trip was about 10 ms by default.** vsomeip's nPDU batching (2 ms debounce + 5 ms max retention per direction) delayed every request and response. Setting `npdu-default-timings` to 0 in both VM configs cut the round trip to about 0.16 ms on this link. For a production network, tune these values per message instead.
3. **ThreadSanitizer false positives against an uninstrumented vsomeip.** With the stock vsomeip, TSan reported races at points where a vsomeip-owned message or endpoint was freed. It couldn't see vsomeip's internal synchronization. After rebuilding vsomeip with TSan, the same scenarios report zero races. TESTING.md documents the procedure.
4. **Skeleton method handlers stayed registered after `StopOfferService()`.** They are now unregistered, so a late request can never reach a destroyed skeleton.
5. **Provider burst after a pause.** After a SIGSTOP/SIGCONT (or a paused VM), the provider sent all missed cycles back-to-back. The cycle loop now resynchronizes instead.
6. **Consistency checker false alarms.** Its first version flagged the field-notifier eventgroup reference (the XML tag is the role name `NOTIFIER`, while the meta-class is `SOMEIP-EVENT-DEPLOYMENT`) and couldn't parse an enum constant. The checker was fixed; the ARXML and headers were already correct.

## Not covered here

- Real VirtualBox networking between two VMs was not run in this environment. The namespace and bridge topology uses the same kernel network stack, the same IP addresses and the unmodified VM configs, so the VM setup differs only in the virtual NIC. The checks in [TESTING.md → Testing on the real VirtualBox VMs](TESTING.md#testing-on-the-real-virtualbox-vms) repeat the key cases there.
- The ARXML has not been validated against the official AUTOSAR XSD (not redistributable); see the note at the top of `model/RadarService.arxml`.
- TCP transport, SOME/IP-TP, E2E and security are not part of this demo.
