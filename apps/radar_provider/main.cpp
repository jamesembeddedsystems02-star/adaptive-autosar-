// RadarProvider executable (VM1).
// Offers RadarService over SOME/IP:
//   event  ObjectList  - simulated radar detections every --cycle-ms (default 100 ms)
//   method Calibrate   - applies an azimuth offset, rejects |offset| > 5 deg
//   field  Mode        - Standby / ShortRange / LongRange, changes what the radar "sees"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <random>
#include <vector>

#include "app_util.h"
#include "ara/core/initialization.h"
#include "ara/log/logging.h"
#include "radar/radar_service_skeleton.h"

namespace {

const auto kLog = ara::log::CreateLogger("RADR");
constexpr float kPi = 3.14159265F;

class RadarServiceImpl final : public radar::skeleton::RadarServiceSkeleton {
public:
    using RadarServiceSkeleton::RadarServiceSkeleton;

    ara::core::Future<radar::CalibrateOutput> Calibrate(float azimuth_offset_deg) override {
        if (std::fabs(azimuth_offset_deg) > radar::kMaxCalibrationOffsetDeg) {
            kLog.LogWarn() << "Calibrate(" << azimuth_offset_deg << " deg) rejected: OffsetOutOfRange";
            return ara::core::MakeErrorFuture<radar::CalibrateOutput>(
                radar::MakeErrorCode(radar::RadarErrc::kOffsetOutOfRange));
        }
        offset_deg_ = azimuth_offset_deg;
        kLog.LogInfo() << "Calibrate(" << azimuth_offset_deg << " deg) applied";
        return ara::core::MakeReadyFuture(radar::CalibrateOutput{true, azimuth_offset_deg});
    }

    float OffsetDeg() const { return offset_deg_; }

private:
    std::atomic<float> offset_deg_{0.0F};
};

// A handful of targets moving relative to the ego vehicle in a 2D plane
// (x forward, y left, metres). Targets that leave the scene re-enter far ahead.
class SceneSimulator {
public:
    SceneSimulator() {
        targets_ = {
            {1, radar::ObjectClass::kCar, 35.0F, 1.5F, -4.0F, 0.0F, 10.0F},
            {2, radar::ObjectClass::kTruck, 80.0F, -3.5F, -1.5F, 0.0F, 20.0F},
            {3, radar::ObjectClass::kPedestrian, 18.0F, 6.0F, -0.5F, -1.2F, -5.0F},
            {4, radar::ObjectClass::kCyclist, 25.0F, -5.0F, -2.0F, 0.6F, 0.0F},
            {5, radar::ObjectClass::kCar, 150.0F, 0.0F, -8.0F, 0.0F, 10.0F},
            {6, radar::ObjectClass::kCar, 60.0F, 3.5F, 2.0F, 0.0F, 10.0F},
        };
    }

    std::vector<radar::RadarObject> Step(float dt_s, radar::RadarMode mode, float offset_deg) {
        std::vector<radar::RadarObject> detections;
        float max_range = 0.0F;
        float half_fov = 0.0F;
        switch (mode) {
            case radar::RadarMode::kStandby: return detections;  // not transmitting
            case radar::RadarMode::kShortRange: max_range = 70.0F; half_fov = 60.0F; break;
            case radar::RadarMode::kLongRange: max_range = 200.0F; half_fov = 10.0F; break;
        }

        for (auto& t : targets_) {
            t.x += t.vx * dt_s;
            t.y += t.vy * dt_s;
            if (t.x < 2.0F || t.x > 220.0F || std::fabs(t.y) > 40.0F) {  // respawn ahead
                t.x = 120.0F + static_cast<float>(t.id) * 12.0F;
                t.y = (static_cast<float>(t.id % 3) - 1.0F) * 3.5F;
            }
            const float range = std::sqrt(t.x * t.x + t.y * t.y);
            const float azimuth = std::atan2(t.y, t.x) * 180.0F / kPi;
            if (range > max_range || std::fabs(azimuth) > half_fov) continue;

            radar::RadarObject o;
            o.id = t.id;
            o.object_class = t.cls;
            o.range_m = range + noise_(rng_) * 0.1F;
            o.azimuth_deg = azimuth + offset_deg + noise_(rng_) * 0.2F;
            o.radial_velocity_mps = (t.x * t.vx + t.y * t.vy) / range;
            o.rcs_dbsm = t.rcs + noise_(rng_);
            detections.push_back(o);
        }
        std::sort(detections.begin(), detections.end(),
                  [](const auto& a, const auto& b) { return a.range_m < b.range_m; });
        return detections;
    }

private:
    struct Target {
        std::uint16_t id;
        radar::ObjectClass cls;
        float x, y, vx, vy, rcs;
    };
    std::vector<Target> targets_;
    std::mt19937 rng_{42};
    std::normal_distribution<float> noise_{0.0F, 1.0F};
};

std::uint64_t NowNs() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count());
}

}  // namespace

int main(int argc, char** argv) {
    const auto opt = demo::ParseOptions(argc, argv);
    demo::InstallSignalHandlers();

    if (auto r = ara::core::Initialize(); !r.HasValue()) {
        kLog.LogError() << "ara::core::Initialize failed: " << r.Error().Message();
        return 1;
    }

    int exit_code = 0;
    {
        RadarServiceImpl service(ara::core::InstanceSpecifier("RadarProvider/RadarSwc/PPort_RadarService"));

        std::atomic<radar::RadarMode> mode{radar::RadarMode::kShortRange};
        service.fields.Mode.Update(mode.load());  // a field needs an initial value before OfferService
        service.fields.Mode.RegisterSetHandler([&mode](const radar::RadarMode& requested) {
            kLog.LogInfo() << "Mode set: " << radar::ToString(mode.load()) << " -> " << radar::ToString(requested);
            mode = requested;
            return ara::core::MakeReadyFuture(requested);
        });

        if (auto r = service.OfferService(); !r.HasValue()) {
            kLog.LogError() << "OfferService failed: " << r.Error().Message();
            exit_code = 1;
        } else {
            kLog.LogInfo() << "RadarService offered, sending ObjectList every " << opt.cycle_ms << " ms";
            SceneSimulator scene;
            demo::Deadline deadline(opt.duration_s);
            const auto period = std::chrono::milliseconds(opt.cycle_ms);
            auto next = std::chrono::steady_clock::now();
            std::uint32_t cycle = 0;

            while (demo::ShouldRun(deadline)) {
                radar::ObjectList list;
                list.cycle_counter = ++cycle;
                list.timestamp_ns = NowNs();
                list.objects = scene.Step(static_cast<float>(opt.cycle_ms) / 1000.0F, mode.load(), service.OffsetDeg());
                service.events.ObjectList.Send(list);

                if (cycle % 20 == 0) {
                    kLog.LogInfo() << "cycle " << cycle << ": sent " << list.objects.size() << " objects (mode "
                                   << radar::ToString(mode.load()) << ", offset " << service.OffsetDeg() << " deg)";
                }
                next += period;
                const auto now = std::chrono::steady_clock::now();
                if (now > next + period) next = now;  // fell behind (e.g. VM paused): don't burst to catch up
                std::this_thread::sleep_until(next);
            }
            service.StopOfferService();
            kLog.LogInfo() << "stopped after " << cycle << " cycles";
        }
    }

    ara::core::Deinitialize();
    return exit_code;
}
