# Watching SOME/IP in Wireshark

## Where to capture

| Option | How |
|---|---|
| On the host (easiest) | Start Wireshark on the host and capture on the VirtualBox host-only adapter (`vboxnet0` on Linux/macOS, *VirtualBox Host-Only Ethernet Adapter* on Windows). Both VMs' traffic passes through it. |
| Inside a VM | `sudo tcpdump -i enp0s8 -w ~/someip.pcap udp`, stop with Ctrl+C, copy the file to the host (`scp`) and open it. |
| No VMs at all | `sudo tests/run_scenarios.sh smoke` writes `build/test-results/smoke/capture.pcap`. |

## Make Wireshark decode SOME/IP

Wireshark ships SOME/IP and SOME/IP-SD dissectors, but it doesn't know which UDP ports to use them on, so at first everything shows as plain `UDP`. Pick one of these:

1. **Port preference (recommended).** *Edit → Preferences → Protocols → SOME/IP → SOME/IP UDP Ports:* `30490,30509`
2. **Heuristic.** *Analyze → Enabled Protocols*, search for `someip`, tick **someip_udp_heur**.
3. **Decode As.** Right-click a packet → *Decode As…* → UDP port 30490 → SOME/IP, and the same for 30509.

The same options in tshark:

```bash
tshark -r capture.pcap -o "someip.ports.udp:30490,30509"
tshark -r capture.pcap --enable-heuristic someip_udp_heur
```

## Useful display filters

| Filter | Shows |
|---|---|
| `someipsd` | Service Discovery only (Offer, Find, Subscribe, SubscribeAck, StopOffer) |
| `someip.serviceid == 0x4001` | Everything for RadarService |
| `someip.methodid == 0x8001` | ObjectList notifications |
| `someip.methodid == 0x8002` | Mode field notifications |
| `someip.methodid == 0x0001` | Calibrate requests and responses |
| `someip.messagetype == 0x81` | ERROR messages (the OffsetOutOfRange case) |
| `someip.messagetype == 0x00 \|\| someip.messagetype == 0x80` | Requests and responses |
| `someipsd.entry.ttl == 0` | StopOffer / StopSubscribe (TTL 0) |

## What a normal run looks like

From the captured test run (`tests/run_scenarios.sh smoke`):

```
 No.  Time      Source         Destination      Protocol    Info
 1    0.000     192.168.56.10  224.244.224.245  SOME/IP-SD  [Offer]          ← initial wait phase
 2    0.200     192.168.56.10  224.244.224.245  SOME/IP-SD  [Offer]          ← repetition 1 (200 ms)
 3    0.600     192.168.56.10  224.244.224.245  SOME/IP-SD  [Offer]          ← repetition 2 (400 ms)
 4    1.033     192.168.56.11  224.244.224.245  SOME/IP-SD  [Find]           ← consumer starts
 5    1.033     192.168.56.10  192.168.56.11    SOME/IP-SD  [Offer]          ← unicast answer to Find
 6    1.036     192.168.56.11  192.168.56.10    SOME/IP-SD  [Subscribe]      ← eventgroups 0x0001 and 0x0002
 7    1.036     192.168.56.10  192.168.56.11    SOME/IP-SD  [SubscribeAck]
 8    1.036     192.168.56.10  192.168.56.11    SOME/IP     0x4001 0x8002 Notification  (Mode initial value)
 9    1.13x     192.168.56.10  192.168.56.11    SOME/IP     0x4001 0x8001 Notification  (ObjectList, every 100 ms)
 ...
 27            192.168.56.11  192.168.56.10    SOME/IP     0x4001 0x0001 Request   Calibrate(1.5)
 28            192.168.56.10  192.168.56.11    SOME/IP     0x4001 0x0001 Response
 29            192.168.56.11  192.168.56.10    SOME/IP     0x4001 0x0001 Request   Calibrate(9.0)
 30            192.168.56.10  192.168.56.11    SOME/IP     0x4001 0x0001 Error     Return Code 0x01 (E_NOT_OK)
 31            192.168.56.11  192.168.56.10    SOME/IP     0x4001 0x0002 Request   Mode.Get
 33            192.168.56.11  192.168.56.10    SOME/IP     0x4001 0x0003 Request   Mode.Set(LongRange)
```

Message counts over that 22-second run:

| Service.Method | Type | Count | SOME/IP length |
|---|---|---|---|
| 0x4001.0x8001 ObjectList | Notification (0x02) | 214 | 100 bytes with 4 objects (8 header + 16 + 4×19) |
| 0x4001.0x8002 Mode | Notification (0x02) | 3 | 9 |
| 0x4001.0x0001 Calibrate | Request (0x00) | 2 | 12 |
| 0x4001.0x0001 Calibrate | Response (0x80) | 1 | 13 |
| 0x4001.0x0001 Calibrate | Error (0x81) | 1 | 20 |
| 0x4001.0x0002 Mode getter | Request / Response | 1 / 1 | 8 / 9 |
| 0x4001.0x0003 Mode setter | Request / Response | 2 / 2 | 9 / 9 |

The SOME/IP *Length* field counts from Request ID onwards: 8 bytes of header (Request ID, protocol version, interface version, message type, return code) plus the payload.

The Calibrate error, dissected:

```
SOME/IP Protocol (Service ID: 0x4001, Method ID: 0x0001, Length: 20)
    Client ID: 0x2001                       ← fusion_consumer's vsomeip client ID (config/vm2_*.json)
    Session ID: 0x0002
    Interface Version: 0x01
    Message Type: 0x81 (Error)
    Return Code: 0x01 (Not Ok)
    Payload: 8000000000004001 00000001      ← RadarErrorDomain | OffsetOutOfRange
```

## Things worth watching

- **Provider restart (Ctrl+C):** an Offer entry with **TTL 0** (StopOffer) appears, and after the restart the Offer phases begin again with a new reboot flag. The consumer re-subscribes right away.
- **Cable pull:** offers stop arriving. The consumer drops the service after the 3 s TTL and sends nothing until it sees the next Offer.
- **Find vs Offer:** start the consumer before the provider. You'll see the consumer's Find messages repeat until the provider's first Offer.
