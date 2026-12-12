// Tiny stand-in for ara::log. Writes "[time] [ctx] [LEVEL] message" to stdout.
// Thread safe; one line per statement.
#pragma once

#include <sstream>
#include <string>
#include <string_view>

namespace ara::log {

enum class LogLevel { kVerbose, kDebug, kInfo, kWarn, kError, kFatal };

void Emit(LogLevel level, std::string_view context, const std::string& message);

class LogStream final {
public:
    LogStream(LogLevel level, std::string_view context) : level_(level), context_(context) {}
    ~LogStream() { Emit(level_, context_, buffer_.str()); }
    LogStream(const LogStream&) = delete;
    LogStream& operator=(const LogStream&) = delete;

    template <typename T>
    LogStream& operator<<(const T& value) {
        buffer_ << value;
        return *this;
    }

private:
    LogLevel level_;
    std::string_view context_;
    std::ostringstream buffer_;
};

class Logger final {
public:
    explicit Logger(std::string_view context) : context_(context) {}
    LogStream LogDebug() const { return {LogLevel::kDebug, context_}; }
    LogStream LogInfo() const { return {LogLevel::kInfo, context_}; }
    LogStream LogWarn() const { return {LogLevel::kWarn, context_}; }
    LogStream LogError() const { return {LogLevel::kError, context_}; }

private:
    std::string_view context_;
};

inline Logger CreateLogger(std::string_view context) { return Logger(context); }

}  // namespace ara::log
