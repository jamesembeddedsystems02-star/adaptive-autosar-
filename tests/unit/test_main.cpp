// Unit tests for the parts that do not need a network: SOME/IP serialization,
// RadarService data types, Result/Future semantics and the instance manifest.
// Dependency-free on purpose (no GoogleTest) so it builds on a bare VM.

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "ara/com/someip/serializer.h"
#include "ara/core/future.h"
#include "ara/core/instance_specifier.h"
#include "ara/core/result.h"
#include "radar/radar_service_deployment.h"
#include "radar/radar_service_types.h"

namespace {

int g_failures = 0;
int g_checks = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            ++g_failures;                                                        \
            std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
        }                                                                        \
    } while (0)

using ara::com::someip::Bytes;
using ara::com::someip::Reader;
using ara::com::someip::Writer;
namespace ser = radar::serialization;

void TestBigEndianIntegers() {
    Writer w;
    w.WriteU8(0xAB);
    w.WriteU16(0x1234);
    w.WriteU32(0xDEADBEEF);
    w.WriteU64(0x0102030405060708ULL);
    const Bytes expected = {0xAB, 0x12, 0x34, 0xDE, 0xAD, 0xBE, 0xEF, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};
    CHECK(w.Data() == expected);

    Reader r(w.Data());
    CHECK(r.ReadU8() == 0xAB);
    CHECK(r.ReadU16() == 0x1234);
    CHECK(r.ReadU32() == 0xDEADBEEF);
    CHECK(r.ReadU64() == 0x0102030405060708ULL);
    CHECK(r.Ok());
    CHECK(r.AtEnd());
}

void TestFloatIsIeee754BigEndian() {
    Writer w;
    w.WriteF32(1.0F);   // 0x3F800000
    w.WriteF32(-2.5F);  // 0xC0200000
    const Bytes expected = {0x3F, 0x80, 0x00, 0x00, 0xC0, 0x20, 0x00, 0x00};
    CHECK(w.Data() == expected);
    Reader r(w.Data());
    CHECK(r.ReadF32() == 1.0F);
    CHECK(r.ReadF32() == -2.5F);
}

void TestBool() {
    Writer w;
    w.WriteBool(true);
    w.WriteBool(false);
    CHECK((w.Data() == Bytes{0x01, 0x00}));
}

void TestArrayLengthFieldCountsBytes() {
    Writer w;
    const std::vector<std::uint16_t> items = {0x0102, 0x0304, 0x0506};
    w.WriteArray(items, [](Writer& wr, std::uint16_t v) { wr.WriteU16(v); });
    // 3 elements * 2 bytes = 6 -> length field 0x00000006
    const Bytes expected = {0x00, 0x00, 0x00, 0x06, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06};
    CHECK(w.Data() == expected);

    Reader r(w.Data());
    auto back = r.ReadArray<std::uint16_t>([](Reader& rd) { return rd.ReadU16(); });
    CHECK(r.Ok());
    CHECK(back == items);
}

void TestEmptyArray() {
    Writer w;
    w.WriteArray(std::vector<std::uint32_t>{}, [](Writer& wr, std::uint32_t v) { wr.WriteU32(v); });
    CHECK((w.Data() == Bytes{0, 0, 0, 0}));
    Reader r(w.Data());
    auto back = r.ReadArray<std::uint32_t>([](Reader& rd) { return rd.ReadU32(); });
    CHECK(r.Ok());
    CHECK(back.empty());
}

void TestReaderRejectsTruncatedData() {
    const Bytes three = {0x00, 0x01, 0x02};
    Reader r(three);
    r.ReadU32();
    CHECK(!r.Ok());

    // Array claims 100 bytes but only 2 follow.
    const Bytes bad_array = {0x00, 0x00, 0x00, 0x64, 0xAA, 0xBB};
    Reader r2(bad_array);
    r2.ReadArray<std::uint8_t>([](Reader& rd) { return rd.ReadU8(); });
    CHECK(!r2.Ok());

    // Array length not a multiple of the element size (3 bytes of uint16).
    const Bytes odd_array = {0x00, 0x00, 0x00, 0x03, 0x00, 0x01, 0x02};
    Reader r3(odd_array);
    r3.ReadArray<std::uint16_t>([](Reader& rd) { return rd.ReadU16(); });
    CHECK(!r3.Ok());
}

radar::ObjectList SampleList(std::size_t n) {
    radar::ObjectList list;
    list.cycle_counter = 4242;
    list.timestamp_ns = 1765584000123456789ULL;
    for (std::size_t i = 0; i < n; ++i) {
        radar::RadarObject o;
        o.id = static_cast<std::uint16_t>(i + 1);
        o.object_class = static_cast<radar::ObjectClass>(i % 5);
        o.range_m = 10.5F + static_cast<float>(i);
        o.azimuth_deg = -12.25F + static_cast<float>(i);
        o.radial_velocity_mps = -3.75F;
        o.rcs_dbsm = 7.0F;
        list.objects.push_back(o);
    }
    return list;
}

void TestObjectListRoundTripAndSize() {
    for (std::size_t n : {0U, 1U, 6U, 64U}) {
        const auto list = SampleList(n);
        const Bytes wire = ser::Serialize(list);
        // u32 cycle + u64 timestamp + u32 length + n * (u16 + u8 + 4 * f32 = 19 bytes)
        CHECK(wire.size() == 4 + 8 + 4 + n * 19);
        auto back = ser::DeserializeObjectList(wire);
        CHECK(back.has_value());
        if (!back) continue;
        CHECK(back->cycle_counter == list.cycle_counter);
        CHECK(back->timestamp_ns == list.timestamp_ns);
        CHECK(back->objects.size() == n);
        for (std::size_t i = 0; i < n && i < back->objects.size(); ++i) {
            CHECK(back->objects[i].id == list.objects[i].id);
            CHECK(back->objects[i].object_class == list.objects[i].object_class);
            CHECK(back->objects[i].range_m == list.objects[i].range_m);
            CHECK(back->objects[i].azimuth_deg == list.objects[i].azimuth_deg);
        }
    }
}

void TestObjectListRejectsMalformed() {
    Bytes wire = ser::Serialize(SampleList(3));
    Bytes truncated(wire.begin(), wire.end() - 1);
    CHECK(!ser::DeserializeObjectList(truncated).has_value());
    Bytes trailing = wire;
    trailing.push_back(0x00);
    CHECK(!ser::DeserializeObjectList(trailing).has_value());
    CHECK(!ser::DeserializeObjectList(Bytes{}).has_value());
}

void TestRadarModeAndCalibrate() {
    for (auto m : {radar::RadarMode::kStandby, radar::RadarMode::kShortRange, radar::RadarMode::kLongRange}) {
        auto back = ser::DeserializeRadarMode(ser::Serialize(m));
        CHECK(back.has_value() && *back == m);
    }
    CHECK(!ser::DeserializeRadarMode(Bytes{0x07}).has_value());  // out-of-range enum value
    CHECK(!ser::DeserializeRadarMode(Bytes{}).has_value());

    auto in = ser::DeserializeCalibrateInput(ser::SerializeCalibrateInput(1.5F));
    CHECK(in.has_value() && *in == 1.5F);

    radar::CalibrateOutput out{true, -0.75F};
    const Bytes wire = ser::Serialize(out);
    CHECK(wire.size() == 5);
    auto back = ser::DeserializeCalibrateOutput(wire);
    CHECK(back.has_value() && back->success && back->applied_offset_deg == -0.75F);
}

void TestResult() {
    ara::core::Result<int> ok(5);
    CHECK(ok.HasValue());
    CHECK(ok.Value() == 5);
    CHECK(ok.ValueOr(9) == 5);

    ara::core::Result<int> err(radar::MakeErrorCode(radar::RadarErrc::kOffsetOutOfRange));
    CHECK(!err.HasValue());
    CHECK(err.ValueOr(9) == 9);
    CHECK(err.Error().Domain() == radar::kRadarErrorDomainId);
    bool threw = false;
    try {
        (void)err.ValueOrThrow();
    } catch (const ara::core::ResultException& e) {
        threw = e.Error().Value() == static_cast<int>(radar::RadarErrc::kOffsetOutOfRange);
    }
    CHECK(threw);

    ara::core::Result<void> v;
    CHECK(v.HasValue());
}

void TestFuturePromise() {
    ara::core::Promise<int> p;
    auto f = p.get_future();
    CHECK(f.wait_for(std::chrono::milliseconds(1)) == ara::core::future_status::timeout);
    std::thread t([&p] { p.set_value(42); });
    CHECK(f.wait_for(std::chrono::seconds(2)) == ara::core::future_status::ready);
    CHECK(f.get() == 42);
    t.join();

    auto ef = ara::core::MakeErrorFuture<int>(radar::MakeErrorCode(radar::RadarErrc::kOffsetOutOfRange));
    auto r = ef.GetResult();
    CHECK(!r.HasValue());
    CHECK(radar::Describe(r.Error()).Message() == "OffsetOutOfRange");
}

void TestInstanceManifest() {
    using ara::core::InstanceSpecifier;
    auto p = radar::deployment::ResolveInstance(InstanceSpecifier("RadarProvider/RadarSwc/PPort_RadarService"));
    auto r = radar::deployment::ResolveInstance(InstanceSpecifier("FusionConsumer/FusionSwc/RPort_RadarService"));
    CHECK(p.has_value() && *p == 0x0001);
    CHECK(r.has_value() && *r == 0x0001);
    CHECK(!radar::deployment::ResolveInstance(InstanceSpecifier("Nope/Nope/Nope")).has_value());
    CHECK((radar::deployment::kEventObjectList & 0x8000) != 0);  // event IDs have bit 15 set
    CHECK((radar::deployment::kFieldModeNotifier & 0x8000) != 0);
    CHECK((radar::deployment::kMethodCalibrate & 0x8000) == 0);  // method IDs do not
}

}  // namespace

int main() {
    const std::vector<std::pair<const char*, std::function<void()>>> tests = {
        {"big endian integers", TestBigEndianIntegers},
        {"float32 IEEE 754 big endian", TestFloatIsIeee754BigEndian},
        {"bool encoding", TestBool},
        {"array length field counts bytes", TestArrayLengthFieldCountsBytes},
        {"empty array", TestEmptyArray},
        {"reader rejects truncated data", TestReaderRejectsTruncatedData},
        {"ObjectList round trip + wire size", TestObjectListRoundTripAndSize},
        {"ObjectList rejects malformed payloads", TestObjectListRejectsMalformed},
        {"RadarMode / Calibrate (de)serialization", TestRadarModeAndCalibrate},
        {"ara::core::Result", TestResult},
        {"ara::core::Future / Promise", TestFuturePromise},
        {"instance manifest + ID conventions", TestInstanceManifest},
    };
    for (const auto& [name, fn] : tests) {
        const int before = g_failures;
        fn();
        std::printf("[%s] %s\n", g_failures == before ? "PASS" : "FAIL", name);
    }
    std::printf("\n%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
