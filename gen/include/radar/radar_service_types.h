// ---------------------------------------------------------------------------
// Generated-style code for ServiceInterface /RadarDemo/ServiceInterfaces/RadarService
// (see model/RadarService.arxml). Hand-written to look like what an ara::com
// generator emits: data types, ApApplicationErrors and SOME/IP serializers.
// ---------------------------------------------------------------------------
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "ara/com/someip/serializer.h"
#include "ara/core/error_code.h"

namespace radar {

enum class ObjectClass : std::uint8_t { kUnknown = 0, kCar = 1, kTruck = 2, kPedestrian = 3, kCyclist = 4 };

struct RadarObject {
    std::uint16_t id = 0;
    ObjectClass object_class = ObjectClass::kUnknown;
    float range_m = 0.0F;
    float azimuth_deg = 0.0F;
    float radial_velocity_mps = 0.0F;
    float rcs_dbsm = 0.0F;
};

struct ObjectList {
    std::uint32_t cycle_counter = 0;
    std::uint64_t timestamp_ns = 0;
    std::vector<RadarObject> objects;
};

enum class RadarMode : std::uint8_t { kStandby = 0, kShortRange = 1, kLongRange = 2 };

// Output of method Calibrate.
struct CalibrateOutput {
    bool success = false;
    float applied_offset_deg = 0.0F;
};

inline const char* ToString(RadarMode mode) {
    switch (mode) {
        case RadarMode::kStandby: return "Standby";
        case RadarMode::kShortRange: return "ShortRange";
        case RadarMode::kLongRange: return "LongRange";
    }
    return "Invalid";
}

inline const char* ToString(ObjectClass c) {
    switch (c) {
        case ObjectClass::kUnknown: return "Unknown";
        case ObjectClass::kCar: return "Car";
        case ObjectClass::kTruck: return "Truck";
        case ObjectClass::kPedestrian: return "Pedestrian";
        case ObjectClass::kCyclist: return "Cyclist";
    }
    return "Invalid";
}

// ---------------------------------------------------------------- ApApplicationErrors
// ApApplicationErrorDomain "RadarErrorDomain" (model/RadarService.arxml).
enum class RadarErrc : ara::core::CodeType {
    kOffsetOutOfRange = 1,  // Calibrate: |offset| exceeds the allowed window
};

inline constexpr ara::core::ErrorDomainIdType kRadarErrorDomainId = 0x8000000000004001ULL;
inline constexpr float kMaxCalibrationOffsetDeg = 5.0F;

inline ara::core::ErrorCode MakeErrorCode(RadarErrc code) {
    switch (code) {
        case RadarErrc::kOffsetOutOfRange:
            return {static_cast<ara::core::CodeType>(code), kRadarErrorDomainId, "OffsetOutOfRange"};
    }
    return {static_cast<ara::core::CodeType>(code), kRadarErrorDomainId, "Unknown RadarErrc"};
}

// Gives errors received over the wire their readable names.
inline ara::core::ErrorCode Describe(const ara::core::ErrorCode& error) {
    if (error.Domain() == kRadarErrorDomainId) return MakeErrorCode(static_cast<RadarErrc>(error.Value()));
    return error;
}

// ---------------------------------------------------------------- SOME/IP serialization
namespace serialization {

using ara::com::someip::Bytes;
using ara::com::someip::Reader;
using ara::com::someip::Writer;

inline void Write(Writer& w, const RadarObject& o) {
    w.WriteU16(o.id);
    w.WriteU8(static_cast<std::uint8_t>(o.object_class));
    w.WriteF32(o.range_m);
    w.WriteF32(o.azimuth_deg);
    w.WriteF32(o.radial_velocity_mps);
    w.WriteF32(o.rcs_dbsm);
}

inline RadarObject ReadRadarObject(Reader& r) {
    RadarObject o;
    o.id = r.ReadU16();
    o.object_class = static_cast<ObjectClass>(r.ReadU8());
    o.range_m = r.ReadF32();
    o.azimuth_deg = r.ReadF32();
    o.radial_velocity_mps = r.ReadF32();
    o.rcs_dbsm = r.ReadF32();
    return o;
}

inline Bytes Serialize(const ObjectList& list) {
    Writer w;
    w.WriteU32(list.cycle_counter);
    w.WriteU64(list.timestamp_ns);
    w.WriteArray(list.objects, [](Writer& wr, const RadarObject& o) { Write(wr, o); });
    return w.Take();
}

inline std::optional<ObjectList> DeserializeObjectList(const Bytes& bytes) {
    Reader r(bytes);
    ObjectList list;
    list.cycle_counter = r.ReadU32();
    list.timestamp_ns = r.ReadU64();
    list.objects = r.ReadArray<RadarObject>([](Reader& rd) { return ReadRadarObject(rd); });
    if (!r.Ok() || !r.AtEnd()) return std::nullopt;
    return list;
}

inline Bytes Serialize(RadarMode mode) {
    Writer w;
    w.WriteU8(static_cast<std::uint8_t>(mode));
    return w.Take();
}

inline std::optional<RadarMode> DeserializeRadarMode(const Bytes& bytes) {
    Reader r(bytes);
    const std::uint8_t raw = r.ReadU8();
    if (!r.Ok() || !r.AtEnd() || raw > static_cast<std::uint8_t>(RadarMode::kLongRange)) return std::nullopt;
    return static_cast<RadarMode>(raw);
}

// Calibrate IN arguments
inline Bytes SerializeCalibrateInput(float azimuth_offset_deg) {
    Writer w;
    w.WriteF32(azimuth_offset_deg);
    return w.Take();
}

inline std::optional<float> DeserializeCalibrateInput(const Bytes& bytes) {
    Reader r(bytes);
    const float offset = r.ReadF32();
    if (!r.Ok() || !r.AtEnd()) return std::nullopt;
    return offset;
}

// Calibrate OUT arguments
inline Bytes Serialize(const CalibrateOutput& out) {
    Writer w;
    w.WriteBool(out.success);
    w.WriteF32(out.applied_offset_deg);
    return w.Take();
}

inline std::optional<CalibrateOutput> DeserializeCalibrateOutput(const Bytes& bytes) {
    Reader r(bytes);
    CalibrateOutput out;
    out.success = r.ReadBool();
    out.applied_offset_deg = r.ReadF32();
    if (!r.Ok() || !r.AtEnd()) return std::nullopt;
    return out;
}

}  // namespace serialization
}  // namespace radar
