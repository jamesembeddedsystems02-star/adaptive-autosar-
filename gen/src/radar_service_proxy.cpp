#include "radar/radar_service_proxy.h"

#include <utility>

namespace radar::proxy {
namespace {

using ara::com::someip::Bytes;
namespace dep = radar::deployment;
namespace ser = radar::serialization;

}  // namespace

ara::core::Future<CalibrateOutput> RadarServiceProxy::CalibrateMethod::operator()(float azimuth_offset_deg) {
    return ara::com::someip::Binding::Get().Call<CalibrateOutput>(
        si_, dep::kMethodCalibrate, ser::SerializeCalibrateInput(azimuth_offset_deg),
        [](const Bytes& response) -> ara::core::Result<CalibrateOutput> {
            if (auto out = ser::DeserializeCalibrateOutput(response)) return *out;
            return MakeErrorCode(ara::com::ComErrc::kDeserializationFailure);
        });
}

ara::core::Result<ara::com::FindServiceHandle> RadarServiceProxy::StartFindService(
    ara::com::FindServiceHandler<HandleType> handler, const ara::core::InstanceSpecifier& specifier) {
    auto instance = dep::ResolveInstance(specifier);
    if (!instance) return MakeErrorCode(ara::com::ComErrc::kNetworkBindingFailure);

    const std::uint16_t instance_id = *instance;
    const auto token = ara::com::someip::Binding::Get().AddAvailabilityListener(
        dep::MakeServiceInstance(instance_id), [handler = std::move(handler), instance_id](bool available) {
            ara::com::ServiceHandleContainer<HandleType> handles;
            if (available) handles.emplace_back(instance_id);
            handler(std::move(handles));
        });
    return ara::com::FindServiceHandle(token);
}

void RadarServiceProxy::StopFindService(ara::com::FindServiceHandle handle) {
    ara::com::someip::Binding::Get().RemoveAvailabilityListener(handle.Id());
}

RadarServiceProxy::RadarServiceProxy(const HandleType& handle)
    : handle_(handle),
      instance_(dep::MakeServiceInstance(handle.GetInstanceId())),
      events{{instance_, dep::kEventObjectList, dep::kEventGroupObjects, false,
              [](const Bytes& b) { return ser::DeserializeObjectList(b); }}},
      methods{CalibrateMethod(instance_)},
      fields{{instance_, dep::kFieldModeGetter, dep::kFieldModeSetter, dep::kFieldModeNotifier, dep::kEventGroupMode,
              [](const RadarMode& v) { return ser::Serialize(v); },
              [](const Bytes& b) { return ser::DeserializeRadarMode(b); }}},
      liveness_(std::make_shared<Liveness>()) {
    // Track availability so subscription states fall back to kSubscriptionPending
    // when the provider disappears; vsomeip re-subscribes when it returns.
    std::weak_ptr<Liveness> weak = liveness_;
    availability_token_ = ara::com::someip::Binding::Get().AddAvailabilityListener(
        instance_, [this, weak](bool available) {
            auto live = weak.lock();
            if (!live) return;
            std::lock_guard<std::mutex> lock(live->mutex);
            if (!live->alive) return;
            events.ObjectList.OnServiceAvailability(available);
            fields.Mode.OnServiceAvailability(available);
        });
}

RadarServiceProxy::~RadarServiceProxy() {
    {
        std::lock_guard<std::mutex> lock(liveness_->mutex);  // waits for an in-flight callback
        liveness_->alive = false;
    }
    ara::com::someip::Binding::Get().RemoveAvailabilityListener(availability_token_);
}

}  // namespace radar::proxy
