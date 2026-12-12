# Architecture

## Layers

```
┌──────────────────────────────┐        ┌──────────────────────────────┐
│ apps/radar_provider          │        │ apps/fusion_consumer         │  application code
│  RadarServiceImpl            │        │  FindService / Subscribe /   │  (uses only ara:: and radar::)
│  : RadarServiceSkeleton      │        │  GetNewSamples / methods     │
├──────────────────────────────┤        ├──────────────────────────────┤
│ gen/  radar::skeleton::      │        │ gen/  radar::proxy::         │  "generated" from the model:
│       RadarServiceSkeleton   │        │       RadarServiceProxy      │  types, IDs, serializers,
│       types + serialization  │        │       types + serialization  │  proxy & skeleton
├──────────────────────────────┤        ├──────────────────────────────┤
│ ara/  ara::core  ara::com    │        │ ara/  ara::core  ara::com    │  minimal ara API shim
│       ara::log   SOME/IP     │        │       ara::log   SOME/IP     │  + network binding
│       Binding                │        │       Binding                │
├──────────────────────────────┤        ├──────────────────────────────┤
│ vsomeip 3.5 (COVESA)         │        │ vsomeip 3.5 (COVESA)         │  SOME/IP + SOME/IP-SD stack
│ routing manager "vm1"        │        │ routing manager "vm2"        │
└──────────────┬───────────────┘        └───────────────┬──────────────┘
               │ UDP 30509 (methods, events)            │
               │ UDP 30490 + 224.244.224.245 (SD)       │
               └──────────── Ethernet (enp0s8) ─────────┘
```

The split matches a production Adaptive AUTOSAR stack. The application sees only `ara::com`. Generated code turns the ServiceInterface into C++ types plus proxy/skeleton classes. The network binding maps those onto SOME/IP. Changing the binding (for example to DDS or IPC) would not touch the applications.

## What maps to what

| AUTOSAR concept | Where it is here | Notes |
|---|---|---|
| ServiceInterface `RadarService` | `model/RadarService.arxml`, `gen/include/radar/*` | 1 event, 1 method, 1 field |
| `ara::core::Initialize()` | `ara/src/core.cpp` | Starts the vsomeip application. The name comes from `VSOMEIP_APPLICATION_NAME` or the process name (normally from the Execution Manifest) |
| `ara::core::InstanceSpecifier` | `ara/include/ara/core/instance_specifier.h` | Resolved to a SOME/IP instance ID by the generated `ResolveInstance()` (stands in for the Service Instance Manifest) |
| `ara::core::Result` / `Future` / `Promise` | `ara/include/ara/core/*.h` | `Future<T>` carries `Result<T>`, so ApApplicationErrors travel through it |
| `ara::com` skeleton | `radar::skeleton::RadarServiceSkeleton` | `OfferService()`, pure virtual `Calibrate()`, `events.ObjectList.Send()`, `fields.Mode.Update()` / `RegisterSetHandler()` |
| `ara::com` proxy | `radar::proxy::RadarServiceProxy` | `StartFindService()`, `events.ObjectList.Subscribe()` / `SetReceiveHandler()` / `GetNewSamples()`, `methods.Calibrate()`, `fields.Mode.Get()` / `Set()` |
| SubscriptionState | `ara::com::SubscriptionState` | `kSubscriptionPending` while the provider is gone; vsomeip re-subscribes when it returns |
| ApApplicationError | `radar::RadarErrc::kOffsetOutOfRange` | Sent as a SOME/IP ERROR message (type 0x81, return code E_NOT_OK). Payload = 8-byte domain ID + 4-byte code |
| SOME/IP deployment | `gen/include/radar/radar_service_deployment.h` | IDs below |
| Network endpoints, SD timing | `config/vm1_*.json`, `config/vm2_*.json` | vsomeip's equivalent of the machine and service instance manifests |

## SOME/IP deployment

| Element | ID | Transport | Eventgroup |
|---|---|---|---|
| Service `RadarService` | `0x4001`, instance `0x0001`, version 1.0 | UDP 30509 on 192.168.56.10 | |
| Event `ObjectList` | `0x8001` | UDP | `0x0001` |
| Method `Calibrate` | `0x0001` | UDP | |
| Field `Mode` getter | `0x0002` | UDP | |
| Field `Mode` setter | `0x0003` | UDP | |
| Field `Mode` notifier | `0x8002` | UDP | `0x0002` |
| Service Discovery | | UDP 30490, multicast 224.244.224.245 | |

SD timing: initial delay 10–100 ms, 3 repetitions from 200 ms, cyclic offer every 1000 ms, **TTL 3 s**. The TTL bounds how long a consumer takes to notice a provider that disappeared without sending StopOffer (crash, power loss, cable pull).

## Data on the wire

All values are big endian, per the SOME/IP serialization rules.

**ObjectList** (event 0x8001): `16 + 19 × n` bytes

```
offset  size  field
0       4     cycle_counter       uint32
4       8     timestamp_ns        uint64
12      4     length of objects   uint32, in BYTES (n × 19)
16      19×n  objects[n]:
                id                uint16
                object_class      uint8   (0 Unknown, 1 Car, 2 Truck, 3 Pedestrian, 4 Cyclist)
                range_m           float32
                azimuth_deg       float32
                radial_velocity   float32
                rcs_dbsm          float32
```

**Calibrate** request `float32 azimuth_offset_deg` → response `bool success, float32 applied_offset_deg`. For |offset| > 5°, the response is an ERROR message with payload `80 00 00 00 00 00 40 01 | 00 00 00 01` (RadarErrorDomain, OffsetOutOfRange).

**Mode** get/set/notify payload: `uint8` (0 Standby, 1 ShortRange, 2 LongRange). The consumer rejects out-of-range values during deserialization.

## Message flow

```mermaid
sequenceDiagram
    participant P as VM1 radar_provider
    participant N as Ethernet
    participant C as VM2 fusion_consumer
    P->>N: SD OfferService 0x4001 (multicast, 3 repetitions, then every 1 s)
    C->>N: SD FindService 0x4001 (multicast)
    P->>C: SD OfferService (unicast answer)
    C->>P: SD SubscribeEventgroup 0x0001 + 0x0002
    P->>C: SD SubscribeEventgroupAck
    P->>C: Notification 0x8002 Mode = ShortRange (initial field value)
    loop every 100 ms
        P->>C: Notification 0x8001 ObjectList
    end
    C->>P: Request 0x0001 Calibrate(1.5)
    P->>C: Response (success, 1.5)
    C->>P: Request 0x0001 Calibrate(9.0)
    P->>C: Error E_NOT_OK (OffsetOutOfRange)
    C->>P: Request 0x0003 Mode.Set(LongRange)
    P->>C: Notification 0x8002 Mode = LongRange
    P->>C: Response (LongRange)
```

## Threading model

- `ara::core::Initialize()` starts the vsomeip application on its own thread (`Binding::worker_`).
- All callbacks run on vsomeip dispatcher threads, never on the application's main thread. That covers FindService handlers, receive handlers, subscription state handlers, method handlers on the skeleton, and response completion on the proxy.
- Proxy events keep a bounded sample queue (`Subscribe(maxSampleCount)`). When it's full, the oldest sample is dropped. `GetNewSamples()` drains it from any thread.
- Receive handlers are called without internal locks held, so calling `GetNewSamples()` from inside the handler is safe (and is the normal pattern).
- Method calls are asynchronous: `methods.Calibrate()` returns a `Future` right away. Responses are matched to requests by SOME/IP session ID. If the service becomes unavailable, every pending call completes with `ComErrc::kServiceNotAvailable` instead of hanging.
- ThreadSanitizer, with vsomeip itself also built with TSan, reports no races in any test scenario (see [TEST_REPORT.md](TEST_REPORT.md)).

## Deliberate simplifications

This is a teaching and prototyping stack, not a production ara::com implementation.

| Area | Here | Production stack |
|---|---|---|
| Code generation | Hand-written in `gen/`, in generator style | Generated from ARXML by the vendor tool |
| Manifests | IDs in a header, network settings in vsomeip JSON | Execution / Service Instance / Machine manifests processed at integration time |
| Method processing | `kEvent` only: the skeleton handler runs on the dispatcher thread | `kPoll`, `kEvent`, `kEventSingleThread` |
| Transport | UDP only, no SOME/IP-TP, no E2E, no SecOC/TLS | Per-element UDP/TCP, TP for large payloads, E2E profiles, security |
| `ara::core::Future` | No `then()` continuation | Full API |
| Execution Management, PHM, Persistency, ara::diag | Not included | Present |
| Application error transport | Domain ID + code in the ERROR payload | Defined by the AUTOSAR SOME/IP transformer configuration |

## Performance notes

vsomeip batches outgoing messages by default (nPDU feature: 2 ms debounce + up to 5 ms retention, per direction). That added about 10 ms to every method round trip in the first tests. Both VM configs set `npdu-default-timings` to 0, which brought the round trip down to about 0.16 ms on a virtual link. In a real vehicle network you would tune those values per message, not switch them off globally.
