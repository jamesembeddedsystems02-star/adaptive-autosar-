// ---------------------------------------------------------------------------
// Generated-style proxy for RadarService (consumer side).
// ---------------------------------------------------------------------------
#pragma once

#include <cstdint>
#include <memory>
#include <mutex>

#include "ara/com/proxy_event.h"
#include "ara/com/types.h"
#include "ara/core/future.h"
#include "ara/core/instance_specifier.h"
#include "ara/core/result.h"
#include "radar/radar_service_deployment.h"
#include "radar/radar_service_types.h"

namespace radar::proxy {

class RadarServiceProxy {
public:
    class HandleType {
    public:
        explicit HandleType(std::uint16_t instance_id = 0) : instance_id_(instance_id) {}
        std::uint16_t GetInstanceId() const noexcept { return instance_id_; }
        bool operator==(const HandleType& other) const noexcept { return instance_id_ == other.instance_id_; }

    private:
        std::uint16_t instance_id_;
    };

    using ObjectListEvent = ara::com::internal::ProxyEvent<ObjectList>;
    using ModeField = ara::com::internal::ProxyField<RadarMode>;

    class CalibrateMethod {
    public:
        explicit CalibrateMethod(const ara::com::someip::ServiceInstance& si) : si_(si) {}
        // Fails with RadarErrc::kOffsetOutOfRange or ComErrc::kServiceNotAvailable.
        ara::core::Future<CalibrateOutput> operator()(float azimuth_offset_deg);

    private:
        ara::com::someip::ServiceInstance si_;
    };

    // The handler is called whenever the set of matching instances changes
    // (an empty container means the service disappeared).
    static ara::core::Result<ara::com::FindServiceHandle> StartFindService(
        ara::com::FindServiceHandler<HandleType> handler, const ara::core::InstanceSpecifier& specifier);
    static void StopFindService(ara::com::FindServiceHandle handle);

    explicit RadarServiceProxy(const HandleType& handle);
    ~RadarServiceProxy();
    RadarServiceProxy(const RadarServiceProxy&) = delete;
    RadarServiceProxy& operator=(const RadarServiceProxy&) = delete;

    const HandleType& GetHandle() const noexcept { return handle_; }

private:
    HandleType handle_;
    ara::com::someip::ServiceInstance instance_;  // declared before events/methods/fields on purpose

public:
    struct Events {
        ObjectListEvent ObjectList;
    } events;

    struct Methods {
        CalibrateMethod Calibrate;
    } methods;

    struct Fields {
        ModeField Mode;
    } fields;

private:
    struct Liveness {
        std::mutex mutex;
        bool alive = true;
    };
    std::shared_ptr<Liveness> liveness_;
    std::uint64_t availability_token_ = 0;
};

}  // namespace radar::proxy
