#include <chrono>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <string>

#include "ara/com/someip/binding.h"
#include "ara/com/types.h"
#include "ara/core/initialization.h"
#include "ara/log/logging.h"

namespace ara::log {

void Emit(LogLevel level, std::string_view context, const std::string& message) {
    static std::mutex mutex;
    static const char* const kNames[] = {"VERBOSE", "DEBUG", "INFO", "WARN", "ERROR", "FATAL"};

    const auto now = std::chrono::system_clock::now();
    const auto t = std::chrono::system_clock::to_time_t(now);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
    std::tm tm{};
    localtime_r(&t, &tm);

    std::lock_guard<std::mutex> lock(mutex);
    std::cout << std::put_time(&tm, "%H:%M:%S") << '.' << std::setw(3) << std::setfill('0') << ms
              << std::setfill(' ') << " [" << context << "] [" << kNames[static_cast<int>(level)] << "] " << message
              << std::endl;
}

}  // namespace ara::log

namespace ara::com {

ara::core::ErrorCode MakeErrorCode(ComErrc code) {
    const char* text = "unknown communication error";
    switch (code) {
        case ComErrc::kServiceNotAvailable: text = "service not available"; break;
        case ComErrc::kMaxSamplesReached: text = "max samples reached"; break;
        case ComErrc::kNetworkBindingFailure: text = "network binding failure"; break;
        case ComErrc::kCommunicationTimeout: text = "communication timeout"; break;
        case ComErrc::kDeserializationFailure: text = "payload deserialization failed"; break;
    }
    return {static_cast<ara::core::CodeType>(code), kComErrorDomainId, text};
}

}  // namespace ara::com

namespace ara::core {
namespace {

std::string ResolveApplicationName() {
    if (const char* env = std::getenv("VSOMEIP_APPLICATION_NAME"); env != nullptr && *env != '\0') return env;
    std::ifstream comm("/proc/self/comm");
    std::string name;
    std::getline(comm, name);
    return name;
}

}  // namespace

Result<void> Initialize() {
    return ara::com::someip::Binding::Get().Start(ResolveApplicationName());
}

Result<void> Deinitialize() {
    ara::com::someip::Binding::Get().Stop();
    return {};
}

}  // namespace ara::core
