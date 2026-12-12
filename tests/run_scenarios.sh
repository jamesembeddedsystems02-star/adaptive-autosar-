#!/usr/bin/env bash
# End-to-end SOME/IP scenario tests on one Linux machine.
#
# Topology (mirrors the VirtualBox host-only setup):
#
#   [ns someip_vm1]                [ns someip_sw]                 [ns someip_vm2]
#   radar_provider                 bridge br0                     fusion_consumer
#   enp0s8 192.168.56.10  <-veth->  p1    p2  <-veth->  enp0s8 192.168.56.11
#
# Both nodes use the unmodified VM configs (config/vm1_*.json, config/vm2_*.json),
# so this exercises real SOME/IP-SD multicast, UDP events, methods and fields
# over (virtual) Ethernet. "Pulling the cable" = setting a bridge port down.
#
#   sudo tests/run_scenarios.sh                 # all scenarios except soak
#   sudo tests/run_scenarios.sh smoke stress    # selected scenarios
#   sudo SOAK_S=600 tests/run_scenarios.sh soak # 10 minute stability run
#   sudo BUILD_DIR=build-asan tests/run_scenarios.sh smoke
#
# Results: $BUILD_DIR/test-results/<scenario>/ (logs, pcap) and summary.md
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-build}"
[[ "$BUILD_DIR" = /* ]] || BUILD_DIR="$ROOT/$BUILD_DIR"
OUT="$BUILD_DIR/test-results"
SOAK_S="${SOAK_S:-300}"
NS1=someip_vm1
NS2=someip_vm2
NSW=someip_sw
CFG1="$ROOT/config/vm1_radar_provider.json"
CFG2="$ROOT/config/vm2_fusion_consumer.json"

ALL_SCENARIOS=(smoke consumer_first provider_restart provider_crash provider_hang cable_pull packet_loss stress high_rate)

if [[ $EUID -ne 0 ]]; then echo "run with sudo" >&2; exit 1; fi
for bin in radar_provider fusion_consumer; do
    [[ -x "$BUILD_DIR/$bin" ]] || { echo "missing $BUILD_DIR/$bin - build first" >&2; exit 1; }
done

# ----------------------------------------------------------------- topology
teardown() {
    if [[ -n "${TCPDUMP_PID:-}" ]]; then
        kill -INT "$TCPDUMP_PID" 2>/dev/null
        wait "$TCPDUMP_PID" 2>/dev/null
    fi
    for pid in ${PROVIDER_PID:-} ${CONSUMER_PID:-}; do
        kill -9 "$pid" 2>/dev/null
        wait "$pid" 2>/dev/null
    done
    TCPDUMP_PID='' PROVIDER_PID='' CONSUMER_PID=''
    for ns in $NS1 $NS2 $NSW; do ip netns del "$ns" 2>/dev/null; done
    rm -rf /tmp/vsomeip_vm1* /tmp/vsomeip_vm2* /dev/shm/vsomeip_vm1* /dev/shm/vsomeip_vm2* 2>/dev/null
    return 0
}
trap teardown EXIT

setup_topology() {
    teardown
    ip netns add $NS1 && ip netns add $NS2 && ip netns add $NSW
    ip -n $NSW link add br0 type bridge mcast_snooping 0
    ip -n $NSW link set br0 up
    local i ns addr
    for i in 1 2; do
        ns=$NS1; addr=192.168.56.10
        [[ $i == 2 ]] && { ns=$NS2; addr=192.168.56.11; }
        ip link add enp0s8 netns "$ns" type veth peer name p$i netns $NSW
        ip -n $NSW link set p$i master br0 up
        ip -n "$ns" link set lo up
        ip -n "$ns" addr add $addr/24 dev enp0s8
        ip -n "$ns" link set enp0s8 up multicast on
        ip -n "$ns" route add 224.0.0.0/4 dev enp0s8
    done
}

start_capture() {
    ip netns exec $NSW tcpdump -i br0 -U -w "$1" udp >/dev/null 2>&1 &
    TCPDUMP_PID=$!
    sleep 0.5
}

start_provider() {  # logfile args...
    local log=$1; shift
    VSOMEIP_CONFIGURATION=$CFG1 VSOMEIP_APPLICATION_NAME=radar_provider \
        ip netns exec $NS1 "$BUILD_DIR/radar_provider" "$@" >>"$log" 2>&1 &
    PROVIDER_PID=$!
}

start_consumer() {  # logfile args...
    local log=$1; shift
    VSOMEIP_CONFIGURATION=$CFG2 VSOMEIP_APPLICATION_NAME=fusion_consumer \
        ip netns exec $NS2 "$BUILD_DIR/fusion_consumer" "$@" >>"$log" 2>&1 &
    CONSUMER_PID=$!
}

wait_consumer() {
    wait "$CONSUMER_PID"
    CONSUMER_RC=$?
    CONSUMER_PID=
}

stop_provider() {  # signal
    [[ -n "${PROVIDER_PID:-}" ]] || return 0
    kill -"$1" "$PROVIDER_PID" 2>/dev/null
    wait "$PROVIDER_PID" 2>/dev/null
    PROVIDER_PID=
}

cable() {  # vm1|vm2 up|down  (port on the "switch" side, so the VM sees carrier loss)
    local port=p1
    [[ $1 == vm2 ]] && port=p2
    ip -n $NSW link set $port "$2"
}

rss_kb() { awk '/VmRSS/ {print $2}' "/proc/$1/status" 2>/dev/null || echo 0; }

# --------------------------------------------------------------- evaluation
result_field() {  # consumer_log key
    grep -o "RESULT .*" "$1" | tail -1 | tr ' ' '\n' | awk -F= -v k="$2" '$1==k {print $2}'
}

last_stats_delta() {  # events received in the last statistics period
    grep -o "stats: events [0-9]* (+[0-9]*)" "$1" | tail -1 | sed -E 's/.*\(\+([0-9]+)\)/\1/'
}

count() { grep -c -- "$2" "$1" 2>/dev/null || true; }

declare -a SUMMARY=()
FAILED=0

record() {  # name pass(0/1) details
    local status=PASS
    [[ $2 == 1 ]] || { status=FAIL; FAILED=$((FAILED + 1)); }
    SUMMARY+=("| $1 | $status | $3 |")
    printf '%-18s %s  %s\n' "$1" "$status" "$3"
}

sanitizer_clean() {  # dir
    ! grep -qE "ERROR: (AddressSanitizer|LeakSanitizer)|runtime error:|WARNING: ThreadSanitizer" "$1"/*.log 2>/dev/null
}

# ---------------------------------------------------------------- scenarios
scenario_smoke() {
    start_provider "$D/provider.log" --duration 26
    sleep 1
    start_consumer "$D/consumer.log" --duration 22
    wait_consumer
    stop_provider TERM
    local missed; missed=$(result_field "$D/consumer.log" missed)
    local ok=0
    [[ $CONSUMER_RC == 0 && "${missed:-1}" == 0 ]] && ok=1
    record smoke $ok "rc=$CONSUMER_RC events=$(result_field "$D/consumer.log" events) missed=$missed walkthrough=$(result_field "$D/consumer.log" walkthrough)"
}

scenario_consumer_first() {
    start_consumer "$D/consumer.log" --duration 25
    sleep 6
    start_provider "$D/provider.log"
    wait_consumer
    stop_provider TERM
    local ok=0
    [[ $CONSUMER_RC == 0 ]] && ok=1
    record consumer_first $ok "rc=$CONSUMER_RC provider started 6 s after consumer, events=$(result_field "$D/consumer.log" events)"
}

restart_like() {  # name signal
    local name=$1 sig=$2
    start_provider "$D/provider.log"
    sleep 1
    start_consumer "$D/consumer.log" --duration 40 --call-period-ms 200 --stats-period 2
    sleep 14
    local t_kill; t_kill=$(date +%s.%N)
    echo "=== $(date +%T.%3N) test: provider SIG$sig ===" >>"$D/provider.log"
    stop_provider "$sig"
    # time until the consumer notices
    local t_lost=""
    for _ in $(seq 1 100); do
        if grep -q "RadarService lost" "$D/consumer.log"; then t_lost=$(date +%s.%N); break; fi
        sleep 0.1
    done
    sleep 3
    echo "=== $(date +%T.%3N) test: provider restarted ===" >>"$D/provider.log"
    start_provider "$D/provider.log"
    wait_consumer
    stop_provider TERM

    local detect="n/a"
    [[ -n "$t_lost" ]] && detect=$(awk -v a="$t_kill" -v b="$t_lost" 'BEGIN {printf "%.1f s", b-a}')
    local found lost resub delta unavail
    found=$(result_field "$D/consumer.log" found)
    lost=$(result_field "$D/consumer.log" lost)
    resub=$(count "$D/consumer.log" "ObjectList subscription: kSubscribed")
    delta=$(last_stats_delta "$D/consumer.log")
    unavail=$(result_field "$D/consumer.log" calls_unavailable)
    local ok=0
    [[ $CONSUMER_RC == 0 && ${found:-0} -ge 2 && ${lost:-0} -ge 1 && $resub -ge 2 && ${delta:-0} -gt 0 ]] && ok=1
    record "$name" $ok "loss detected after $detect, found=$found lost=$lost resubscribed=$((resub - 1))x, events in last 2 s=+$delta, calls ok/unavail/timeout=$(result_field "$D/consumer.log" calls_ok)/$unavail/$(result_field "$D/consumer.log" calls_timeout)"
}

scenario_provider_restart() { restart_like provider_restart TERM; }
scenario_provider_crash() { restart_like provider_crash KILL; }

# Seconds from "now" until the consumer logs a new "RadarService lost" (or n/a).
measure_detection() {
    local before=$1 t0; t0=$(date +%s.%N)
    for _ in $(seq 1 150); do
        if [[ $(count "$D/consumer.log" "RadarService lost") -gt $before ]]; then
            awk -v a="$t0" -v b="$(date +%s.%N)" 'BEGIN {printf "%.1f s", b-a}'
            return
        fi
        sleep 0.1
    done
    echo "n/a"
}

recovery_record() {  # name detail-prefix detection
    local found lost resub delta
    found=$(result_field "$D/consumer.log" found)
    lost=$(result_field "$D/consumer.log" lost)
    resub=$(count "$D/consumer.log" "ObjectList subscription: kSubscribed")
    delta=$(last_stats_delta "$D/consumer.log")
    local ok=0
    [[ $CONSUMER_RC == 0 && ${found:-0} -ge 2 && ${lost:-0} -ge 1 && $resub -ge 2 && ${delta:-0} -gt 0 ]] && ok=1
    record "$1" $ok "$2: loss detected after $3, found=$found lost=$lost resubscribed=$((resub - 1))x, events in last 2 s=+$delta, calls ok/unavail/timeout=$(result_field "$D/consumer.log" calls_ok)/$(result_field "$D/consumer.log" calls_unavailable)/$(result_field "$D/consumer.log" calls_timeout)"
}

# Provider freezes (SIGSTOP): no ICMP, no StopOffer, no cyclic offers -> only
# the SOME/IP-SD TTL (3 s) can reveal it. Resumes after 8 s (SIGCONT).
scenario_provider_hang() {
    start_provider "$D/provider.log"
    sleep 1
    start_consumer "$D/consumer.log" --duration 40 --stats-period 2
    sleep 14
    echo "=== $(date +%T.%3N) test: provider SIGSTOP ===" >>"$D/consumer.log"
    kill -STOP "$PROVIDER_PID"
    local detect; detect=$(measure_detection 0)
    sleep 4
    echo "=== $(date +%T.%3N) test: provider SIGCONT ===" >>"$D/consumer.log"
    kill -CONT "$PROVIDER_PID"
    wait_consumer
    stop_provider TERM
    recovery_record provider_hang "frozen ~8 s, no traffic (TTL only)" "$detect"
}

scenario_cable_pull() {
    start_provider "$D/provider.log"
    sleep 1
    start_consumer "$D/consumer.log" --duration 40 --call-period-ms 200 --stats-period 2
    sleep 14
    echo "=== $(date +%T.%3N) test: cable vm2 down ===" >>"$D/consumer.log"
    cable vm2 down
    local detect; detect=$(measure_detection 0)
    sleep 5
    echo "=== $(date +%T.%3N) test: cable vm2 up ===" >>"$D/consumer.log"
    cable vm2 up
    wait_consumer
    stop_provider TERM
    recovery_record cable_pull "cable pulled ~8 s" "$detect"
}

scenario_packet_loss() {
    # 10 % random drop of all inbound UDP on both nodes (~19 % round-trip loss for methods)
    for ns in $NS1 $NS2; do
        ip netns exec $ns iptables -A INPUT -p udp -m statistic --mode random --probability 0.10 -j DROP
    done
    start_provider "$D/provider.log"
    sleep 1
    start_consumer "$D/consumer.log" --duration 30 --call-period-ms 100
    wait_consumer
    stop_provider TERM
    local events missed found pct calls_ok timeouts
    events=$(result_field "$D/consumer.log" events)
    missed=$(result_field "$D/consumer.log" missed)
    found=$(result_field "$D/consumer.log" found)
    calls_ok=$(result_field "$D/consumer.log" calls_ok)
    timeouts=$(result_field "$D/consumer.log" calls_timeout)
    pct=$(awk -v e="${events:-0}" -v m="${missed:-0}" 'BEGIN {if (e+m>0) printf "%.1f", 100*m/(e+m); else print "n/a"}')
    # Pass = keeps working under loss: found, events flowing, loss near the injected rate, no crash.
    local ok=0
    [[ $CONSUMER_RC -lt 128 && ${found:-0} -ge 1 && ${events:-0} -gt 100 && ${calls_ok:-0} -gt 0 ]] &&
        awk -v p="$pct" 'BEGIN {exit !(p >= 3 && p <= 25)}' && ok=1
    record packet_loss $ok "10 % inbound drop: events=$events missed=$missed ($pct %), calls ok=$calls_ok timeout=$timeouts, walkthrough=$(result_field "$D/consumer.log" walkthrough) (UDP methods have no retry)"
}

scenario_stress() {
    start_provider "$D/provider.log"
    sleep 1
    start_consumer "$D/consumer.log" --duration 30 --stress-calls 5000
    wait_consumer
    stop_provider TERM
    local line; line=$(grep -o "stress: .*" "$D/consumer.log" | tail -1)
    local ok=0
    [[ $CONSUMER_RC == 0 ]] && ok=1
    record stress $ok "${line#stress: }"
}

scenario_high_rate() {
    start_provider "$D/provider.log" --cycle-ms 5
    sleep 1
    start_consumer "$D/consumer.log" --duration 25
    wait_consumer
    stop_provider TERM
    local events missed
    events=$(result_field "$D/consumer.log" events)
    missed=$(result_field "$D/consumer.log" missed)
    local ok=0
    [[ $CONSUMER_RC == 0 ]] && awk -v e="${events:-0}" -v m="${missed:-1}" 'BEGIN {exit !(e > 3000 && m <= e * 0.001)}' && ok=1
    record high_rate $ok "200 Hz ObjectList: events=$events missed=$missed rc=$CONSUMER_RC"
}

scenario_soak() {
    start_provider "$D/provider.log" --cycle-ms 10
    sleep 1
    start_consumer "$D/consumer.log" --duration "$SOAK_S" --call-period-ms 50 --stats-period 30
    sleep 2
    echo "t_s,provider_rss_kb,consumer_rss_kb" >"$D/rss.csv"
    local t=0 p0="" c0=""
    while kill -0 "$CONSUMER_PID" 2>/dev/null; do
        local p c
        p=$(rss_kb "$PROVIDER_PID"); c=$(rss_kb "$CONSUMER_PID")
        echo "$t,$p,$c" >>"$D/rss.csv"
        # baseline after 60 s warm-up
        if [[ $t -ge 60 && -z "$p0" ]]; then p0=$p; c0=$c; fi
        sleep 10
        t=$((t + 10))
    done
    local p1 c1
    p1=$(tail -1 "$D/rss.csv" | cut -d, -f2); c1=$(tail -1 "$D/rss.csv" | cut -d, -f3)
    wait_consumer
    stop_provider TERM
    local events missed calls_ok timeouts
    events=$(result_field "$D/consumer.log" events)
    missed=$(result_field "$D/consumer.log" missed)
    calls_ok=$(result_field "$D/consumer.log" calls_ok)
    timeouts=$(result_field "$D/consumer.log" calls_timeout)
    local growth_p=$(( ${p1:-0} - ${p0:-${p1:-0}} )) growth_c=$(( ${c1:-0} - ${c0:-${c1:-0}} ))
    local ok=0
    [[ $CONSUMER_RC == 0 && ${timeouts:-1} == 0 && $growth_p -lt 2048 && $growth_c -lt 2048 ]] &&
        awk -v e="${events:-0}" -v m="${missed:-1}" 'BEGIN {exit !(m <= e * 0.001)}' && ok=1
    record soak $ok "${SOAK_S} s at 100 Hz + 20 calls/s: events=$events missed=$missed calls ok=$calls_ok timeout=$timeouts, RSS growth after warm-up provider ${growth_p} kB consumer ${growth_c} kB"
}

# --------------------------------------------------------------------- main
SCENARIOS=("$@")
[[ ${#SCENARIOS[@]} -gt 0 ]] || SCENARIOS=("${ALL_SCENARIOS[@]}")

mkdir -p "$OUT"
echo "build: $BUILD_DIR"
echo
for s in "${SCENARIOS[@]}"; do
    if ! declare -F "scenario_$s" >/dev/null; then echo "unknown scenario: $s" >&2; exit 1; fi
    D="$OUT/$s"
    rm -rf "$D" && mkdir -p "$D"
    setup_topology
    start_capture "$D/capture.pcap"
    CONSUMER_RC=99
    "scenario_$s"
    if ! sanitizer_clean "$D"; then
        record "$s (sanitizer)" 0 "sanitizer report in $D/*.log"
    fi
    teardown
done

{
    echo "| Scenario | Result | Details |"
    echo "|---|---|---|"
    printf '%s\n' "${SUMMARY[@]}"
} >"$OUT/summary.md"

echo
echo "summary: $OUT/summary.md"
[[ $FAILED -eq 0 ]] && echo "ALL PASSED" || echo "$FAILED FAILED"
exit $FAILED
