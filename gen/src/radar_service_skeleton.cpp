#include "radar/radar_service_skeleton.h"

#include <stdexcept>
#include <string>

namespace radar::skeleton {
namespace {

using ara::com::someip::Bytes;
namespace dep = radar::deployment;
namespace ser = radar::serialization;

ara::com::someip::ServiceInstance ResolveOrThrow(const ara::core::InstanceSpecifier& specifier) {
    auto instance = dep::ResolveInstance(specifier);
    if (!instance) {
        throw std::invalid_argument("InstanceSpecifier not in service instance manifest: " +
                                    std::string(specifier.ToString()));
    }
    return dep::MakeServiceInstance(*instance);
}

}  // namespace

RadarServiceSkeleton::RadarServiceSkeleton(const ara::core::InstanceSpecifier& specifier,
                                           ara::com::MethodCallProcessingMode /*mode*/)
    : instance_(ResolveOrThrow(specifier)),
      events{{instance_, dep::kEventObjectList, dep::kEventGroupObjects,
              [](const ObjectList& v) { return ser::Serialize(v); }}},
      fields{{instance_, dep::kFieldModeGetter, dep::kFieldModeSetter, dep::kFieldModeNotifier, dep::kEventGroupMode,
              [](const RadarMode& v) { return ser::Serialize(v); },
              [](const Bytes& b) { return ser::DeserializeRadarMode(b); }}} {}

RadarServiceSkeleton::~RadarServiceSkeleton() {
    if (offered_) StopOfferService();
}

ara::core::Result<void> RadarServiceSkeleton::OfferService() {
    if (offered_) return {};
    auto& binding = ara::com::someip::Binding::Get();

    binding.RegisterMethodHandler(instance_, dep::kMethodCalibrate,
                                  [this](const Bytes& request) -> ara::core::Result<Bytes> {
                                      auto offset = ser::DeserializeCalibrateInput(request);
                                      if (!offset) return MakeErrorCode(ara::com::ComErrc::kDeserializationFailure);
                                      auto result = Calibrate(*offset).GetResult();
                                      if (!result.HasValue()) return result.Error();
                                      return ser::Serialize(result.Value());
                                  });

    events.ObjectList.Offer();
    if (auto r = fields.Mode.Offer(); !r.HasValue()) return r;  // needs an initial value (Update)

    binding.OfferService(instance_);
    offered_ = true;
    return {};
}

void RadarServiceSkeleton::StopOfferService() {
    if (!offered_) return;
    auto& binding = ara::com::someip::Binding::Get();
    binding.StopOfferService(instance_);
    binding.UnregisterMethodHandler(instance_, dep::kMethodCalibrate);
    events.ObjectList.StopOffer();
    fields.Mode.StopOffer();
    offered_ = false;
}

}  // namespace radar::skeleton
