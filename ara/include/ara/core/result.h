// Minimal subset of ara::core::Result<T, E> (AUTOSAR SWS Core).
#pragma once

#include <optional>
#include <stdexcept>
#include <utility>
#include <variant>

#include "ara/core/error_code.h"

namespace ara::core {

class ResultException : public std::runtime_error {
public:
    explicit ResultException(const ErrorCode& error)
        : std::runtime_error(error.Message()), error_(error) {}
    const ErrorCode& Error() const noexcept { return error_; }

private:
    ErrorCode error_;
};

template <typename T>
class Result final {
public:
    Result(const T& value) : storage_(value) {}             // NOLINT(google-explicit-constructor)
    Result(T&& value) : storage_(std::move(value)) {}        // NOLINT(google-explicit-constructor)
    Result(const ErrorCode& error) : storage_(error) {}      // NOLINT(google-explicit-constructor)

    static Result FromValue(T value) { return Result(std::move(value)); }
    static Result FromError(ErrorCode error) { return Result(std::move(error)); }

    bool HasValue() const noexcept { return std::holds_alternative<T>(storage_); }
    explicit operator bool() const noexcept { return HasValue(); }

    const T& Value() const& { return std::get<T>(storage_); }
    T&& Value() && { return std::get<T>(std::move(storage_)); }
    const ErrorCode& Error() const& { return std::get<ErrorCode>(storage_); }

    template <typename U>
    T ValueOr(U&& fallback) const& {
        return HasValue() ? Value() : static_cast<T>(std::forward<U>(fallback));
    }

    const T& ValueOrThrow() const& {
        if (!HasValue()) throw ResultException(Error());
        return Value();
    }

private:
    std::variant<T, ErrorCode> storage_;
};

template <>
class Result<void> final {
public:
    Result() = default;
    Result(const ErrorCode& error) : error_(error) {}  // NOLINT(google-explicit-constructor)

    static Result FromValue() { return Result(); }
    static Result FromError(ErrorCode error) { return Result(std::move(error)); }

    bool HasValue() const noexcept { return !error_.has_value(); }
    explicit operator bool() const noexcept { return HasValue(); }
    const ErrorCode& Error() const& { return *error_; }

    void ValueOrThrow() const {
        if (error_) throw ResultException(*error_);
    }

private:
    std::optional<ErrorCode> error_;
};

}  // namespace ara::core
