// SOME/IP network binding for the ara::com shim, implemented on top of the
// COVESA vsomeip stack. Generated proxies and skeletons talk only to this
// class; applications never touch vsomeip directly.
//
// One Binding (one vsomeip application) exists per process, just as a real
// ara::com runtime owns one communication endpoint per executable.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <condition_variable>

#include "ara/com/someip/serializer.h"
#include "ara/com/types.h"
#include "ara/core/future.h"
#include "ara/core/result.h"

namespace vsomeip_v3 {
class application;
class message;
}  // namespace vsomeip_v3

namespace ara::com::someip {

struct ServiceInstance {
    std::uint16_t service_id;
    std::uint16_t instance_id;
    std::uint8_t major_version;
    std::uint32_t minor_version;
};

// Provider side: returns the serialized response payload, or an ErrorCode that
// is sent back to the caller as a SOME/IP ERROR message (return code E_NOT_OK).
using MethodHandler = std::function<ara::core::Result<Bytes>(const Bytes& request)>;
using EventHandler = std::function<void(const Bytes& payload)>;
using AvailabilityHandler = std::function<void(bool available)>;
using SubscriptionStatusHandler = std::function<void(bool subscribed)>;

class Binding final {
public:
    static Binding& Get();

    ara::core::Result<void> Start(const std::string& application_name);
    void Stop();
    bool IsRunning() const noexcept { return running_; }

    // ---------------- provider side ----------------
    void RegisterMethodHandler(const ServiceInstance& si, std::uint16_t method_id, MethodHandler handler);
    void UnregisterMethodHandler(const ServiceInstance& si, std::uint16_t method_id);
    void OfferEvent(const ServiceInstance& si, std::uint16_t event_id, std::uint16_t eventgroup_id, bool is_field);
    void OfferService(const ServiceInstance& si);
    void StopOfferService(const ServiceInstance& si);
    void Notify(const ServiceInstance& si, std::uint16_t event_id, const Bytes& payload);

    // ---------------- consumer side ----------------
    std::uint64_t AddAvailabilityListener(const ServiceInstance& si, AvailabilityHandler handler);
    void RemoveAvailabilityListener(std::uint64_t token);
    bool IsAvailable(const ServiceInstance& si) const;

    void Subscribe(const ServiceInstance& si, std::uint16_t event_id, std::uint16_t eventgroup_id, bool is_field,
                   EventHandler on_event, SubscriptionStatusHandler on_status);
    void Unsubscribe(const ServiceInstance& si, std::uint16_t event_id, std::uint16_t eventgroup_id);

    // Request/response over UDP. on_done runs on a vsomeip dispatcher thread with
    // the response payload, an ApApplicationError, or ComErrc::kServiceNotAvailable
    // if the service is (or becomes) unavailable before the response arrives.
    using CallCompletion = std::function<void(ara::core::Result<Bytes>)>;
    void CallAsync(const ServiceInstance& si, std::uint16_t method_id, const Bytes& payload, CallCompletion on_done);

    // Typed convenience wrapper: decode turns the response payload into T.
    template <typename T, typename Decode>
    ara::core::Future<T> Call(const ServiceInstance& si, std::uint16_t method_id, const Bytes& payload,
                              Decode decode) {
        auto promise = std::make_shared<ara::core::Promise<T>>();
        auto future = promise->get_future();
        CallAsync(si, method_id, payload, [promise, decode](ara::core::Result<Bytes> response) {
            if (!response.HasValue()) {
                promise->SetError(response.Error());
            } else {
                promise->SetResult(decode(response.Value()));
            }
        });
        return future;
    }

private:
    Binding() = default;
    using Key = std::uint32_t;  // service << 16 | instance
    static Key MakeKey(const ServiceInstance& si) {
        return (static_cast<Key>(si.service_id) << 16) | si.instance_id;
    }

    void OnConsumerMessage(const std::shared_ptr<vsomeip_v3::message>& msg);
    void OnAvailability(const ServiceInstance& si, bool available);
    void FailPendingCalls(Key key);

    std::shared_ptr<vsomeip_v3::application> app_;
    std::thread worker_;
    std::atomic<bool> running_{false};

    std::mutex state_mutex_;
    std::condition_variable state_cv_;
    bool registered_ = false;

    mutable std::mutex mutex_;
    std::uint64_t next_token_ = 1;
    std::map<Key, ServiceInstance> requested_;                               // consumer side
    std::set<Key> available_;
    std::map<std::uint64_t, std::pair<Key, AvailabilityHandler>> availability_listeners_;
    std::map<std::tuple<Key, std::uint16_t>, std::pair<EventHandler, SubscriptionStatusHandler>> subscriptions_;

    std::mutex pending_mutex_;
    struct PendingCall {
        Key key;
        CallCompletion on_done;
    };
    std::map<std::uint16_t, PendingCall> pending_;  // by SOME/IP session ID
};

}  // namespace ara::com::someip
