// Minimal subset of the ara::com types (AUTOSAR SWS Communication Management).
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include "ara/core/error_code.h"

namespace ara::com {

// Error domain for communication errors (values follow ara::com::ComErrc where
// one exists; the rest are local to this demo).
enum class ComErrc : ara::core::CodeType {
    kServiceNotAvailable = 1,
    kMaxSamplesReached = 2,
    kNetworkBindingFailure = 3,
    kCommunicationTimeout = 100,
    kDeserializationFailure = 101,
};

constexpr ara::core::ErrorDomainIdType kComErrorDomainId = 0x8000000000001267ULL;

ara::core::ErrorCode MakeErrorCode(ComErrc code);

enum class SubscriptionState { kSubscribed, kNotSubscribed, kSubscriptionPending };

enum class MethodCallProcessingMode { kPoll, kEvent, kEventSingleThread };

template <typename T>
using SamplePtr = std::unique_ptr<const T>;

template <typename HandleType>
using ServiceHandleContainer = std::vector<HandleType>;

template <typename HandleType>
using FindServiceHandler = std::function<void(ServiceHandleContainer<HandleType>)>;

using EventReceiveHandler = std::function<void()>;
using SubscriptionStateChangeHandler = std::function<void(SubscriptionState)>;

class FindServiceHandle final {
public:
    explicit FindServiceHandle(std::uint64_t id = 0) : id_(id) {}
    std::uint64_t Id() const noexcept { return id_; }
    bool operator==(const FindServiceHandle& other) const noexcept { return id_ == other.id_; }

private:
    std::uint64_t id_;
};

}  // namespace ara::com
