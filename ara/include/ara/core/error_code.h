// Minimal subset of ara::core::ErrorCode (AUTOSAR SWS Core).
// Enough to carry an error value plus a readable message through Result/Future.
#pragma once

#include <cstdint>
#include <string>
#include <utility>

namespace ara::core {

using ErrorDomainIdType = std::uint64_t;
using CodeType = std::int32_t;

class ErrorCode final {
public:
    ErrorCode(CodeType value, ErrorDomainIdType domain, std::string message)
        : value_(value), domain_(domain), message_(std::move(message)) {}

    CodeType Value() const noexcept { return value_; }
    ErrorDomainIdType Domain() const noexcept { return domain_; }
    const std::string& Message() const noexcept { return message_; }

    bool operator==(const ErrorCode& other) const noexcept {
        return value_ == other.value_ && domain_ == other.domain_;
    }

private:
    CodeType value_;
    ErrorDomainIdType domain_;
    std::string message_;
};

}  // namespace ara::core
