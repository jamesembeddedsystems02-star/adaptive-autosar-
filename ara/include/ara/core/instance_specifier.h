// Minimal subset of ara::core::InstanceSpecifier (AUTOSAR SWS Core).
// The path names a port prototype ("Executable/RootSwComponentPrototype/Port").
// The service instance manifest maps it to a concrete SOME/IP instance ID;
// in this demo that mapping lives in the generated *_deployment.h header.
#pragma once

#include <string>
#include <string_view>
#include <utility>

namespace ara::core {

class InstanceSpecifier final {
public:
    explicit InstanceSpecifier(std::string meta_model_identifier)
        : path_(std::move(meta_model_identifier)) {}

    std::string_view ToString() const noexcept { return path_; }
    bool operator==(const InstanceSpecifier& other) const noexcept { return path_ == other.path_; }

private:
    std::string path_;
};

}  // namespace ara::core
