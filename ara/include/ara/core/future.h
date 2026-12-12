// Minimal subset of ara::core::Future / ara::core::Promise (AUTOSAR SWS Core).
// Backed by std::future<Result<T>> so that both values and ApApplicationErrors
// travel through the same channel, as in the standard API.
#pragma once

#include <chrono>
#include <future>
#include <utility>

#include "ara/core/result.h"

namespace ara::core {

enum class future_status { ready, timeout };

template <typename T>
class Future final {
public:
    Future() = default;
    explicit Future(std::future<Result<T>>&& f) : future_(std::move(f)) {}

    // Blocks until the result is available; throws ResultException on error.
    T get() { return GetResult().ValueOrThrow(); }

    // Blocks until the result is available; never throws for ApErrors.
    Result<T> GetResult() { return future_.get(); }

    bool valid() const noexcept { return future_.valid(); }
    bool is_ready() const {
        return future_.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    }

    template <typename Rep, typename Period>
    future_status wait_for(const std::chrono::duration<Rep, Period>& timeout) const {
        return future_.wait_for(timeout) == std::future_status::ready ? future_status::ready
                                                                      : future_status::timeout;
    }

private:
    std::future<Result<T>> future_;
};

template <typename T>
class Promise final {
public:
    Future<T> get_future() { return Future<T>(promise_.get_future()); }
    void set_value(const T& value) { promise_.set_value(Result<T>(value)); }
    void set_value(T&& value) { promise_.set_value(Result<T>(std::move(value))); }
    void SetError(const ErrorCode& error) { promise_.set_value(Result<T>(error)); }
    void SetResult(Result<T> result) { promise_.set_value(std::move(result)); }

private:
    std::promise<Result<T>> promise_;
};

// Convenience helpers for synchronous skeleton implementations.
template <typename T>
Future<T> MakeReadyFuture(T value) {
    Promise<T> p;
    p.set_value(std::move(value));
    return p.get_future();
}

template <typename T>
Future<T> MakeErrorFuture(const ErrorCode& error) {
    Promise<T> p;
    p.SetError(error);
    return p.get_future();
}

}  // namespace ara::core
