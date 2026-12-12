// Generic skeleton-side event and field implementations used by generated skeletons.
#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <utility>

#include "ara/com/proxy_event.h"  // Serializer / Deserializer aliases
#include "ara/com/someip/binding.h"
#include "ara/com/types.h"
#include "ara/core/future.h"
#include "ara/core/result.h"

namespace ara::com::internal {

template <typename T>
class SkeletonEvent {
public:
    SkeletonEvent(const someip::ServiceInstance& si, std::uint16_t event_id, std::uint16_t eventgroup_id,
                  Serializer<T> serialize)
        : si_(si), event_id_(event_id), eventgroup_id_(eventgroup_id), serialize_(std::move(serialize)) {}

    ara::core::Result<void> Send(const T& data) {
        if (!offered_) return MakeErrorCode(ComErrc::kServiceNotAvailable);
        someip::Binding::Get().Notify(si_, event_id_, serialize_(data));
        return {};
    }

    // Called by the generated skeleton from OfferService/StopOfferService.
    void Offer() {
        someip::Binding::Get().OfferEvent(si_, event_id_, eventgroup_id_, false);
        offered_ = true;
    }
    void StopOffer() { offered_ = false; }

private:
    someip::ServiceInstance si_;
    std::uint16_t event_id_;
    std::uint16_t eventgroup_id_;
    Serializer<T> serialize_;
    bool offered_ = false;
};

template <typename T>
class SkeletonField {
public:
    using GetHandler = std::function<ara::core::Future<T>()>;
    using SetHandler = std::function<ara::core::Future<T>(const T&)>;

    SkeletonField(const someip::ServiceInstance& si, std::uint16_t getter_id, std::uint16_t setter_id,
                  std::uint16_t notifier_id, std::uint16_t eventgroup_id, Serializer<T> serialize,
                  Deserializer<T> deserialize)
        : si_(si), getter_id_(getter_id), setter_id_(setter_id), notifier_id_(notifier_id),
          eventgroup_id_(eventgroup_id), serialize_(std::move(serialize)), deserialize_(std::move(deserialize)) {}

    // Stores the value and notifies subscribers (once offered).
    ara::core::Result<void> Update(const T& value) {
        bool offered = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            value_ = value;
            offered = offered_;
        }
        if (offered) someip::Binding::Get().Notify(si_, notifier_id_, serialize_(value));
        return {};
    }

    void RegisterGetHandler(GetHandler handler) {
        std::lock_guard<std::mutex> lock(mutex_);
        get_handler_ = std::move(handler);
    }

    // The set handler may accept, adjust or reject (SetError) the requested
    // value. The value it returns becomes the field value and is notified.
    void RegisterSetHandler(SetHandler handler) {
        std::lock_guard<std::mutex> lock(mutex_);
        set_handler_ = std::move(handler);
    }

    // A field must have an initial value before it is offered.
    ara::core::Result<void> Offer() {
        std::optional<T> initial;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            initial = value_;
        }
        if (!initial) return MakeErrorCode(ComErrc::kNetworkBindingFailure);

        auto& binding = someip::Binding::Get();
        binding.RegisterMethodHandler(si_, getter_id_, [this](const someip::Bytes&) -> ara::core::Result<someip::Bytes> {
            GetHandler handler;
            std::optional<T> current;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                handler = get_handler_;
                current = value_;
            }
            if (handler) {
                auto result = handler().GetResult();
                if (!result.HasValue()) return result.Error();
                return serialize_(result.Value());
            }
            return serialize_(*current);
        });
        binding.RegisterMethodHandler(si_, setter_id_, [this](const someip::Bytes& request) -> ara::core::Result<someip::Bytes> {
            auto requested = deserialize_(request);
            if (!requested) return MakeErrorCode(ComErrc::kDeserializationFailure);
            SetHandler handler;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                handler = set_handler_;
            }
            T effective = *requested;
            if (handler) {
                auto result = handler(*requested).GetResult();
                if (!result.HasValue()) return result.Error();
                effective = result.Value();
            }
            Update(effective);
            return serialize_(effective);
        });
        binding.OfferEvent(si_, notifier_id_, eventgroup_id_, true);
        binding.Notify(si_, notifier_id_, serialize_(*initial));  // seeds the initial field value
        std::lock_guard<std::mutex> lock(mutex_);
        offered_ = true;
        return {};
    }

    // Removes the getter/setter handlers so no request can reach this object
    // after the skeleton stopped offering (or is destroyed).
    void StopOffer() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            offered_ = false;
        }
        auto& binding = someip::Binding::Get();
        binding.UnregisterMethodHandler(si_, getter_id_);
        binding.UnregisterMethodHandler(si_, setter_id_);
    }

private:
    someip::ServiceInstance si_;
    std::uint16_t getter_id_;
    std::uint16_t setter_id_;
    std::uint16_t notifier_id_;
    std::uint16_t eventgroup_id_;
    Serializer<T> serialize_;
    Deserializer<T> deserialize_;

    std::mutex mutex_;
    std::optional<T> value_;
    bool offered_ = false;
    GetHandler get_handler_;
    SetHandler set_handler_;
};

}  // namespace ara::com::internal
