// FusionConsumer executable (VM2).
// Finds RadarService via SOME/IP Service Discovery, subscribes to ObjectList
// and the Mode field, then walks through a short method/field demo:
//   1. Calibrate(+1.5 deg)  -> accepted
//   2. Calibrate(+9.0 deg)  -> ApApplicationError OffsetOutOfRange (SOME/IP ERROR message)
//   3. Mode.Get()
//   4. Mode.Set(LongRange)  -> notifier fires, object list changes
//   5. Mode.Set(ShortRange) after a few seconds
//
// Test options (used by tests/run_scenarios.sh):
//   --duration N        exit after N s; exit code 0 only if every check passed
//   --stress-calls N    N back-to-back Calibrate calls after the walkthrough, with latency stats
//   --call-period-ms N  keep calling Calibrate every N ms and tally ok / unavailable / timeout
//   --stats-period N    print a statistics line every N s (default 5)
// The last line is always "RESULT key=value ..." for scripts to parse.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <sstream>
#include <vector>

#include "app_util.h"
#include "ara/core/initialization.h"
#include "ara/log/logging.h"
#include "radar/radar_service_proxy.h"

namespace {

const auto kLog = ara::log::CreateLogger("FUSN");
constexpr auto kCallTimeout = std::chrono::seconds(2);

using radar::proxy::RadarServiceProxy;
using Clock = std::chrono::steady_clock;

const char* ToString(ara::com::SubscriptionState s) {
    switch (s) {
        case ara::com::SubscriptionState::kSubscribed: return "kSubscribed";
        case ara::com::SubscriptionState::kNotSubscribed: return "kNotSubscribed";
        case ara::com::SubscriptionState::kSubscriptionPending: return "kSubscriptionPending";
    }
    return "?";
}

struct Stats {
    std::atomic<std::uint64_t> events{0};
    std::atomic<std::uint64_t> missed{0};  // gaps in cycle_counter
    std::atomic<std::uint32_t> last_cycle{0};
    std::atomic<std::uint64_t> mode_notifications{0};
    std::atomic<std::uint32_t> found{0};
    std::atomic<std::uint32_t> lost{0};
    std::atomic<std::uint64_t> calls_ok{0};
    std::atomic<std::uint64_t> calls_unavailable{0};
    std::atomic<std::uint64_t> calls_timeout{0};
    std::atomic<std::uint64_t> calls_other_error{0};
};

enum class CallOutcome { kOk, kAppError, kUnavailable, kTimeout, kOtherError };

template <typename T>
std::optional<ara::core::Result<T>> Await(ara::core::Future<T>& future) {
    if (future.wait_for(kCallTimeout) != ara::core::future_status::ready) return std::nullopt;
    return future.GetResult();
}

CallOutcome Classify(const std::optional<ara::core::Result<radar::CalibrateOutput>>& result) {
    if (!result) return CallOutcome::kTimeout;
    if (result->HasValue()) return CallOutcome::kOk;
    const auto& e = result->Error();
    if (e.Domain() == radar::kRadarErrorDomainId) return CallOutcome::kAppError;
    if (e.Domain() == ara::com::kComErrorDomainId &&
        e.Value() == static_cast<ara::core::CodeType>(ara::com::ComErrc::kServiceNotAvailable)) {
        return CallOutcome::kUnavailable;
    }
    return CallOutcome::kOtherError;
}

void Tally(Stats& stats, CallOutcome outcome) {
    switch (outcome) {
        case CallOutcome::kOk: ++stats.calls_ok; break;
        case CallOutcome::kUnavailable: ++stats.calls_unavailable; break;
        case CallOutcome::kTimeout: ++stats.calls_timeout; break;
        case CallOutcome::kAppError:
        case CallOutcome::kOtherError: ++stats.calls_other_error; break;
    }
}

bool DoCalibrate(RadarServiceProxy& proxy, float offset_deg, bool expect_error) {
    kLog.LogInfo() << "-> Calibrate(" << offset_deg << " deg)";
    auto future = proxy.methods.Calibrate(offset_deg);
    auto result = Await(future);
    if (!result) {
        kLog.LogError() << "<- Calibrate: no response within 2 s";
        return false;
    }
    if (result->HasValue()) {
        kLog.LogInfo() << "<- Calibrate: success=" << result->Value().success
                       << " applied_offset=" << result->Value().applied_offset_deg << " deg";
        return !expect_error;
    }
    const auto error = radar::Describe(result->Error());
    kLog.LogInfo() << "<- Calibrate: error " << error.Message() << " (code " << error.Value() << ")";
    return expect_error && error.Domain() == radar::kRadarErrorDomainId &&
           error.Value() == static_cast<ara::core::CodeType>(radar::RadarErrc::kOffsetOutOfRange);
}

bool DoSetMode(RadarServiceProxy& proxy, radar::RadarMode mode) {
    kLog.LogInfo() << "-> Mode.Set(" << radar::ToString(mode) << ")";
    auto future = proxy.fields.Mode.Set(mode);
    auto result = Await(future);
    if (!result || !result->HasValue()) {
        kLog.LogError() << "<- Mode.Set failed" << (result ? ": " + result->Error().Message() : std::string(" (timeout)"));
        return false;
    }
    kLog.LogInfo() << "<- Mode.Set: now " << radar::ToString(result->Value());
    return result->Value() == mode;
}

bool Walkthrough(RadarServiceProxy& proxy, const demo::Deadline& deadline) {
    bool ok = true;
    ok &= DoCalibrate(proxy, 1.5F, false);
    ok &= DoCalibrate(proxy, 9.0F, true);

    kLog.LogInfo() << "-> Mode.Get()";
    auto get_future = proxy.fields.Mode.Get();
    auto got = Await(get_future);
    if (got && got->HasValue()) {
        kLog.LogInfo() << "<- Mode.Get: " << radar::ToString(got->Value());
    } else {
        kLog.LogError() << "<- Mode.Get failed";
        ok = false;
    }

    ok &= DoSetMode(proxy, radar::RadarMode::kLongRange);
    if (demo::SleepFor(std::chrono::seconds(4), deadline)) {
        ok &= DoSetMode(proxy, radar::RadarMode::kShortRange);
    }
    return ok;
}

// Back-to-back request/response round trips; returns the number of failures.
std::uint64_t Stress(RadarServiceProxy& proxy, int count, Stats& stats) {
    std::vector<double> latencies_us;
    latencies_us.reserve(static_cast<std::size_t>(count));
    std::uint64_t failures = 0;
    const auto start = Clock::now();
    for (int i = 0; i < count && !demo::StopFlag(); ++i) {
        const float offset = static_cast<float>(i % 9) * 0.5F - 2.0F;  // always inside the allowed window
        const auto t0 = Clock::now();
        auto future = proxy.methods.Calibrate(offset);
        const auto outcome = Classify(Await(future));
        Tally(stats, outcome);
        if (outcome != CallOutcome::kOk) {
            ++failures;
            continue;
        }
        latencies_us.push_back(std::chrono::duration<double, std::micro>(Clock::now() - t0).count());
    }
    const double total_s = std::chrono::duration<double>(Clock::now() - start).count();
    if (!latencies_us.empty()) {
        std::sort(latencies_us.begin(), latencies_us.end());
        double sum = 0;
        for (double v : latencies_us) sum += v;
        auto pct = [&](double p) { return latencies_us[static_cast<std::size_t>(p * (latencies_us.size() - 1))]; };
        kLog.LogInfo() << "stress: " << count << " calls in " << total_s << " s, failures " << failures
                       << ", latency us min " << latencies_us.front() << " avg " << sum / latencies_us.size()
                       << " p50 " << pct(0.50) << " p99 " << pct(0.99) << " max " << latencies_us.back();
    } else {
        kLog.LogError() << "stress: no successful calls, failures " << failures;
    }
    return failures;
}

}  // namespace

int main(int argc, char** argv) {
    const auto opt = demo::ParseOptions(argc, argv);
    demo::InstallSignalHandlers();
    demo::Deadline deadline(opt.duration_s);

    if (auto r = ara::core::Initialize(); !r.HasValue()) {
        kLog.LogError() << "ara::core::Initialize failed: " << r.Error().Message();
        return 1;
    }

    Stats stats;
    bool walkthrough_ok = false;
    bool walkthrough_done = false;
    std::uint64_t stress_failures = 0;
    {
        // ---- FindService ----
        std::mutex mutex;
        std::condition_variable cv;
        std::optional<RadarServiceProxy::HandleType> found;

        auto find = RadarServiceProxy::StartFindService(
            [&](ara::com::ServiceHandleContainer<RadarServiceProxy::HandleType> handles) {
                std::lock_guard<std::mutex> lock(mutex);
                if (handles.empty()) {
                    ++stats.lost;
                    kLog.LogWarn() << "RadarService lost (provider stopped or link down)";
                } else {
                    ++stats.found;
                    kLog.LogInfo() << "RadarService found, instance 0x" << std::hex << handles.front().GetInstanceId();
                    found = handles.front();
                }
                cv.notify_all();
            },
            ara::core::InstanceSpecifier("FusionConsumer/FusionSwc/RPort_RadarService"));
        if (!find.HasValue()) {
            kLog.LogError() << "StartFindService failed: " << find.Error().Message();
            ara::core::Deinitialize();
            return 1;
        }

        kLog.LogInfo() << "waiting for RadarService...";
        {
            std::unique_lock<std::mutex> lock(mutex);
            while (!found && demo::ShouldRun(deadline)) cv.wait_for(lock, std::chrono::milliseconds(200));
        }

        if (found) {
            RadarServiceProxy proxy(*found);

            // ---- event ObjectList ----
            auto& objects = proxy.events.ObjectList;
            objects.SetSubscriptionStateChangeHandler(
                [](ara::com::SubscriptionState s) { kLog.LogInfo() << "ObjectList subscription: " << ToString(s); });
            objects.SetReceiveHandler([&objects, &stats] {
                objects.GetNewSamples([&stats](ara::com::SamplePtr<radar::ObjectList> sample) {
                    const std::uint32_t cycle = sample->cycle_counter;
                    const std::uint32_t last = stats.last_cycle.exchange(cycle);
                    if (last != 0 && cycle > last + 1) stats.missed += cycle - last - 1;  // restart resets the counter
                    const auto n = ++stats.events;
                    if (n % 50 != 1) return;
                    if (sample->objects.empty()) {
                        kLog.LogInfo() << "ObjectList #" << cycle << ": no objects";
                        return;
                    }
                    const auto& nearest = sample->objects.front();
                    kLog.LogInfo() << "ObjectList #" << cycle << ": " << sample->objects.size() << " objects, nearest id "
                                   << nearest.id << " " << radar::ToString(nearest.object_class) << " at "
                                   << nearest.range_m << " m / " << nearest.azimuth_deg << " deg, v_r "
                                   << nearest.radial_velocity_mps << " m/s";
                });
            });
            objects.Subscribe(10);

            // ---- field Mode (notifier) ----
            auto& mode = proxy.fields.Mode;
            mode.SetReceiveHandler([&mode, &stats] {
                mode.GetNewSamples([&stats](ara::com::SamplePtr<radar::RadarMode> sample) {
                    ++stats.mode_notifications;
                    kLog.LogInfo() << "Mode notification: " << radar::ToString(*sample);
                });
            });
            mode.Subscribe(1);

            // ---- method / field walkthrough ----
            if (demo::SleepFor(std::chrono::milliseconds(1500), deadline)) {
                walkthrough_ok = Walkthrough(proxy, deadline);
                walkthrough_done = true;
                kLog.LogInfo() << "walkthrough " << (walkthrough_ok ? "OK" : "FAILED");
            }
            if (opt.stress_calls > 0 && demo::ShouldRun(deadline)) {
                stress_failures = Stress(proxy, opt.stress_calls, stats);
            }

            // ---- steady state: receive events, optional periodic calls, statistics ----
            auto next_stats = Clock::now() + std::chrono::seconds(opt.stats_period_s);
            auto next_call = Clock::now();
            std::uint64_t events_at_last_stats = stats.events;
            while (demo::SleepFor(std::chrono::milliseconds(10), deadline)) {
                const auto now = Clock::now();
                if (opt.call_period_ms > 0 && now >= next_call) {
                    next_call = now + std::chrono::milliseconds(opt.call_period_ms);
                    auto future = proxy.methods.Calibrate(0.5F);
                    Tally(stats, Classify(Await(future)));
                }
                if (now >= next_stats) {
                    next_stats = now + std::chrono::seconds(opt.stats_period_s);
                    const std::uint64_t events = stats.events;
                    kLog.LogInfo() << "stats: events " << events << " (+" << events - events_at_last_stats << ")"
                                   << " missed " << stats.missed << " sub " << ToString(objects.GetSubscriptionState())
                                   << " calls ok/unavail/timeout " << stats.calls_ok << "/" << stats.calls_unavailable
                                   << "/" << stats.calls_timeout;
                    events_at_last_stats = events;
                }
            }
            objects.Unsubscribe();
            mode.Unsubscribe();
        } else {
            kLog.LogError() << "RadarService never became available";
        }
        RadarServiceProxy::StopFindService(find.Value());
    }

    const bool pass = walkthrough_done && walkthrough_ok && stats.events > 0 && stats.mode_notifications >= 2 &&
                      stress_failures == 0;
    std::ostringstream result;
    result << "RESULT pass=" << (pass ? 1 : 0) << " walkthrough=" << (walkthrough_ok ? "ok" : "fail")
           << " events=" << stats.events << " missed=" << stats.missed << " mode_notifications="
           << stats.mode_notifications << " found=" << stats.found << " lost=" << stats.lost
           << " calls_ok=" << stats.calls_ok << " calls_unavailable=" << stats.calls_unavailable
           << " calls_timeout=" << stats.calls_timeout << " calls_other_error=" << stats.calls_other_error
           << " stress_failures=" << stress_failures;
    kLog.LogInfo() << result.str();
    ara::core::Deinitialize();

    if (opt.duration_s > 0) return pass ? 0 : 2;
    return 0;
}
