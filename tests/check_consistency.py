#!/usr/bin/env python3
"""Validates the model and configuration of the demo.

Checks that
  * model/RadarService.arxml is well-formed and every *-REF resolves to an
    element of the declared DEST type,
  * every SOME/IP ID, version, instance, port and address in the ARXML matches
    gen/include/radar/radar_service_deployment.h, radar_service_types.h and
    the vsomeip JSON configurations in config/,
  * the JSON files are valid and internally consistent (application names,
    routing manager, SD settings identical on both nodes).

Usage: python3 tests/check_consistency.py      (exit code 0 = all checks passed)
"""
import json
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
NS = {"ar": "http://autosar.org/schema/r4.0"}
TAG = "{http://autosar.org/schema/r4.0}"

failures = []
checks = 0


def check(cond, message):
    global checks
    checks += 1
    if not cond:
        failures.append(message)
    print(f"[{'PASS' if cond else 'FAIL'}] {message}")


def local(tag):
    return tag.replace(TAG, "")


# ----------------------------------------------------------------- ARXML
arxml_path = ROOT / "model" / "RadarService.arxml"
try:
    tree = ET.parse(arxml_path)
    check(True, "ARXML is well-formed XML")
except ET.ParseError as e:
    check(False, f"ARXML is well-formed XML ({e})")
    sys.exit(1)

root = tree.getroot()
check(local(root.tag) == "AUTOSAR", "ARXML root element is AUTOSAR")

# Build the short-name path index: /Pkg/Sub/Element/Child -> element
index = {}


def walk(elem, path):
    sn = elem.find("ar:SHORT-NAME", NS)
    if sn is not None:
        path = f"{path}/{sn.text}"
        if path in index:
            check(False, f"duplicate SHORT-NAME path {path}")
        index[path] = elem
    for child in elem:
        walk(child, path)


walk(root, "")

# Aggregation roles whose XML tag is the role name, not the meta-class name.
ROLE_TYPES = {"NOTIFIER": "SOMEIP-EVENT-DEPLOYMENT", "GET": "SOMEIP-METHOD-DEPLOYMENT", "SET": "SOMEIP-METHOD-DEPLOYMENT"}

refs = [e for e in root.iter() if local(e.tag).endswith("-REF") or local(e.tag).endswith("-TREF")]
unresolved = []
wrong_dest = []
for r in refs:
    target = index.get(r.text.strip())
    if target is None:
        unresolved.append(r.text.strip())
    elif r.get("DEST") and ROLE_TYPES.get(local(target.tag), local(target.tag)) != r.get("DEST"):
        wrong_dest.append(f"{r.text.strip()} is {local(target.tag)}, DEST says {r.get('DEST')}")
check(not unresolved, f"all {len(refs)} references resolve" + (f" (unresolved: {unresolved})" if unresolved else ""))
check(not wrong_dest, "all reference DEST types match their targets" + (f" ({wrong_dest})" if wrong_dest else ""))


def text(path):
    elem = index.get(path)
    return None if elem is None else elem


def child_int(elem, name):
    c = elem.find(f"ar:{name}", NS)
    return None if c is None else int(c.text.strip())


dep = index["/RadarDemo/Deployments/RadarService_SomeipDeployment"]
arxml = {
    "service_id": child_int(dep, "SERVICE-INTERFACE-ID"),
    "major": int(dep.find("ar:SERVICE-INTERFACE-VERSION/ar:MAJOR-VERSION", NS).text),
    "minor": int(dep.find("ar:SERVICE-INTERFACE-VERSION/ar:MINOR-VERSION", NS).text),
    "event_objectlist": child_int(index["/RadarDemo/Deployments/RadarService_SomeipDeployment/ObjectList"], "EVENT-ID"),
    "method_calibrate": child_int(index["/RadarDemo/Deployments/RadarService_SomeipDeployment/Calibrate"], "METHOD-ID"),
    "mode_get": child_int(index["/RadarDemo/Deployments/RadarService_SomeipDeployment/Mode/Mode_Get"], "METHOD-ID"),
    "mode_set": child_int(index["/RadarDemo/Deployments/RadarService_SomeipDeployment/Mode/Mode_Set"], "METHOD-ID"),
    "mode_notifier": child_int(index["/RadarDemo/Deployments/RadarService_SomeipDeployment/Mode/Mode_Notifier"], "EVENT-ID"),
    "eg_objects": child_int(index["/RadarDemo/Deployments/RadarService_SomeipDeployment/ObjectsEventGroup"], "EVENT-GROUP-ID"),
    "eg_mode": child_int(index["/RadarDemo/Deployments/RadarService_SomeipDeployment/ModeEventGroup"], "EVENT-GROUP-ID"),
    "instance_provided": child_int(index["/RadarDemo/ServiceInstances/RadarService_Provided"], "SERVICE-INSTANCE-ID"),
    "instance_required": child_int(index["/RadarDemo/ServiceInstances/RadarService_Required"], "REQUIRED-SERVICE-INSTANCE-ID"),
    "udp_port": child_int(index["/RadarDemo/ServiceInstances/RadarService_Provided_on_VM1"], "UDP-PORT"),
    "error_domain": child_int(index["/RadarDemo/ApplicationErrors/RadarErrorDomain"], "VALUE"),
    "error_offset": child_int(index["/RadarDemo/ApplicationErrors/OffsetOutOfRange"], "ERROR-CODE"),
}


def ip_of(endpoint):
    return index[f"/RadarDemo/Network/SomeipLink/HostOnlyChannel/{endpoint}"].find(
        "ar:NETWORK-ENDPOINT-ADDRESSES/ar:IPV-4-CONFIGURATION/ar:IPV-4-ADDRESS", NS).text


arxml["ip_vm1"] = ip_of("VM1_RadarEcu")
arxml["ip_vm2"] = ip_of("VM2_FusionEcu")
arxml["sd_multicast"] = ip_of("SD_Multicast")
sd = index["/RadarDemo/ServiceInstances/RadarService_Provided"].find("ar:SD-SERVER-CONFIG", NS)
arxml["sd_ttl"] = int(sd.find("ar:SERVICE-OFFER-TIME-TO-LIVE", NS).text)
arxml["sd_cyclic_ms"] = round(float(sd.find("ar:OFFER-CYCLIC-DELAY", NS).text) * 1000)
arxml["sd_rep_max"] = int(sd.find("ar:INITIAL-OFFER-BEHAVIOR/ar:INITIAL-REPETITIONS-MAX", NS).text)
arxml["sd_rep_base_ms"] = round(float(sd.find("ar:INITIAL-OFFER-BEHAVIOR/ar:INITIAL-REPETITIONS-BASE-DELAY", NS).text) * 1000)

# SOME/IP ID conventions
check(arxml["event_objectlist"] & 0x8000 and arxml["mode_notifier"] & 0x8000, "event/notifier IDs have bit 15 set")
check(not (arxml["method_calibrate"] & 0x8000 or arxml["mode_get"] & 0x8000 or arxml["mode_set"] & 0x8000),
      "method/getter/setter IDs have bit 15 clear")
ids = [arxml["method_calibrate"], arxml["mode_get"], arxml["mode_set"], arxml["event_objectlist"], arxml["mode_notifier"]]
check(len(set(ids)) == len(ids), "method and event IDs are unique within the service")

# ----------------------------------------------------------------- generated headers
header = (ROOT / "gen/include/radar/radar_service_deployment.h").read_text()
types_header = (ROOT / "gen/include/radar/radar_service_types.h").read_text()


def const(src, name):
    m = re.search(rf"\b{name}\s*=\s*(0x[0-9A-Fa-f]+|\d+)(?:ULL|U)?[;,]", src)
    return None if m is None else int(m.group(1), 0)


hdr = {
    "service_id": const(header, "kServiceId"),
    "major": const(header, "kMajorVersion"),
    "minor": const(header, "kMinorVersion"),
    "event_objectlist": const(header, "kEventObjectList"),
    "method_calibrate": const(header, "kMethodCalibrate"),
    "mode_get": const(header, "kFieldModeGetter"),
    "mode_set": const(header, "kFieldModeSetter"),
    "mode_notifier": const(header, "kFieldModeNotifier"),
    "eg_objects": const(header, "kEventGroupObjects"),
    "eg_mode": const(header, "kEventGroupMode"),
    "error_domain": const(types_header, "kRadarErrorDomainId"),
    "error_offset": const(types_header, "kOffsetOutOfRange"),
}
for key, value in hdr.items():
    check(value is not None and value == arxml[key], f"{key}: header {value} == ARXML {arxml[key]}")

instances = [int(v, 0) for v in re.findall(r'\{"[^"]+",\s*(0x[0-9A-Fa-f]+)\}', header)]
check(instances and all(i == arxml["instance_provided"] == arxml["instance_required"] for i in instances),
      f"instance manifest IDs {instances} == ARXML instance {arxml['instance_provided']}")

# ----------------------------------------------------------------- vsomeip JSON
def load(name):
    path = ROOT / "config" / name
    try:
        data = json.loads(path.read_text())
        check(True, f"{name} is valid JSON")
        return data
    except json.JSONDecodeError as e:
        check(False, f"{name} is valid JSON ({e})")
        return {}


vm1 = load("vm1_radar_provider.json")
vm2 = load("vm2_fusion_consumer.json")
loc = load("local.json")

check(vm1.get("unicast") == arxml["ip_vm1"], f"vm1 unicast {vm1.get('unicast')} == ARXML {arxml['ip_vm1']}")
check(vm2.get("unicast") == arxml["ip_vm2"], f"vm2 unicast {vm2.get('unicast')} == ARXML {arxml['ip_vm2']}")

svc = vm1.get("services", [{}])[0]
check(int(svc.get("service", "0"), 16) == arxml["service_id"], "vm1 service ID matches ARXML")
check(int(svc.get("instance", "0"), 16) == arxml["instance_provided"], "vm1 instance ID matches ARXML")
check(int(svc.get("unreliable", "0")) == arxml["udp_port"], f"vm1 UDP port {svc.get('unreliable')} == ARXML {arxml['udp_port']}")

for name, cfg, app in (("vm1", vm1, "radar_provider"), ("vm2", vm2, "fusion_consumer")):
    apps = [a["name"] for a in cfg.get("applications", [])]
    check(apps == [app], f"{name} application list is [{app}]")
    check(cfg.get("routing") == app, f"{name} routing manager is {app}")
    sdc = cfg.get("service-discovery", {})
    check(sdc.get("enable") == "true", f"{name} SD enabled")
    check(sdc.get("multicast") == arxml["sd_multicast"], f"{name} SD multicast == ARXML {arxml['sd_multicast']}")
    check(int(sdc.get("ttl", -1)) == arxml["sd_ttl"], f"{name} SD TTL == ARXML {arxml['sd_ttl']} s")
    check(int(sdc.get("cyclic_offer_delay", -1)) == arxml["sd_cyclic_ms"], f"{name} cyclic offer delay == ARXML {arxml['sd_cyclic_ms']} ms")
    check(int(sdc.get("repetitions_max", -1)) == arxml["sd_rep_max"], f"{name} repetitions_max == ARXML")
    check(int(sdc.get("repetitions_base_delay", -1)) == arxml["sd_rep_base_ms"], f"{name} repetitions_base_delay == ARXML")

check(vm1.get("service-discovery") == vm2.get("service-discovery"), "SD settings identical on both nodes")
check(vm1.get("network") != vm2.get("network"), "vm1/vm2 use different 'network' names (allows both on one host)")
check(sorted(a["name"] for a in loc.get("applications", [])) == ["fusion_consumer", "radar_provider"],
      "local.json lists both applications")

print(f"\n{checks} checks, {len(failures)} failures")
sys.exit(1 if failures else 0)
