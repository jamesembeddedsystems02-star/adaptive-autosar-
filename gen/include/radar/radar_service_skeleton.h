// ---------------------------------------------------------------------------
// Generated-style skeleton for RadarService (provider side).
// The application derives from RadarServiceSkeleton, implements the methods,
// sets initial field values and calls OfferService().
// ---------------------------------------------------------------------------
#pragma once

#include "ara/com/skeleton_event.h"
#include "ara/com/types.h"
#include "ara/core/future.h"
#include "ara/core/instance_specifier.h"
#include "ara/core/result.h"
#include "radar/radar_service_deployment.h"
#include "radar/radar_service_types.h"

namespace radar::skeleton {

class RadarServiceSkeleton {
public:
    using ObjectListEvent = ara::com::internal::SkeletonEvent<ObjectList>;
    using ModeField = ara::com::internal::SkeletonField<RadarMode>;

    // Throws std::invalid_argument if the specifier is not in the instance manifest.
    // Only kEvent processing is implemented: method calls run on the binding's
    // dispatcher thread as they arrive.
    explicit RadarServiceSkeleton(const ara::core::InstanceSpecifier& specifier,
                                  ara::com::MethodCallProcessingMode mode = ara::com::MethodCallProcessingMode::kEvent);
    virtual ~RadarServiceSkeleton();
    RadarServiceSkeleton(const RadarServiceSkeleton&) = delete;
    RadarServiceSkeleton& operator=(const RadarServiceSkeleton&) = delete;

    ara::core::Result<void> OfferService();
    void StopOfferService();

    // ---- methods (implemented by the application) ----
    // May fail with RadarErrc::kOffsetOutOfRange.
    virtual ara::core::Future<CalibrateOutput> Calibrate(float azimuth_offset_deg) = 0;

private:
    ara::com::someip::ServiceInstance instance_;  // declared before events/fields on purpose

public:
    struct Events {
        ObjectListEvent ObjectList;
    } events;

    struct Fields {
        ModeField Mode;
    } fields;

private:
    bool offered_ = false;
};

}  // namespace radar::skeleton
