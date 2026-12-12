// Generic proxy-side event and field implementations used by generated proxies.
// API shape follows ara::com (Subscribe / GetNewSamples / SetReceiveHandler,
// field Get / Set), transport is the SOME/IP Binding.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>

#include "ara/com/someip/binding.h"
#include "ara/com/types.h"
#include "ara/core/future.h"
#include "ara/core/result.h"

namespace ara::com::internal {

template <typename T>
using Serializer = std::function<someip::Bytes(const T&)>;
template <typename T>
using Deserializer = std::function<std::optional<T>(const someip::Bytes&)>;

template <typename T>
class ProxyEvent {
public:
    ProxyEvent(const someip::ServiceInstance& si, std::uint16_t event_id, std::uint16_t eventgroup_id, bool is_field,
               Deserializer<T> deserialize)
        : si_(si), event_id_(event_id), eventgroup_id_(eventgroup_id), is_field_(is_field),
          state_(std::make_shared<State>()) {
        state_->deserialize = std::move(deserialize);
    }
    ~ProxyEvent() { Unsubscribe(); }
    ProxyEvent(const ProxyEvent&) = delete;
    ProxyEvent& operator=(const ProxyEvent&) = delete;

    ara::core::Result<void> Subscribe(std::size_t max_sample_count) {
        {
            std::lock_guard<std::mutex> lock(state_->mutex);
            if (state_->state != SubscriptionState::kNotSubscribed) return {};
            state_->max_samples = max_sample_count == 0 ? 1 : max_sample_count;
            state_->state = SubscriptionState::kSubscriptionPending;
        }
        std::weak_ptr<State> weak = state_;
        someip::Binding::Get().Subscribe(
            si_, event_id_, eventgroup_id_, is_field_,
            [weak](const someip::Bytes& payload) {
                if (auto s = weak.lock()) OnPayload(*s, payload);
            },
            [weak](bool subscribed) {
                if (auto s = weak.lock()) {
                    SetState(*s, subscribed ? SubscriptionState::kSubscribed : SubscriptionState::kSubscriptionPending);
                }
            });
        return {};
    }

    void Unsubscribe() {
        {
            std::lock_guard<std::mutex> lock(state_->mutex);
            if (state_->state == SubscriptionState::kNotSubscribed) return;
            state_->samples.clear();
        }
        if (someip::Binding::Get().IsRunning()) someip::Binding::Get().Unsubscribe(si_, event_id_, eventgroup_id_);
        SetState(*state_, SubscriptionState::kNotSubscribed);
    }

    SubscriptionState GetSubscriptionState() const {
        std::lock_guard<std::mutex> lock(state_->mutex);
        return state_->state;
    }

    void SetReceiveHandler(EventReceiveHandler handler) {
        std::lock_guard<std::mutex> lock(state_->mutex);
        state_->receive_handler = std::move(handler);
    }
    void UnsetReceiveHandler() { SetReceiveHandler(nullptr); }

    void SetSubscriptionStateChangeHandler(SubscriptionStateChangeHandler handler) {
        std::lock_guard<std::mutex> lock(state_->mutex);
        state_->state_handler = std::move(handler);
    }

    std::size_t GetFreeSampleCount() const {
        std::lock_guard<std::mutex> lock(state_->mutex);
        return state_->max_samples - state_->samples.size();
    }

    // Calls f(SamplePtr<T>) for each queued sample, oldest first.
    template <typename F>
    ara::core::Result<std::size_t> GetNewSamples(F&& f,
                                                 std::size_t max_samples = std::numeric_limits<std::size_t>::max()) {
        std::deque<std::unique_ptr<T>> batch;
        {
            std::lock_guard<std::mutex> lock(state_->mutex);
            while (!state_->samples.empty() && batch.size() < max_samples) {
                batch.push_back(std::move(state_->samples.front()));
                state_->samples.pop_front();
            }
        }
        for (auto& sample : batch) f(SamplePtr<T>(std::move(sample)));
        return batch.size();
    }

    // Called by the owning proxy when SOME/IP-SD reports the service gone/back.
    void OnServiceAvailability(bool available) {
        SubscriptionState current;
        {
            std::lock_guard<std::mutex> lock(state_->mutex);
            current = state_->state;
        }
        if (!available && current == SubscriptionState::kSubscribed) {
            SetState(*state_, SubscriptionState::kSubscriptionPending);
        }
    }

private:
    struct State {
        std::mutex mutex;
        Deserializer<T> deserialize;
        std::deque<std::unique_ptr<T>> samples;
        std::size_t max_samples = 1;
        SubscriptionState state = SubscriptionState::kNotSubscribed;
        EventReceiveHandler receive_handler;
        SubscriptionStateChangeHandler state_handler;
    };

    static void OnPayload(State& s, const someip::Bytes& payload) {
        std::optional<T> value = s.deserialize(payload);
        if (!value) return;  // malformed payload: drop it
        EventReceiveHandler handler;
        {
            std::lock_guard<std::mutex> lock(s.mutex);
            if (s.state == SubscriptionState::kNotSubscribed) return;
            if (s.samples.size() >= s.max_samples) s.samples.pop_front();  // keep the newest
            s.samples.push_back(std::make_unique<T>(std::move(*value)));
            handler = s.receive_handler;
        }
        if (handler) handler();  // outside the lock: handler usually calls GetNewSamples
    }

    static void SetState(State& s, SubscriptionState next) {
        SubscriptionStateChangeHandler handler;
        {
            std::lock_guard<std::mutex> lock(s.mutex);
            // Only Subscribe() leaves kNotSubscribed; anything else arriving in
            // that state is a late status callback after Unsubscribe().
            if (s.state == next || s.state == SubscriptionState::kNotSubscribed) return;
            s.state = next;
            handler = s.state_handler;
        }
        if (handler) handler(next);
    }

    someip::ServiceInstance si_;
    std::uint16_t event_id_;
    std::uint16_t eventgroup_id_;
    bool is_field_;
    std::shared_ptr<State> state_;
};

template <typename T>
class ProxyField {
public:
    ProxyField(const someip::ServiceInstance& si, std::uint16_t getter_id, std::uint16_t setter_id,
               std::uint16_t notifier_id, std::uint16_t eventgroup_id, Serializer<T> serialize,
               Deserializer<T> deserialize)
        : si_(si), getter_id_(getter_id), setter_id_(setter_id), serialize_(std::move(serialize)),
          deserialize_(deserialize), notifier_(si, notifier_id, eventgroup_id, true, deserialize) {}

    ara::core::Future<T> Get() { return someip::Binding::Get().Call<T>(si_, getter_id_, {}, Decoder()); }
    ara::core::Future<T> Set(const T& value) {
        return someip::Binding::Get().Call<T>(si_, setter_id_, serialize_(value), Decoder());
    }

    // Notifier: identical API to an event.
    ara::core::Result<void> Subscribe(std::size_t max_sample_count) { return notifier_.Subscribe(max_sample_count); }
    void Unsubscribe() { notifier_.Unsubscribe(); }
    SubscriptionState GetSubscriptionState() const { return notifier_.GetSubscriptionState(); }
    void SetReceiveHandler(EventReceiveHandler h) { notifier_.SetReceiveHandler(std::move(h)); }
    void UnsetReceiveHandler() { notifier_.UnsetReceiveHandler(); }
    void SetSubscriptionStateChangeHandler(SubscriptionStateChangeHandler h) {
        notifier_.SetSubscriptionStateChangeHandler(std::move(h));
    }
    template <typename F>
    ara::core::Result<std::size_t> GetNewSamples(F&& f,
                                                 std::size_t max_samples = std::numeric_limits<std::size_t>::max()) {
        return notifier_.GetNewSamples(std::forward<F>(f), max_samples);
    }
    void OnServiceAvailability(bool available) { notifier_.OnServiceAvailability(available); }

private:
    std::function<ara::core::Result<T>(const someip::Bytes&)> Decoder() const {
        auto deserialize = deserialize_;
        return [deserialize](const someip::Bytes& bytes) -> ara::core::Result<T> {
            if (auto v = deserialize(bytes)) return *v;
            return MakeErrorCode(ComErrc::kDeserializationFailure);
        };
    }

    someip::ServiceInstance si_;
    std::uint16_t getter_id_;
    std::uint16_t setter_id_;
    Serializer<T> serialize_;
    Deserializer<T> deserialize_;
    ProxyEvent<T> notifier_;
};

}  // namespace ara::com::internal
