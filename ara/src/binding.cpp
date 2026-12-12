#include "ara/com/someip/binding.h"

#include <chrono>
#include <vector>

#include <vsomeip/vsomeip.hpp>

#include "ara/log/logging.h"

namespace ara::com::someip {
namespace {

const auto kLog = ara::log::CreateLogger("COM");

Bytes ToBytes(const std::shared_ptr<vsomeip::payload>& payload) {
    if (!payload || payload->get_length() == 0) return {};
    return Bytes(payload->get_data(), payload->get_data() + payload->get_length());
}

std::shared_ptr<vsomeip::payload> ToPayload(const Bytes& bytes) {
    auto payload = vsomeip::runtime::get()->create_payload();
    payload->set_data(bytes);
    return payload;
}

// Application errors travel as SOME/IP ERROR messages (return code E_NOT_OK)
// whose payload carries <uint64 error domain id><int32 error code>.
Bytes EncodeApError(const ara::core::ErrorCode& error) {
    Writer w;
    w.WriteU64(error.Domain());
    w.WriteU32(static_cast<std::uint32_t>(error.Value()));
    return w.Take();
}

ara::core::ErrorCode DecodeError(const std::shared_ptr<vsomeip::message>& msg) {
    const Bytes payload = ToBytes(msg->get_payload());
    Reader r(payload);
    const std::uint64_t domain = r.ReadU64();
    const auto code = static_cast<ara::core::CodeType>(r.ReadU32());
    if (r.Ok()) return {code, domain, "application error " + std::to_string(code)};
    return {static_cast<ara::core::CodeType>(ComErrc::kNetworkBindingFailure), kComErrorDomainId,
            "SOME/IP return code " + std::to_string(static_cast<int>(msg->get_return_code()))};
}

}  // namespace

Binding& Binding::Get() {
    static Binding instance;
    return instance;
}

ara::core::Result<void> Binding::Start(const std::string& application_name) {
    if (running_) return {};

    app_ = vsomeip::runtime::get()->create_application(application_name);
    if (!app_ || !app_->init()) {
        kLog.LogError() << "vsomeip init failed for application '" << application_name
                        << "'. Check VSOMEIP_CONFIGURATION and that the name exists in the JSON config.";
        app_.reset();
        return MakeErrorCode(ComErrc::kNetworkBindingFailure);
    }

    app_->register_state_handler([this](vsomeip::state_type_e state) {
        std::lock_guard<std::mutex> lock(state_mutex_);
        registered_ = (state == vsomeip::state_type_e::ST_REGISTERED);
        state_cv_.notify_all();
        kLog.LogInfo() << "routing state: " << (registered_ ? "REGISTERED" : "DEREGISTERED");
    });

    running_ = true;
    worker_ = std::thread([this] { app_->start(); });

    std::unique_lock<std::mutex> lock(state_mutex_);
    if (!state_cv_.wait_for(lock, std::chrono::seconds(5), [this] { return registered_; })) {
        kLog.LogWarn() << "not registered with the routing manager after 5 s, continuing anyway";
    }
    kLog.LogInfo() << "binding started as '" << application_name << "' (client 0x" << std::hex
                   << app_->get_client() << ")";
    return {};
}

void Binding::Stop() {
    if (!running_) return;
    running_ = false;

    std::vector<Key> keys;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& [key, si] : requested_) keys.push_back(key);
    }
    for (Key key : keys) FailPendingCalls(key);

    app_->clear_all_handler();
    app_->stop();
    if (worker_.joinable()) worker_.join();
    app_.reset();
}

// ---------------------------------------------------------------- provider side

void Binding::RegisterMethodHandler(const ServiceInstance& si, std::uint16_t method_id, MethodHandler handler) {
    app_->register_message_handler(
        si.service_id, si.instance_id, method_id,
        [this, handler = std::move(handler)](const std::shared_ptr<vsomeip::message>& request) {
            const auto type = request->get_message_type();
            if (type != vsomeip::message_type_e::MT_REQUEST &&
                type != vsomeip::message_type_e::MT_REQUEST_NO_RETURN) {
                return;
            }
            ara::core::Result<Bytes> result = handler(ToBytes(request->get_payload()));
            if (type == vsomeip::message_type_e::MT_REQUEST_NO_RETURN) return;

            auto response = vsomeip::runtime::get()->create_response(request);
            if (result.HasValue()) {
                response->set_payload(ToPayload(result.Value()));
            } else {
                response->set_message_type(vsomeip::message_type_e::MT_ERROR);
                response->set_return_code(vsomeip::return_code_e::E_NOT_OK);
                response->set_payload(ToPayload(EncodeApError(result.Error())));
            }
            app_->send(response);
        });
}

void Binding::UnregisterMethodHandler(const ServiceInstance& si, std::uint16_t method_id) {
    if (app_) app_->unregister_message_handler(si.service_id, si.instance_id, method_id);
}

void Binding::OfferEvent(const ServiceInstance& si, std::uint16_t event_id, std::uint16_t eventgroup_id,
                         bool is_field) {
    app_->offer_event(si.service_id, si.instance_id, event_id, {eventgroup_id},
                      is_field ? vsomeip::event_type_e::ET_FIELD : vsomeip::event_type_e::ET_EVENT,
                      std::chrono::milliseconds::zero(), false, true, nullptr,
                      vsomeip::reliability_type_e::RT_UNRELIABLE);
}

void Binding::OfferService(const ServiceInstance& si) {
    app_->offer_service(si.service_id, si.instance_id, si.major_version, si.minor_version);
    kLog.LogInfo() << "OfferService 0x" << std::hex << si.service_id << ".0x" << si.instance_id << " v"
                   << std::dec << static_cast<int>(si.major_version) << "." << si.minor_version;
}

void Binding::StopOfferService(const ServiceInstance& si) {
    app_->stop_offer_service(si.service_id, si.instance_id, si.major_version, si.minor_version);
    kLog.LogInfo() << "StopOfferService 0x" << std::hex << si.service_id << ".0x" << si.instance_id;
}

void Binding::Notify(const ServiceInstance& si, std::uint16_t event_id, const Bytes& payload) {
    app_->notify(si.service_id, si.instance_id, event_id, ToPayload(payload));
}

// ---------------------------------------------------------------- consumer side

std::uint64_t Binding::AddAvailabilityListener(const ServiceInstance& si, AvailabilityHandler handler) {
    const Key key = MakeKey(si);
    bool first_request = false;
    bool already_available = false;
    std::uint64_t token = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        token = next_token_++;
        availability_listeners_[token] = {key, handler};
        first_request = requested_.emplace(key, si).second;
        already_available = available_.count(key) != 0;
    }

    if (first_request) {
        // One message handler per service instance receives notifications,
        // responses and errors; dispatch happens in OnConsumerMessage.
        app_->register_message_handler(si.service_id, si.instance_id, vsomeip::ANY_METHOD,
                                       [this](const std::shared_ptr<vsomeip::message>& msg) { OnConsumerMessage(msg); });
        app_->register_availability_handler(
            si.service_id, si.instance_id,
            [this, si](vsomeip::service_t, vsomeip::instance_t, bool available) { OnAvailability(si, available); },
            si.major_version, vsomeip::ANY_MINOR);
        app_->request_service(si.service_id, si.instance_id, si.major_version, vsomeip::ANY_MINOR);
        kLog.LogInfo() << "FindService 0x" << std::hex << si.service_id << ".0x" << si.instance_id;
    } else if (already_available && handler) {
        handler(true);
    }
    return token;
}

void Binding::RemoveAvailabilityListener(std::uint64_t token) {
    std::lock_guard<std::mutex> lock(mutex_);
    availability_listeners_.erase(token);
}

bool Binding::IsAvailable(const ServiceInstance& si) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return available_.count(MakeKey(si)) != 0;
}

void Binding::OnAvailability(const ServiceInstance& si, bool available) {
    const Key key = MakeKey(si);
    std::vector<AvailabilityHandler> handlers;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const bool was_available = available_.count(key) != 0;
        if (was_available == available) return;
        if (available) {
            available_.insert(key);
        } else {
            available_.erase(key);
        }
        for (const auto& [token, entry] : availability_listeners_) {
            if (entry.first == key && entry.second) handlers.push_back(entry.second);
        }
    }
    kLog.LogInfo() << "service 0x" << std::hex << si.service_id << ".0x" << si.instance_id
                   << (available ? " AVAILABLE" : " NOT AVAILABLE");
    if (!available) FailPendingCalls(key);
    for (auto& h : handlers) h(available);
}

void Binding::Subscribe(const ServiceInstance& si, std::uint16_t event_id, std::uint16_t eventgroup_id,
                        bool is_field, EventHandler on_event, SubscriptionStatusHandler on_status) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        subscriptions_[{MakeKey(si), event_id}] = {std::move(on_event), on_status};
    }
    app_->request_event(si.service_id, si.instance_id, event_id, {eventgroup_id},
                        is_field ? vsomeip::event_type_e::ET_FIELD : vsomeip::event_type_e::ET_EVENT,
                        vsomeip::reliability_type_e::RT_UNRELIABLE);
    app_->register_subscription_status_handler(
        si.service_id, si.instance_id, eventgroup_id, event_id,
        [on_status](vsomeip::service_t, vsomeip::instance_t, vsomeip::eventgroup_t, vsomeip::event_t,
                    std::uint16_t error) {
            if (on_status) on_status(error == 0U);
        });
    app_->subscribe(si.service_id, si.instance_id, eventgroup_id, si.major_version, event_id);
}

void Binding::Unsubscribe(const ServiceInstance& si, std::uint16_t event_id, std::uint16_t eventgroup_id) {
    app_->unsubscribe(si.service_id, si.instance_id, eventgroup_id, event_id);
    app_->unregister_subscription_status_handler(si.service_id, si.instance_id, eventgroup_id, event_id);
    app_->release_event(si.service_id, si.instance_id, event_id);
    std::lock_guard<std::mutex> lock(mutex_);
    subscriptions_.erase({MakeKey(si), event_id});
}

void Binding::CallAsync(const ServiceInstance& si, std::uint16_t method_id, const Bytes& payload,
                        CallCompletion on_done) {
    if (!IsAvailable(si)) {
        on_done(MakeErrorCode(ComErrc::kServiceNotAvailable));
        return;
    }

    auto request = vsomeip::runtime::get()->create_request(false /* UDP */);
    request->set_service(si.service_id);
    request->set_instance(si.instance_id);
    request->set_method(method_id);
    request->set_interface_version(si.major_version);
    request->set_payload(ToPayload(payload));

    // send() assigns the session ID; hold the lock so the response handler
    // cannot look up the session before it is registered.
    std::lock_guard<std::mutex> lock(pending_mutex_);
    app_->send(request);
    pending_[request->get_session()] = PendingCall{MakeKey(si), std::move(on_done)};
}

void Binding::OnConsumerMessage(const std::shared_ptr<vsomeip::message>& msg) {
    switch (msg->get_message_type()) {
        case vsomeip::message_type_e::MT_NOTIFICATION: {
            EventHandler handler;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                const Key key = (static_cast<Key>(msg->get_service()) << 16) | msg->get_instance();
                auto it = subscriptions_.find({key, msg->get_method()});
                if (it != subscriptions_.end()) handler = it->second.first;
            }
            if (handler) handler(ToBytes(msg->get_payload()));
            break;
        }
        case vsomeip::message_type_e::MT_RESPONSE:
        case vsomeip::message_type_e::MT_ERROR: {
            CallCompletion on_done;
            {
                std::lock_guard<std::mutex> lock(pending_mutex_);
                auto it = pending_.find(msg->get_session());
                if (it == pending_.end()) return;  // late response after unavailability
                on_done = std::move(it->second.on_done);
                pending_.erase(it);
            }
            if (msg->get_message_type() == vsomeip::message_type_e::MT_RESPONSE &&
                msg->get_return_code() == vsomeip::return_code_e::E_OK) {
                on_done(ToBytes(msg->get_payload()));
            } else {
                on_done(DecodeError(msg));
            }
            break;
        }
        default:
            break;
    }
}

void Binding::FailPendingCalls(Key key) {
    std::vector<CallCompletion> failed;
    {
        std::lock_guard<std::mutex> lock(pending_mutex_);
        for (auto it = pending_.begin(); it != pending_.end();) {
            if (it->second.key == key) {
                failed.push_back(std::move(it->second.on_done));
                it = pending_.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (auto& on_done : failed) on_done(MakeErrorCode(ComErrc::kServiceNotAvailable));
}

}  // namespace ara::com::someip
