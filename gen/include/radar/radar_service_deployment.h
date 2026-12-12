// ---------------------------------------------------------------------------
// Generated-style SOME/IP deployment for RadarService.
// Source: SomeipServiceInterfaceDeployment "RadarService_SomeipDeployment" and
// the service instance manifest in model/RadarService.arxml.
// Keep these IDs in sync with config/*/ (vsomeip JSON) and the ARXML.
// ---------------------------------------------------------------------------
#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

#include "ara/com/someip/binding.h"
#include "ara/core/instance_specifier.h"

namespace radar::deployment {

// SomeipServiceInterfaceDeployment
inline constexpr std::uint16_t kServiceId = 0x4001;
inline constexpr std::uint8_t kMajorVersion = 1;
inline constexpr std::uint32_t kMinorVersion = 0;

// Event ObjectList (event IDs have bit 15 set)
inline constexpr std::uint16_t kEventObjectList = 0x8001;
inline constexpr std::uint16_t kEventGroupObjects = 0x0001;

// Method Calibrate
inline constexpr std::uint16_t kMethodCalibrate = 0x0001;

// Field Mode: getter, setter, notifier
inline constexpr std::uint16_t kFieldModeGetter = 0x0002;
inline constexpr std::uint16_t kFieldModeSetter = 0x0003;
inline constexpr std::uint16_t kFieldModeNotifier = 0x8002;
inline constexpr std::uint16_t kEventGroupMode = 0x0002;

inline ara::com::someip::ServiceInstance MakeServiceInstance(std::uint16_t instance_id) {
    return {kServiceId, instance_id, kMajorVersion, kMinorVersion};
}

// Service instance manifest: PortPrototype (InstanceSpecifier) -> SOME/IP instance ID.
inline std::optional<std::uint16_t> ResolveInstance(const ara::core::InstanceSpecifier& specifier) {
    static constexpr std::pair<std::string_view, std::uint16_t> kMapping[] = {
        {"RadarProvider/RadarSwc/PPort_RadarService", 0x0001},  // ProvidedSomeipServiceInstance
        {"FusionConsumer/FusionSwc/RPort_RadarService", 0x0001},  // RequiredSomeipServiceInstance
    };
    for (const auto& [path, instance] : kMapping) {
        if (specifier.ToString() == path) return instance;
    }
    return std::nullopt;
}

}  // namespace radar::deployment
